#include <essekstudio/engine/MidiRecording.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <thread>

namespace essekstudio::engine {
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<double>::is_always_lock_free);
MidiRecording::MidiRecording() : events(std::make_unique<Captured[]>(recordingEventCapacity)) {}

RecordingState MidiRecording::state() const noexcept
{
    switch (phase.load(std::memory_order_acquire) & 7u)
    {
        case Pending: return RecordingState::Pending;
        case Active: return RecordingState::Recording;
        case Ready: return RecordingState::TakeReady;
        default: return armed.load() ? RecordingState::Armed
            : playingNow.load() ? RecordingState::Playing : RecordingState::Stopped;
    }
}
bool MidiRecording::busy() const noexcept { return (phase.load() & 7u) != Idle; }
bool MidiRecording::arm(const core::ProjectDocument& document, const core::EntityId& id)
{
    if (busy() || !document.findPianoRollSequence(id)) return false;
    projectId = document.id(); sequenceId = id; armed.store(true); return true;
}
void MidiRecording::disarm() noexcept
{
    armed.store(false); finishRequested.store(true);
}
bool MidiRecording::requestStart(std::int64_t sampleRate, std::int64_t milliBpm, core::MusicalTick loopLength)
{
    if (!armed.load() || busy() || sampleRate < 8000 || sampleRate > 192000
        || !core::isValidMilliBpm(milliBpm) || loopLength < 0 || loopLength > core::maxMusicalTick) return false;
    waitForProducer(); count.store(0); overflow.store(false); finishRequested.store(false);
    rate = sampleRate; bpm = milliBpm; loopTicks = loopLength;
    phase.store((++generation << 3u) | Pending, std::memory_order_release); return true;
}
void MidiRecording::waitForProducer() const
{
    while (writers.load() != 0) std::this_thread::yield(); // control only, never audio/input
}
void MidiRecording::cancelForProject()
{
    phase.store((++generation << 3u) | Idle); armed.store(false); finishRequested.store(false);
    waitForProducer(); count.store(0); overflow.store(false); projectId = {}; sequenceId = {};
}
void MidiRecording::finishAudio(std::uint64_t word, std::int64_t end) noexcept
{
    endSample.store(std::max(end, startSample.load()));
    phase.compare_exchange_strong(word, (word & ~std::uint64_t{7}) | Ready);
}
void MidiRecording::processTransport(std::int64_t sample, int frames, bool playing, double timeSeconds) noexcept
{
    playingNow.store(playing);
    auto word = phase.load(); const auto current = word & 7u;
    if (current == Pending)
    {
        if (finishRequested.load() || !armed.load())
            phase.compare_exchange_strong(word, (word & ~std::uint64_t{7}) | Idle);
        else if (playing && sample >= 0 && std::isfinite(timeSeconds))
        {
            startSample.store(sample); startTime.store(timeSeconds);
            phase.compare_exchange_strong(word, (word & ~std::uint64_t{7}) | Active);
        }
    }
    else if (current == Active && (!playing || finishRequested.load() || overflow.load() || sample < previousEnd))
        finishAudio(word, sample < previousEnd ? previousEnd : sample);
    previousEnd = sample >= 0 && frames >= 0 && sample <= std::numeric_limits<std::int64_t>::max() - frames
        ? sample + (playing ? frames : 0) : sample;
}
bool MidiRecording::append(LiveMidiEvent event, std::int64_t sample) noexcept
{
    if ((phase.load() & 7u) != Active) return false;
    if (sample < startSample.load() || event.channel < 1 || event.channel > 16
        || event.pitch > 127 || event.velocity > 127
        || (event.kind != LiveMidiKind::NoteOn && event.kind != LiveMidiKind::NoteOff)) return false;
    const auto index = count.load(std::memory_order_relaxed);
    if (index >= recordingEventCapacity) { overflow.store(true); return false; }
    if (event.velocity == 0) event.kind = LiveMidiKind::NoteOff;
    events[index] = {event, sample}; count.store(index + 1, std::memory_order_release); return true;
}
bool MidiRecording::captureAtSample(LiveMidiEvent event, std::int64_t absoluteSample) noexcept
{
    writers.fetch_add(1);
    const bool result = append(event, absoluteSample);
    writers.fetch_sub(1); return result;
}
bool MidiRecording::captureAtTime(LiveMidiEvent event, double timeSeconds) noexcept
{
    writers.fetch_add(1);
    bool result = false;
    if ((phase.load() & 7u) == Active && std::isfinite(timeSeconds))
    {
        const auto delta = (timeSeconds - startTime.load()) * static_cast<double>(rate);
        const auto start = startSample.load();
        if (delta >= 0 && delta < static_cast<double>(core::maxMusicalTick) * 600)
        {
            const auto offset = static_cast<std::int64_t>(std::floor(delta + 0.5));
            if (start <= std::numeric_limits<std::int64_t>::max() - offset)
                result = append(event, start + offset);
        }
    }
    writers.fetch_sub(1); return result;
}

bool MidiRecording::commit(core::ProjectDocument& document, core::ProjectHistory& history, std::string& error)
{
    error.clear(); auto word = phase.load();
    if ((word & 7u) != Ready) { error = "No completed MIDI take"; return false; }
    waitForProducer();
    auto release = [&] { phase.store((word & ~std::uint64_t{7}) | Idle); count.store(0); };
    if (overflow.load()) { error = "MIDI recording overflow: entire take discarded"; release(); return false; }
    auto* destination = document.findPianoRollSequence(sequenceId);
    if (document.id() != projectId || !destination)
    { error = "Recording destination no longer belongs to this project"; release(); return false; }
    if (history.gestureActive()) { error = "Finish the current edit before committing MIDI recording"; return false; }
    const auto stop = endSample.load();
    std::vector<Captured> ordered(events.get(), events.get() + count.load());
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.sample < b.sample; });
    std::array<std::deque<Captured>, 16 * 128> held;
    std::vector<core::PianoRollNote> notes;
    bool invalid = false;
    auto finishNote = [&](const Captured& on, std::int64_t off)
    {
        core::MusicalTick begin = 0, end = 0;
        if (!core::musicalTickForSample(on.sample, rate, bpm, begin)
            || !core::musicalTickForSample(off, rate, bpm, end)) { invalid = true; return; }
        end = std::max(begin + 1, end);
        while (begin < end)
        {
            const auto position = loopTicks > 0 ? begin % loopTicks : begin;
            const auto duration = loopTicks > 0 ? std::min(end - begin, loopTicks - position) : end - begin;
            if (!core::isValidNoteSpan(position, duration) || notes.size() >= core::maxNotesPerSequence)
            { invalid = true; return; }
            core::PianoRollNote note;
            note.startTick = position; note.lengthTicks = duration; note.pitch = on.event.pitch; note.velocity = on.event.velocity;
            notes.push_back(note); begin += duration;
        }
    };
    for (const auto& event : ordered)
    {
        if (event.sample > stop) continue;
        auto& pitch = held[(event.event.channel - 1) * 128 + event.event.pitch];
        if (event.event.kind == LiveMidiKind::NoteOn) pitch.push_back(event);
        else if (!pitch.empty()) { finishNote(pitch.front(), event.sample); pitch.pop_front(); }
    }
    // Held notes keep capture order, not channel/pitch enumeration order.
    std::vector<Captured> remaining;
    for (auto& pitch : held) for (auto& on : pitch) remaining.push_back(on);
    std::stable_sort(remaining.begin(), remaining.end(), [](const auto& a, const auto& b) { return a.sample < b.sample; });
    for (const auto& on : remaining) finishNote(on, stop);
    std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.startTick < b.startTick; });
    if (invalid || destination->notes().size() + notes.size() > core::maxNotesPerSequence)
    { error = "MIDI take exceeds sequence bounds: entire take discarded"; release(); return false; }
    if (notes.empty()) { release(); return true; }
    const bool committed = history.perform(document, "Record MIDI take", [&]
    {
        auto* sequence = document.findPianoRollSequence(sequenceId);
        for (const auto& note : notes)
            if (sequence->addNote(note.startTick, note.lengthTicks, note.pitch, note.velocity).empty()) return false;
        return true;
    });
    release(); if (!committed) error = "MIDI take commit failed"; return committed;
}
} // namespace essekstudio::engine

#pragma once

#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/engine/LiveMidi.h>
#include <atomic>
#include <memory>

namespace essekstudio::engine {

inline constexpr std::uint32_t recordingEventCapacity = 16384;
enum class RecordingState { Stopped, Playing, Armed, Pending, Recording, TakeReady };

// Session-only. Control owns IDs/config/commit; one MIDI producer owns event writes.
// Audio only opens/closes the capture gate at transport boundaries. No project mutation there.
class MidiRecording final
{
public:
    MidiRecording();
    bool arm(const core::ProjectDocument& document, const core::EntityId& sequenceId);
    void disarm() noexcept;
    bool requestStart(std::int64_t sampleRate, std::int64_t milliBpm, core::MusicalTick loopLength = 0);
    void requestFinish() noexcept { finishRequested.store(true); }
    void cancelForProject();
    [[nodiscard]] RecordingState state() const noexcept;
    [[nodiscard]] bool isArmed() const noexcept { return armed.load(); }
    [[nodiscard]] bool busy() const noexcept;
    [[nodiscard]] const core::EntityId& target() const noexcept { return sequenceId; }
    [[nodiscard]] bool overflowed() const noexcept { return overflow.load(); }

    // Audio thread, or deterministic harness. timeSeconds is the monotonic JUCE clock.
    void processTransport(std::int64_t sample, int frames, bool playing, double timeSeconds) noexcept;
    // Single input producer. Explicit sample injection never reads a wall clock.
    bool captureAtSample(LiveMidiEvent event, std::int64_t absoluteSample) noexcept;
    bool captureAtTime(LiveMidiEvent event, double timeSeconds) noexcept;
    void signalOverflow() noexcept { if ((phase.load() & 7u) == Active) overflow.store(true); }
    // Control thread only; ready gate is closed and in-flight producer is joined before reading.
    bool commit(core::ProjectDocument& document, core::ProjectHistory& history, std::string& error);

private:
    enum Phase : std::uint64_t { Idle = 0, Pending = 1, Active = 2, Ready = 3 };
    struct Captured { LiveMidiEvent event; std::int64_t sample = 0; };
    bool append(LiveMidiEvent event, std::int64_t sample) noexcept;
    void waitForProducer() const;
    void finishAudio(std::uint64_t word, std::int64_t end) noexcept;
    std::unique_ptr<Captured[]> events;
    std::atomic<std::uint32_t> count {0};
    std::atomic<unsigned> writers {0};
    std::atomic<std::uint64_t> phase {Idle}; // generation in high bits prevents stale reopen
    std::uint64_t generation = 0;
    std::atomic<bool> armed {false}, playingNow {false}, finishRequested {false}, overflow {false};
    std::atomic<std::int64_t> startSample {0}, endSample {0};
    std::atomic<double> startTime {0};
    std::int64_t previousEnd = 0; // audio-only
    core::EntityId projectId, sequenceId;
    std::int64_t rate = 48000, bpm = 120000; // immutable while capture is pending/active/ready
    core::MusicalTick loopTicks = 0;
};

} // namespace essekstudio::engine

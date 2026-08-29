#include <essekstudio/engine/Sampler.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/PianoRollPlayback.h>

#include <limits>

namespace essekstudio::engine {
namespace {

constexpr std::uint32_t liveQueueMask = samplerLiveQueueCapacity - 1;

static_assert((samplerLiveQueueCapacity & liveQueueMask) == 0,
              "sampler live queue capacity must be a power of two");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
static_assert(std::atomic<int>::is_always_lock_free);

void mixVoiceSpan(const PreparedBuffer& buffer,
                  std::int64_t sourceOffset,
                  std::int64_t count,
                  float* const* channels,
                  int destOffset,
                  int channelCount,
                  float gain) noexcept
{
    if (count <= 0 || destOffset < 0)
        return;

    const int mixChannels = channelCount < 2 ? channelCount : 2;

    for (int channel = 0; channel < mixChannels; ++channel)
    {
        if (channels == nullptr || channels[channel] == nullptr)
            continue;

        const float* source = snapshotChannel(buffer, channel);
        if (source == nullptr)
            continue;

        float* dest = channels[channel] + destOffset;
        const float* src = source + sourceOffset;
        if (gain == 1.0f)
        {
            for (std::int64_t i = 0; i < count; ++i)
                dest[i] += src[i];
        }
        else
        {
            for (std::int64_t i = 0; i < count; ++i)
                dest[i] += src[i] * gain;
        }
    }
}

[[nodiscard]] const PreparedBuffer* sourceBuffer(const EngineSnapshot& snapshot, int sourceIndex) noexcept
{
    if (sourceIndex < 0 || sourceIndex >= static_cast<int>(snapshot.samplerSources.size()))
        return nullptr;

    const int bufferIndex = snapshot.samplerSources[static_cast<std::size_t>(sourceIndex)].bufferIndex;
    if (bufferIndex < 0 || bufferIndex >= static_cast<int>(snapshot.buffers.size()))
        return nullptr;

    return &snapshot.buffers[static_cast<std::size_t>(bufferIndex)];
}

[[nodiscard]] const PreparedBuffer* voiceBuffer(const EngineSnapshot& snapshot, int bufferIndex) noexcept
{
    if (bufferIndex < 0 || bufferIndex >= static_cast<int>(snapshot.buffers.size()))
        return nullptr;
    return &snapshot.buffers[static_cast<std::size_t>(bufferIndex)];
}

[[nodiscard]] bool absoluteStepOrdinal(std::int64_t cycle,
                                       int stepCount,
                                       int stepIndex,
                                       std::int64_t& out) noexcept
{
    if (cycle < 0 || stepCount <= 0 || stepIndex < 0)
        return false;
    const auto count = static_cast<std::int64_t>(stepCount);
    if (cycle > 0 && count > std::numeric_limits<std::int64_t>::max() / cycle)
        return false;
    const auto product = cycle * count;
    const auto index = static_cast<std::int64_t>(stepIndex);
    if (product > std::numeric_limits<std::int64_t>::max() - index)
        return false;
    out = product + index;
    return true;
}

void forEachPatternEventInRange(const EngineSnapshot& snapshot,
                                std::int64_t rangeStart,
                                std::int64_t rangeEnd,
                                bool requireStartInRange,
                                const auto& visitor) noexcept
{
    const auto& pattern = snapshot.preparedPattern;
    if (pattern.stepCount <= 0
        || pattern.events.empty()
        || pattern.sampleRate <= 0
        || !core::isValidMilliBpm(pattern.milliBpm)
        || rangeEnd <= rangeStart)
        return;

    const auto lookbackStart = rangeStart < 0 ? 0 : rangeStart;
    const auto firstFloor = core::patternStepFloor(lookbackStart, pattern.sampleRate, pattern.milliBpm);
    const auto lastSample = rangeEnd > 0 ? rangeEnd - 1 : 0;
    const auto lastFloor = core::patternStepFloor(lastSample, pattern.sampleRate, pattern.milliBpm);

    std::int64_t startCycle = firstFloor / pattern.stepCount;
    if (startCycle > 0)
        --startCycle;
    std::int64_t endCycle = lastFloor / pattern.stepCount;
    if (endCycle < std::numeric_limits<std::int64_t>::max() - 2)
        endCycle += 2;

    for (std::int64_t cycle = startCycle; cycle <= endCycle; ++cycle)
    {
        for (const auto& event : pattern.events)
        {
            std::int64_t ordinal = 0;
            if (!absoluteStepOrdinal(cycle, pattern.stepCount, event.stepIndex, ordinal))
                continue;

            const auto sample = core::sampleForPatternStep(ordinal,
                                                           pattern.sampleRate,
                                                           pattern.milliBpm,
                                                           core::isValidMilliPercent(pattern.milliPercent)
                                                               ? pattern.milliPercent
                                                               : core::defaultMilliPercent);
            if (requireStartInRange)
            {
                if (sample < rangeStart || sample >= rangeEnd)
                    continue;
            }
            else if (sample >= rangeEnd)
            {
                continue;
            }

            visitor(event, sample);
        }
    }
}

void forEachArrangementEventInRange(const EngineSnapshot& snapshot,
                                    std::int64_t rangeStart,
                                    std::int64_t rangeEnd,
                                    bool requireStartInRange,
                                    const auto& visitor) noexcept
{
    const auto& arrangement = snapshot.arrangement;
    if (arrangement.clips.empty()
        || arrangement.sampleRate <= 0
        || !core::isValidMilliBpm(arrangement.milliBpm)
        || rangeEnd <= rangeStart)
        return;

    const auto milliPercent = core::isValidMilliPercent(arrangement.milliPercent)
                                  ? arrangement.milliPercent
                                  : core::defaultMilliPercent;
    const auto lookbackStart = rangeStart < 0 ? 0 : rangeStart;
    const auto firstFloor = core::patternStepFloor(lookbackStart, arrangement.sampleRate, arrangement.milliBpm);
    const auto lastSample = rangeEnd > 0 ? rangeEnd - 1 : 0;
    const auto lastFloor = core::patternStepFloor(lastSample, arrangement.sampleRate, arrangement.milliBpm);

    std::int64_t startG = firstFloor > 0 ? firstFloor - 1 : 0;
    std::int64_t endG = lastFloor;
    if (endG < std::numeric_limits<std::int64_t>::max() - 2)
        endG += 2;

    for (std::int64_t songStep = startG; songStep <= endG; ++songStep)
    {
        const auto sample = core::sampleForPatternStep(songStep,
                                                       arrangement.sampleRate,
                                                       arrangement.milliBpm,
                                                       milliPercent);
        if (requireStartInRange)
        {
            if (sample < rangeStart || sample >= rangeEnd)
                continue;
        }
        else if (sample >= rangeEnd)
        {
            continue;
        }

        for (const auto& clip : arrangement.clips)
        {
            if (songStep < clip.startStep || clip.lengthSteps < 1)
                continue;
            if (clip.lengthSteps > std::numeric_limits<std::int64_t>::max() - clip.startStep)
                continue;
            const auto clipEnd = clip.startStep + clip.lengthSteps;
            if (songStep >= clipEnd)
                continue;
            if (clip.patternIndex < 0 || clip.patternIndex >= static_cast<int>(arrangement.patterns.size()))
                continue;

            const auto& pattern = arrangement.patterns[static_cast<std::size_t>(clip.patternIndex)];
            if (pattern.stepCount <= 0)
                continue;

            const auto localStep = (songStep - clip.startStep) % static_cast<std::int64_t>(pattern.stepCount);
            for (const auto& event : pattern.events)
            {
                if (event.stepIndex != static_cast<int>(localStep))
                    continue;
                visitor(event, sample);
            }
        }
    }
}

[[nodiscard]] bool multiplyCheckedU64(std::uint64_t left, std::uint64_t right, std::uint64_t& out) noexcept
{
    if (left != 0 && right > std::numeric_limits<std::uint64_t>::max() / left)
        return false;
    out = left * right;
    return true;
}

} // namespace

void SamplerEngine::requestLiveTrigger(int sourceIndex) noexcept
{
    if (sourceIndex < 0)
        return;

    const auto write = writeIndex.load(std::memory_order_relaxed);
    const auto read = readIndex.load(std::memory_order_acquire);
    if ((write - read) >= samplerLiveQueueCapacity)
        readIndex.store(write - samplerLiveQueueCapacity + 1, std::memory_order_release);

    liveCommands[write & liveQueueMask].store(static_cast<std::uint32_t>(sourceIndex), std::memory_order_relaxed);
    writeIndex.store(write + 1, std::memory_order_release);
}

void SamplerEngine::reset() noexcept
{
    for (auto& voice : voices)
        voice = Voice {};
    activeCount = 0;
    liveMidiCount = 0;
    hasPosition = false;
    nextSample = 0;
    liveAuditionSample = 0;
    snapshotGeneration = 0;
    liveMidi.drain();
    (void) liveMidi.consumePanic();
    publishActiveCount();
}

int SamplerEngine::activeVoiceCount() const noexcept
{
    return publishedActiveCount.load(std::memory_order_relaxed);
}

int SamplerEngine::activeLiveMidiVoiceCount() const noexcept
{
    return publishedLiveMidiCount.load(std::memory_order_relaxed);
}

int SamplerEngine::pendingLiveTriggerCount() const noexcept
{
    const auto write = writeIndex.load(std::memory_order_acquire);
    const auto read = readIndex.load(std::memory_order_relaxed);
    return static_cast<int>(write - read);
}

std::uint32_t SamplerEngine::pendingLiveMidiCount() const noexcept
{
    return liveMidi.size();
}

bool SamplerEngine::liveQueueIsLockFree() noexcept
{
    return std::atomic<std::uint32_t>::is_always_lock_free
        && std::atomic<int>::is_always_lock_free;
}

bool SamplerEngine::liveMidiQueueIsLockFree() noexcept
{
    return LiveMidiQueue::isLockFree();
}

bool SamplerEngine::pushLiveMidi(const LiveMidiEvent& event) noexcept
{
    return liveMidi.push(event);
}

bool SamplerEngine::pushLiveMidiMessage(const juce::MidiMessage& message) noexcept
{
    LiveMidiEvent event;
    if (!tryMakeLiveMidiEvent(message, event))
        return true;
    return liveMidi.push(event);
}

void SamplerEngine::requestLiveMidiPanic() noexcept
{
    liveMidi.requestPanic();
}

void SamplerEngine::publishActiveCount() noexcept
{
    publishedActiveCount.store(activeCount, std::memory_order_relaxed);
    int live = 0;
    for (const auto& voice : voices)
    {
        if (voice.active && voice.isLiveMidi)
            ++live;
    }
    liveMidiCount = live;
    publishedLiveMidiCount.store(live, std::memory_order_relaxed);
}

int SamplerEngine::allocateVoice() noexcept
{
    for (int i = 0; i < maxSamplerVoices; ++i)
    {
        if (!voices[i].active)
            return i;
    }

    int steal = 0;
    for (int i = 1; i < maxSamplerVoices; ++i)
    {
        if (voices[i].startSample < voices[steal].startSample)
            steal = i;
    }

    voices[steal].active = false;
    --activeCount;
    return steal;
}

void SamplerEngine::clearLiveMidiMetadata(Voice& voice) noexcept
{
    voice.isLiveMidi = false;
    voice.midiChannel = 0;
    voice.midiPitch = 0;
    voice.liveSequenceNumber = 0;
}

void SamplerEngine::startVoice(const EngineSnapshot& snapshot,
                               int sourceIndex,
                               std::int64_t startSample,
                               std::int64_t sourceFrame,
                               float gain,
                               int mixerChannelIndex) noexcept
{
    if (sourceIndex < 0 || sourceFrame < 0)
        return;

    const auto* buffer = sourceBuffer(snapshot, sourceIndex);
    if (buffer == nullptr || buffer->frameCount <= 0 || sourceFrame >= buffer->frameCount)
        return;
    if (sourceFrame >= (std::int64_t {1} << 32))
        return;

    const int index = allocateVoice();
    auto& voice = voices[index];
    voice.active = true;
    voice.gated = false;
    voice.pitched = false;
    voice.sourceIndex = sourceIndex;
    voice.bufferIndex = snapshot.samplerSources[static_cast<std::size_t>(sourceIndex)].bufferIndex;
    voice.sourceFrame = sourceFrame;
    voice.startSample = startSample;
    voice.noteOffSample = 0;
    voice.phaseIncrementQ32 = phaseOneQ32;
    voice.sourcePhaseQ32 = static_cast<std::uint64_t>(sourceFrame) << 32;
    voice.gain = gain;
    voice.mixerChannelIndex = mixerChannelIndex < 0 ? 0 : mixerChannelIndex;
    clearLiveMidiMetadata(voice);
    ++activeCount;
}

void SamplerEngine::startPitchedVoice(const EngineSnapshot& snapshot,
                                      int sourceIndex,
                                      std::int64_t startSample,
                                      std::uint64_t sourcePhaseQ32,
                                      std::uint64_t phaseIncrementQ32,
                                      std::int64_t noteOffSample,
                                      float gain,
                                      int mixerChannelIndex) noexcept
{
    if (sourceIndex < 0 || phaseIncrementQ32 == 0 || noteOffSample <= startSample)
        return;

    const auto* buffer = sourceBuffer(snapshot, sourceIndex);
    if (buffer == nullptr || buffer->frameCount <= 0)
        return;
    const auto indexFrame = static_cast<std::int64_t>(sourcePhaseQ32 >> 32);
    if (indexFrame < 0 || indexFrame >= buffer->frameCount)
        return;

    const int index = allocateVoice();
    auto& voice = voices[index];
    voice.active = true;
    voice.gated = true;
    voice.pitched = true;
    voice.sourceIndex = sourceIndex;
    voice.bufferIndex = snapshot.samplerSources[static_cast<std::size_t>(sourceIndex)].bufferIndex;
    voice.sourceFrame = indexFrame;
    voice.startSample = startSample;
    voice.noteOffSample = noteOffSample;
    voice.sourcePhaseQ32 = sourcePhaseQ32;
    voice.phaseIncrementQ32 = phaseIncrementQ32;
    voice.gain = gain;
    voice.mixerChannelIndex = mixerChannelIndex < 0 ? 0 : mixerChannelIndex;
    clearLiveMidiMetadata(voice);
    ++activeCount;
}

void SamplerEngine::startLiveMidiVoice(const EngineSnapshot& snapshot,
                                       int sourceIndex,
                                       std::int64_t startSample,
                                       std::uint64_t phaseIncrementQ32,
                                       float gain,
                                       int mixerChannelIndex,
                                       const LiveMidiEvent& event) noexcept
{
    if (sourceIndex < 0 || phaseIncrementQ32 == 0 || !(gain > 0.0f))
        return;

    const auto* buffer = sourceBuffer(snapshot, sourceIndex);
    if (buffer == nullptr || buffer->frameCount <= 0)
        return;

    const int index = allocateVoice();
    auto& voice = voices[index];
    voice.active = true;
    voice.gated = false;
    voice.pitched = true;
    voice.isLiveMidi = true;
    voice.sourceIndex = sourceIndex;
    voice.bufferIndex = snapshot.samplerSources[static_cast<std::size_t>(sourceIndex)].bufferIndex;
    voice.sourceFrame = 0;
    voice.startSample = startSample;
    voice.noteOffSample = 0;
    voice.sourcePhaseQ32 = 0;
    voice.phaseIncrementQ32 = phaseIncrementQ32;
    voice.gain = gain;
    voice.mixerChannelIndex = mixerChannelIndex < 0 ? 0 : mixerChannelIndex;
    voice.midiChannel = event.channel;
    voice.midiPitch = event.pitch;
    voice.liveSequenceNumber = event.sequenceNumber;
    ++activeCount;
    ++liveMidiCount;
}

void SamplerEngine::drainLiveTriggers(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept
{
    auto read = readIndex.load(std::memory_order_relaxed);
    const auto write = writeIndex.load(std::memory_order_acquire);

    while (read != write)
    {
        const auto raw = liveCommands[read & liveQueueMask].load(std::memory_order_relaxed);
        const auto sourceIndex = static_cast<int>(raw);
        if (sourceBuffer(snapshot, sourceIndex) != nullptr)
            startVoice(snapshot, sourceIndex, blockStart, 0);
        ++read;
    }

    readIndex.store(read, std::memory_order_release);
}

void SamplerEngine::consumeLiveMidi(const EngineSnapshot& snapshot, std::int64_t liveBlockStart) noexcept
{
    LiveMidiEvent event;
    while (liveMidi.pop(event))
    {
        if (event.kind == LiveMidiKind::NoteOn)
            startLiveMidiNote(snapshot, event, liveBlockStart);
        else
            stopLiveMidiNote(event);
    }
}

void SamplerEngine::startLiveMidiNote(const EngineSnapshot& snapshot,
                                      const LiveMidiEvent& event,
                                      std::int64_t liveBlockStart) noexcept
{
    const auto& instrument = snapshot.liveMidi;
    if (!instrument.playable || event.pitch >= liveMidiPitchCount || event.velocity == 0)
        return;

    const auto increment = instrument.phaseIncrementQ32[event.pitch];
    if (increment == 0)
        return;

    const float gain = instrument.velocityGain[event.velocity];
    if (!(gain > 0.0f))
        return;

    startLiveMidiVoice(snapshot,
                       instrument.sourceIndex,
                       liveBlockStart,
                       increment,
                       gain,
                       instrument.mixerChannelIndex,
                       event);
}

void SamplerEngine::stopLiveMidiNote(const LiveMidiEvent& event) noexcept
{
    int oldest = -1;
    for (int i = 0; i < maxSamplerVoices; ++i)
    {
        const auto& voice = voices[i];
        if (!voice.active || !voice.isLiveMidi)
            continue;
        if (voice.midiChannel != event.channel || voice.midiPitch != event.pitch)
            continue;
        if (oldest < 0 || voice.liveSequenceNumber < voices[oldest].liveSequenceNumber)
            oldest = i;
    }

    if (oldest < 0)
        return;

    voices[oldest].active = false;
    --activeCount;
}

void SamplerEngine::stopAllLiveMidiVoices() noexcept
{
    for (auto& voice : voices)
    {
        if (!voice.active || !voice.isLiveMidi)
            continue;
        voice.active = false;
        --activeCount;
    }
}

void SamplerEngine::reconstructLateVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept
{
    for (const auto& trigger : snapshot.samplerTriggers)
    {
        if (trigger.startSample >= blockStart)
            continue;

        const auto* buffer = sourceBuffer(snapshot, trigger.sourceIndex);
        if (buffer == nullptr || buffer->frameCount <= 0)
            continue;

        const auto elapsed = blockStart - trigger.startSample;
        if (elapsed >= buffer->frameCount)
            continue;

        startVoice(snapshot, trigger.sourceIndex, trigger.startSample, elapsed, trigger.gain,
                   trigger.mixerChannelIndex);
    }
}

void SamplerEngine::reconstructLatePatternVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept
{
    std::int64_t maxFrames = 0;
    for (const auto& event : snapshot.preparedPattern.events)
    {
        const auto* buffer = sourceBuffer(snapshot, event.sourceIndex);
        if (buffer != nullptr && buffer->frameCount > maxFrames)
            maxFrames = buffer->frameCount;
    }
    if (maxFrames <= 0)
        return;

    const auto earliest = blockStart > maxFrames ? blockStart - maxFrames : 0;
    forEachPatternEventInRange(snapshot, earliest, blockStart, false,
                               [&](const PreparedPatternEvent& event, std::int64_t sample) noexcept
                               {
                                   if (sample >= blockStart)
                                       return;
                                   const auto* buffer = sourceBuffer(snapshot, event.sourceIndex);
                                   if (buffer == nullptr || buffer->frameCount <= 0)
                                       return;
                                   const auto elapsed = blockStart - sample;
                                   if (elapsed <= 0 || elapsed >= buffer->frameCount)
                                       return;
                                   startVoice(snapshot, event.sourceIndex, sample, elapsed, event.gain,
                                              event.mixerChannelIndex);
                               });
}

void SamplerEngine::reconstructLateArrangementVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept
{
    std::int64_t maxFrames = 0;
    for (const auto& pattern : snapshot.arrangement.patterns)
    {
        for (const auto& event : pattern.events)
        {
            const auto* buffer = sourceBuffer(snapshot, event.sourceIndex);
            if (buffer != nullptr && buffer->frameCount > maxFrames)
                maxFrames = buffer->frameCount;
        }
    }
    if (maxFrames <= 0)
        return;

    const auto earliest = blockStart > maxFrames ? blockStart - maxFrames : 0;
    forEachArrangementEventInRange(snapshot, earliest, blockStart, false,
                                   [&](const PreparedPatternEvent& event, std::int64_t sample) noexcept
                                   {
                                       if (sample >= blockStart)
                                           return;
                                       const auto* buffer = sourceBuffer(snapshot, event.sourceIndex);
                                       if (buffer == nullptr || buffer->frameCount <= 0)
                                           return;
                                       const auto elapsed = blockStart - sample;
                                       if (elapsed <= 0 || elapsed >= buffer->frameCount)
                                           return;
                                       startVoice(snapshot, event.sourceIndex, sample, elapsed, event.gain,
                                                  event.mixerChannelIndex);
                                   });
}

void SamplerEngine::fireScheduledTriggers(const EngineSnapshot& snapshot,
                                          std::int64_t blockStart,
                                          std::int64_t blockEnd) noexcept
{
    for (const auto& trigger : snapshot.samplerTriggers)
    {
        if (trigger.startSample < blockStart || trigger.startSample >= blockEnd)
            continue;
        if (sourceBuffer(snapshot, trigger.sourceIndex) == nullptr)
            continue;

        startVoice(snapshot, trigger.sourceIndex, trigger.startSample, 0, trigger.gain,
                   trigger.mixerChannelIndex);
    }
}

void SamplerEngine::firePatternEvents(const EngineSnapshot& snapshot,
                                      std::int64_t blockStart,
                                      std::int64_t blockEnd) noexcept
{
    forEachPatternEventInRange(snapshot, blockStart, blockEnd, true,
                               [&](const PreparedPatternEvent& event, std::int64_t sample) noexcept
                               {
                                   startVoice(snapshot, event.sourceIndex, sample, 0, event.gain,
                                              event.mixerChannelIndex);
                               });
}

void SamplerEngine::fireArrangementEvents(const EngineSnapshot& snapshot,
                                          std::int64_t blockStart,
                                          std::int64_t blockEnd) noexcept
{
    forEachArrangementEventInRange(snapshot, blockStart, blockEnd, true,
                                   [&](const PreparedPatternEvent& event, std::int64_t sample) noexcept
                                   {
                                       startVoice(snapshot, event.sourceIndex, sample, 0, event.gain,
                                                  event.mixerChannelIndex);
                                   });
}

void SamplerEngine::firePianoRollEvents(const EngineSnapshot& snapshot,
                                        std::int64_t blockStart,
                                        std::int64_t blockEnd) noexcept
{
    for (const auto& note : snapshot.pianoRoll.notes)
    {
        if (note.noteOnSample < blockStart || note.noteOnSample >= blockEnd)
            continue;
        startPitchedVoice(snapshot,
                          note.sourceIndex,
                          note.noteOnSample,
                          0,
                          note.phaseIncrementQ32,
                          note.noteOffSample,
                          note.gain,
                          note.mixerChannelIndex);
    }
}

void forEachPianoRollArrangementNote(const EngineSnapshot& snapshot,
                                      std::int64_t rangeStart,
                                      std::int64_t rangeEnd,
                                      bool requireStartInRange,
                                      const auto& visitor) noexcept
{
    const auto& arrangement = snapshot.pianoRollArrangement;
    if (arrangement.clips.empty()
        || arrangement.sampleRate <= 0
        || !core::isValidMilliBpm(arrangement.milliBpm)
        || rangeEnd <= rangeStart)
        return;

    for (const auto& clip : arrangement.clips)
    {
        if (clip.sequenceIndex < 0 || clip.sequenceIndex >= static_cast<int>(arrangement.sequences.size()))
            continue;
        if (clip.lengthTicks < 1)
            continue;

        const auto clipStartSample = core::sampleForMusicalTick(clip.startTick,
                                                                  arrangement.sampleRate,
                                                                  arrangement.milliBpm);
        if (clip.lengthTicks > std::numeric_limits<core::MusicalTick>::max() - clip.startTick)
            continue;
        const auto clipEndSample = core::sampleForMusicalTick(clip.startTick + clip.lengthTicks,
                                                              arrangement.sampleRate,
                                                              arrangement.milliBpm);
        if (clipEndSample <= rangeStart || clipStartSample >= rangeEnd)
            continue;

        const auto& sequence = arrangement.sequences[static_cast<std::size_t>(clip.sequenceIndex)];
        for (const auto& note : sequence.notes)
        {
            std::int64_t onSample = 0;
            std::int64_t offSample = 0;
            if (!pianoRollArrangementOccurrence(clip.startTick,
                                             clip.lengthTicks,
                                             note,
                                             arrangement.sampleRate,
                                             arrangement.milliBpm,
                                             onSample,
                                             offSample))
                continue;

            if (requireStartInRange)
            {
                if (onSample < rangeStart || onSample >= rangeEnd)
                    continue;
            }
            else if (onSample >= rangeEnd)
            {
                continue;
            }

            visitor(note, onSample, offSample);
        }
    }
}

void SamplerEngine::firePianoRollArrangementEvents(const EngineSnapshot& snapshot,
                                                 std::int64_t blockStart,
                                                 std::int64_t blockEnd) noexcept
{
    forEachPianoRollArrangementNote(snapshot, blockStart, blockEnd, true,
                                      [&](const PreparedPianoRollNote& note,
                                          std::int64_t onSample,
                                          std::int64_t offSample) noexcept
                                      {
                                          startPitchedVoice(snapshot,
                                                            note.sourceIndex,
                                                            onSample,
                                                            0,
                                                            note.phaseIncrementQ32,
                                                            offSample,
                                                            note.gain,
                                                            note.mixerChannelIndex);
                                      });
}

void SamplerEngine::reconstructLatePianoRollVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept
{
    for (const auto& note : snapshot.pianoRoll.notes)
    {
        if (note.noteOnSample >= blockStart || note.noteOffSample <= blockStart)
            continue;

        const auto elapsed = blockStart - note.noteOnSample;
        if (elapsed <= 0)
            continue;

        std::uint64_t phase = 0;
        if (!multiplyCheckedU64(static_cast<std::uint64_t>(elapsed), note.phaseIncrementQ32, phase))
            continue;

        startPitchedVoice(snapshot,
                          note.sourceIndex,
                          note.noteOnSample,
                          phase,
                          note.phaseIncrementQ32,
                          note.noteOffSample,
                          note.gain,
                          note.mixerChannelIndex);
    }
}

void SamplerEngine::reconstructLatePianoRollArrangementVoices(const EngineSnapshot& snapshot,
                                                             std::int64_t blockStart) noexcept
{
    forEachPianoRollArrangementNote(snapshot, 0, blockStart, false,
                                      [&](const PreparedPianoRollNote& note,
                                          std::int64_t onSample,
                                          std::int64_t offSample) noexcept
                                      {
                                          if (onSample >= blockStart || offSample <= blockStart)
                                              return;
                                          const auto elapsed = blockStart - onSample;
                                          if (elapsed <= 0)
                                              return;
                                          std::uint64_t phase = 0;
                                          if (!multiplyCheckedU64(static_cast<std::uint64_t>(elapsed),
                                                                     note.phaseIncrementQ32,
                                                                     phase))
                                              return;
                                          startPitchedVoice(snapshot,
                                                            note.sourceIndex,
                                                            onSample,
                                                            phase,
                                                            note.phaseIncrementQ32,
                                                            offSample,
                                                            note.gain,
                                                            note.mixerChannelIndex);
                                      });
}

void SamplerEngine::mixVoices(const EngineSnapshot& snapshot,
                              std::int64_t blockStart,
                              std::int64_t liveBlockStart,
                              int sampleCount,
                              float* const* channels,
                              int channelCount,
                              const MixerAccum* mixer,
                              bool mixNonLive) noexcept
{
    const auto blockEnd = blockStart + static_cast<std::int64_t>(sampleCount);
    const auto liveBlockEnd = liveBlockStart + static_cast<std::int64_t>(sampleCount);

    for (auto& voice : voices)
    {
        if (!voice.active)
            continue;
        if (!mixNonLive && !voice.isLiveMidi)
            continue;

        const auto* buffer = voiceBuffer(snapshot, voice.bufferIndex);
        if (buffer == nullptr || buffer->frameCount <= 0 || voice.sourceFrame >= buffer->frameCount)
        {
            voice.active = false;
            --activeCount;
            continue;
        }

        float* bus[2] = { nullptr, nullptr };
        float* const* dest = channels;
        int destCount = channelCount;
        if (mixer != nullptr)
        {
            if (mixer->validIndex(voice.mixerChannelIndex))
            {
                bus[0] = mixer->left[voice.mixerChannelIndex];
                bus[1] = mixer->right[voice.mixerChannelIndex];
                dest = bus;
                destCount = 2;
            }
            else
            {
                dest = nullptr;
                destCount = 0;
            }
        }

        const auto clock = voice.isLiveMidi ? liveBlockStart : blockStart;
        const auto clockEnd = voice.isLiveMidi ? liveBlockEnd : blockEnd;
        int destOffset = 0;
        const bool startsThisBlock = voice.startSample >= clock
                                     && voice.startSample < clockEnd
                                     && voice.sourceFrame == 0
                                     && voice.sourcePhaseQ32 == 0;
        if (startsThisBlock)
            destOffset = static_cast<int>(voice.startSample - clock);

        const auto destRemaining = static_cast<std::int64_t>(sampleCount) - static_cast<std::int64_t>(destOffset);
        if (destRemaining <= 0)
            continue;

        const bool unity = voice.phaseIncrementQ32 == phaseOneQ32
                           && (voice.sourcePhaseQ32 & 0xFFFFFFFFull) == 0;
        if (!voice.pitched || unity)
        {
            const auto sourceRemaining = buffer->frameCount - voice.sourceFrame;
            auto count = sourceRemaining < destRemaining ? sourceRemaining : destRemaining;
            if (voice.gated)
            {
                const auto absStart = (voice.isLiveMidi ? liveBlockStart : blockStart)
                                      + static_cast<std::int64_t>(destOffset);
                const auto untilOff = voice.noteOffSample - absStart;
                if (untilOff <= 0)
                {
                    voice.active = false;
                    --activeCount;
                    continue;
                }
                if (untilOff < count)
                    count = untilOff;
            }
            if (count <= 0)
            {
                voice.active = false;
                --activeCount;
                continue;
            }

            mixVoiceSpan(*buffer, voice.sourceFrame, count, dest, destOffset, destCount, voice.gain);
            voice.sourceFrame += count;
            voice.sourcePhaseQ32 = static_cast<std::uint64_t>(voice.sourceFrame) << 32;
            const auto mixedStart = (voice.isLiveMidi ? liveBlockStart : blockStart)
                                    + static_cast<std::int64_t>(destOffset);
            if (voice.sourceFrame >= buffer->frameCount
                || (voice.gated && mixedStart + count >= voice.noteOffSample))
            {
                voice.active = false;
                --activeCount;
            }
            continue;
        }

        const int mixChannels = destCount < 2 ? destCount : 2;
        const float fracScale = 1.0f / 4294967296.0f;
        for (int i = destOffset; i < sampleCount; ++i)
        {
            const auto absSample = (voice.isLiveMidi ? liveBlockStart : blockStart) + static_cast<std::int64_t>(i);
            if (voice.gated && absSample >= voice.noteOffSample)
            {
                voice.active = false;
                --activeCount;
                break;
            }

            const auto index = static_cast<std::int64_t>(voice.sourcePhaseQ32 >> 32);
            if (index < 0 || index >= buffer->frameCount)
            {
                voice.active = false;
                --activeCount;
                break;
            }

            const auto fracBits = voice.sourcePhaseQ32 & 0xFFFFFFFFull;
            const float frac = static_cast<float>(fracBits) * fracScale;
            for (int channel = 0; channel < mixChannels; ++channel)
            {
                if (dest == nullptr || dest[channel] == nullptr)
                    continue;
                const float* source = snapshotChannel(*buffer, channel);
                if (source == nullptr)
                    continue;
                const float first = source[index];
                const float second = (index + 1 < buffer->frameCount) ? source[index + 1] : first;
                dest[channel][i] += (first + (second - first) * frac) * voice.gain;
            }

            if (voice.sourcePhaseQ32 > std::numeric_limits<std::uint64_t>::max() - voice.phaseIncrementQ32)
            {
                voice.active = false;
                --activeCount;
                break;
            }
            voice.sourcePhaseQ32 += voice.phaseIncrementQ32;
            voice.sourceFrame = static_cast<std::int64_t>(voice.sourcePhaseQ32 >> 32);
        }
    }
}

void SamplerEngine::mix(const EngineSnapshot& snapshot,
                        std::int64_t blockStart,
                        int sampleCount,
                        float* const* channels,
                        int channelCount,
                        const MixerAccum* mixer,
                        bool playing) noexcept
{
    if (sampleCount <= 0 || channelCount <= 0 || blockStart < 0)
        return;
    if (mixer == nullptr && channels == nullptr)
        return;

    if (liveMidi.consumePanic())
    {
        stopAllLiveMidiVoices();
        liveMidi.drain();
    }

    if (playing)
    {
        // Reset only on a position discontinuity. A new snapshot generation (pattern
        // selection, arrangement edit, velocity/swing, tempo, or Pattern/Song mode)
        // keeps already-started voices and does not reconstruct past events from the
        // newly published snapshot. Future triggers come from the snapshot that is
        // active for this block. Live MIDI voices survive transport seeks.
        const bool seek = !hasPosition || nextSample != blockStart;
        if (seek)
        {
            for (auto& voice : voices)
            {
                if (voice.active && voice.isLiveMidi)
                    continue;
                if (voice.active)
                    --activeCount;
                voice = Voice {};
            }
            reconstructLateVoices(snapshot, blockStart);
            reconstructLatePatternVoices(snapshot, blockStart);
            reconstructLateArrangementVoices(snapshot, blockStart);
            reconstructLatePianoRollVoices(snapshot, blockStart);
            reconstructLatePianoRollArrangementVoices(snapshot, blockStart);
            hasPosition = true;
        }

        snapshotGeneration = snapshot.generation;
        drainLiveTriggers(snapshot, blockStart);
        const auto blockEnd = blockStart + static_cast<std::int64_t>(sampleCount);
        fireScheduledTriggers(snapshot, blockStart, blockEnd);
        firePatternEvents(snapshot, blockStart, blockEnd);
        fireArrangementEvents(snapshot, blockStart, blockEnd);
        firePianoRollArrangementEvents(snapshot, blockStart, blockEnd);
        firePianoRollEvents(snapshot, blockStart, blockEnd);
        consumeLiveMidi(snapshot, liveAuditionSample);
        mixVoices(snapshot, blockStart, liveAuditionSample, sampleCount, channels, channelCount, mixer, true);
        nextSample = blockEnd;
    }
    else
    {
        consumeLiveMidi(snapshot, liveAuditionSample);
        mixVoices(snapshot, blockStart, liveAuditionSample, sampleCount, channels, channelCount, mixer, false);
    }

    liveAuditionSample += static_cast<std::int64_t>(sampleCount);
    publishActiveCount();
}

} // namespace essekstudio::engine

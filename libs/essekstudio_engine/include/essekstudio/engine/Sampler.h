#pragma once

#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/LiveMidi.h>
#include <essekstudio/engine/PianoRollPlayback.h>

#include <atomic>
#include <cstdint>

namespace essekstudio::engine {

inline constexpr int maxSamplerVoices = 32;
inline constexpr int maxSamplerTriggers = 1024;
inline constexpr std::uint32_t samplerLiveQueueCapacity = 16;

// Bounded one-shot sampler. Voices, the live trigger queue, and the live MIDI
// SPSC queue are preallocated. mix() is the audio-callback path: no heap
// allocation, file I/O, mutex, or logging.
class SamplerEngine final
{
public:
    SamplerEngine() = default;

    SamplerEngine(const SamplerEngine&) = delete;
    SamplerEngine& operator=(const SamplerEngine&) = delete;

    // Message thread (or tests): queue a one-shot of sourceIndex at the next mixed block start.
    void requestLiveTrigger(int sourceIndex) noexcept;

    [[nodiscard]] LiveMidiQueue& liveMidiQueue() noexcept { return liveMidi; }
    [[nodiscard]] const LiveMidiQueue& liveMidiQueue() const noexcept { return liveMidi; }
    [[nodiscard]] bool pushLiveMidi(const LiveMidiEvent& event) noexcept;
    [[nodiscard]] bool pushLiveMidiMessage(const juce::MidiMessage& message) noexcept;
    void requestLiveMidiPanic() noexcept;

    // playing=false mixes only live-MIDI voices (transport stopped audition).
    // Default true preserves existing timeline tests.
    void mix(const EngineSnapshot& snapshot,
             std::int64_t blockStart,
             int sampleCount,
             float* const* channels,
             int channelCount,
             const MixerAccum* mixer = nullptr,
             bool playing = true) noexcept;

    void reset() noexcept;

    [[nodiscard]] int activeVoiceCount() const noexcept;
    [[nodiscard]] int activeLiveMidiVoiceCount() const noexcept;
    [[nodiscard]] int pendingLiveTriggerCount() const noexcept;
    [[nodiscard]] std::uint32_t pendingLiveMidiCount() const noexcept;
    [[nodiscard]] static bool liveQueueIsLockFree() noexcept;
    [[nodiscard]] static bool liveMidiQueueIsLockFree() noexcept;
    [[nodiscard]] static constexpr int voiceCapacity() noexcept { return maxSamplerVoices; }

private:
    struct Voice
    {
        bool active {false};
        bool gated {false};
        bool pitched {false};
        bool isLiveMidi {false};
        int sourceIndex {0};
        int bufferIndex {0};
        std::int64_t sourceFrame {0};
        std::int64_t startSample {0};
        std::int64_t noteOffSample {0};
        std::uint64_t sourcePhaseQ32 {0};
        std::uint64_t phaseIncrementQ32 {phaseOneQ32};
        float gain {1.0f};
        int mixerChannelIndex {0};
        std::uint8_t midiChannel {0};
        std::uint8_t midiPitch {0};
        std::uint64_t liveSequenceNumber {0};
    };

    void drainLiveTriggers(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept;
    void consumeLiveMidi(const EngineSnapshot& snapshot, std::int64_t liveBlockStart) noexcept;
    void startLiveMidiNote(const EngineSnapshot& snapshot,
                           const LiveMidiEvent& event,
                           std::int64_t liveBlockStart) noexcept;
    void stopLiveMidiNote(const LiveMidiEvent& event) noexcept;
    void stopAllLiveMidiVoices() noexcept;
    void reconstructLateVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept;
    void reconstructLatePatternVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept;
    void reconstructLateArrangementVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept;
    void reconstructLatePianoRollVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept;
    void reconstructLatePianoRollArrangementVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept;
    void fireScheduledTriggers(const EngineSnapshot& snapshot,
                               std::int64_t blockStart,
                               std::int64_t blockEnd) noexcept;
    void firePatternEvents(const EngineSnapshot& snapshot,
                           std::int64_t blockStart,
                           std::int64_t blockEnd) noexcept;
    void fireArrangementEvents(const EngineSnapshot& snapshot,
                               std::int64_t blockStart,
                               std::int64_t blockEnd) noexcept;
    void firePianoRollEvents(const EngineSnapshot& snapshot,
                             std::int64_t blockStart,
                             std::int64_t blockEnd) noexcept;
    void firePianoRollArrangementEvents(const EngineSnapshot& snapshot,
                                       std::int64_t blockStart,
                                       std::int64_t blockEnd) noexcept;
    void startVoice(const EngineSnapshot& snapshot,
                    int sourceIndex,
                    std::int64_t startSample,
                    std::int64_t sourceFrame,
                    float gain = 1.0f,
                    int mixerChannelIndex = 0) noexcept;
    void startPitchedVoice(const EngineSnapshot& snapshot,
                           int sourceIndex,
                           std::int64_t startSample,
                           std::uint64_t sourcePhaseQ32,
                           std::uint64_t phaseIncrementQ32,
                           std::int64_t noteOffSample,
                           float gain,
                           int mixerChannelIndex = 0) noexcept;
    void startLiveMidiVoice(const EngineSnapshot& snapshot,
                            int sourceIndex,
                            std::int64_t startSample,
                            std::uint64_t phaseIncrementQ32,
                            float gain,
                            int mixerChannelIndex,
                            const LiveMidiEvent& event) noexcept;
    void clearLiveMidiMetadata(Voice& voice) noexcept;
    [[nodiscard]] int allocateVoice() noexcept;
    void mixVoices(const EngineSnapshot& snapshot,
                   std::int64_t blockStart,
                   std::int64_t liveBlockStart,
                   int sampleCount,
                   float* const* channels,
                   int channelCount,
                   const MixerAccum* mixer,
                   bool mixNonLive) noexcept;
    void publishActiveCount() noexcept;

    Voice voices[maxSamplerVoices] {};
    std::int64_t nextSample {0};
    std::int64_t liveAuditionSample {0};
    std::uint64_t snapshotGeneration {0};
    bool hasPosition {false};
    int activeCount {0};
    int liveMidiCount {0};
    std::atomic<int> publishedActiveCount {0};
    std::atomic<int> publishedLiveMidiCount {0};

    std::atomic<std::uint32_t> writeIndex {0};
    std::atomic<std::uint32_t> readIndex {0};
    std::atomic<std::uint32_t> liveCommands[samplerLiveQueueCapacity] {};
    LiveMidiQueue liveMidi;
};

} // namespace essekstudio::engine

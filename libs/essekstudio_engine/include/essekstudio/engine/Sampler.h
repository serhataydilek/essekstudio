#pragma once

#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/PianoRollPlayback.h>

#include <atomic>
#include <cstdint>

namespace essekstudio::engine {

inline constexpr int maxSamplerVoices = 32;
inline constexpr int maxSamplerTriggers = 1024;
inline constexpr std::uint32_t samplerLiveQueueCapacity = 16;

// Bounded one-shot sampler. Voices and the live trigger queue are preallocated.
// mix() is the audio-callback path: no heap allocation, file I/O, mutex, or logging.
class SamplerEngine final
{
public:
    SamplerEngine() = default;

    SamplerEngine(const SamplerEngine&) = delete;
    SamplerEngine& operator=(const SamplerEngine&) = delete;

    // Message thread (or tests): queue a one-shot of sourceIndex at the next mixed block start.
    void requestLiveTrigger(int sourceIndex) noexcept;

    void mix(const EngineSnapshot& snapshot,
             std::int64_t blockStart,
             int sampleCount,
             float* const* channels,
             int channelCount,
             const MixerAccum* mixer = nullptr) noexcept;

    void reset() noexcept;

    [[nodiscard]] int activeVoiceCount() const noexcept;
    [[nodiscard]] int pendingLiveTriggerCount() const noexcept;
    [[nodiscard]] static bool liveQueueIsLockFree() noexcept;
    [[nodiscard]] static constexpr int voiceCapacity() noexcept { return maxSamplerVoices; }

private:
    struct Voice
    {
        bool active {false};
        bool gated {false};
        bool pitched {false};
        int sourceIndex {0};
        int bufferIndex {0};
        std::int64_t sourceFrame {0};
        std::int64_t startSample {0};
        std::int64_t noteOffSample {0};
        std::uint64_t sourcePhaseQ32 {0};
        std::uint64_t phaseIncrementQ32 {phaseOneQ32};
        float gain {1.0f};
        int mixerChannelIndex {0};
    };

    void drainLiveTriggers(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept;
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
    [[nodiscard]] int allocateVoice() noexcept;
    void mixVoices(const EngineSnapshot& snapshot,
                   std::int64_t blockStart,
                   int sampleCount,
                   float* const* channels,
                   int channelCount,
                   const MixerAccum* mixer) noexcept;
    void publishActiveCount() noexcept;

    Voice voices[maxSamplerVoices] {};
    std::int64_t nextSample {0};
    std::uint64_t snapshotGeneration {0};
    bool hasPosition {false};
    int activeCount {0};
    std::atomic<int> publishedActiveCount {0};

    std::atomic<std::uint32_t> writeIndex {0};
    std::atomic<std::uint32_t> readIndex {0};
    std::atomic<std::uint32_t> liveCommands[samplerLiveQueueCapacity] {};
};

} // namespace essekstudio::engine

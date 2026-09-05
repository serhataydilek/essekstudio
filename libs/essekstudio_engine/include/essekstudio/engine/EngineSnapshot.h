#pragma once

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Tempo.h>

#include <cstdint>
#include <vector>

namespace essekstudio::engine {

inline constexpr int maxPreparedMixerChannels = core::maxMixerChannels;
inline constexpr int maxMixerScratchFrames = 512;
inline constexpr int maxPreparedFxSlots = core::maxMixerFxSlots;

struct MixerAccum
{
    float* left[maxPreparedMixerChannels] {};
    float* right[maxPreparedMixerChannels] {};
    int channelCount {0};

    [[nodiscard]] bool validIndex(int index) const noexcept
    {
        return index >= 0 && index < channelCount && left[index] != nullptr && right[index] != nullptr;
    }
};

enum class PreparedFxKind : std::uint8_t
{
    UtilityGain,
    HardClip,
    ExternalPlugin
};

struct PreparedMixerFxSlot
{
    PreparedFxKind kind {PreparedFxKind::UtilityGain};
    bool bypass {false};
    float value {1.0f};
    int hostedIndex {-1};
    bool missing {false};
};

struct PreparedMixerChannel
{
    float linearGain {1.0f};
    float panLeft {1.0f};
    float panRight {1.0f};
    bool enabled {true};
    PreparedMixerFxSlot fx[maxPreparedFxSlots] {};
    int fxCount {0};
};

struct PreparedMixer
{
    std::vector<PreparedMixerChannel> channels;
    float masterGain {1.0f};
    bool masterMute {false};
    PreparedMixerFxSlot masterFx[maxPreparedFxSlots] {};
    int masterFxCount {0};
};

enum class PlaybackMode
{
    Pattern,
    Song,
    PianoRoll
};

struct PreparedBuffer
{
    int channelCount {0};
    std::int64_t frameCount {0};
    std::vector<float> planar;
};

struct PreparedClip
{
    std::int64_t startSample {0};
    std::int64_t lengthSamples {0};
    int bufferIndex {0};
    std::int64_t sourceStartSample {0};
    std::int64_t loopLengthSamples {0};
    bool loopEnabled {false};
    float leftGain {1.0f};
    float rightGain {1.0f};
    int mixerChannelIndex {0};
};

struct PreparedSamplerSource
{
    int bufferIndex {0};
};

struct PreparedSamplerTrigger
{
    std::int64_t startSample {0};
    int sourceIndex {0};
    float gain {1.0f};
    int mixerChannelIndex {0};
};

// One cycle of pattern events. Repeats are derived at mix time from absolute
// step ordinals; this vector is not expanded for future cycles.
struct PreparedPatternEvent
{
    int stepIndex {0};
    int sourceIndex {0};
    int channelOrder {0};
    float gain {1.0f};
    int mixerChannelIndex {0};
};

struct PreparedPattern
{
    int stepCount {0};
    std::int64_t milliBpm {0};
    std::int64_t milliPercent {0};
    std::int64_t sampleRate {0};
    std::vector<PreparedPatternEvent> events;
};

// One playlist Pattern clip. Repetitions are derived at mix time; this is not
// expanded into per-cycle events.
struct PreparedArrangementClip
{
    int orderIndex {0};
    int patternIndex {0};
    std::int64_t startStep {0};
    std::int64_t lengthSteps {0};
};

struct PreparedArrangement
{
    std::int64_t milliBpm {0};
    std::int64_t milliPercent {0};
    std::int64_t sampleRate {0};
    std::vector<PreparedPattern> patterns;
    std::vector<PreparedArrangementClip> clips;
};

// Finite Piano Roll. Notes play once from transport origin in Piano Roll mode.
// startTick/lengthTicks are sequence-relative musical positions used by Song
// arrangement; noteOn/Off samples are origin-relative for Piano Roll mode.
struct PreparedPianoRollNote
{
    core::MusicalTick startTick {0};
    core::MusicalTick lengthTicks {0};
    std::int64_t noteOnSample {0};
    std::int64_t noteOffSample {0};
    int sourceIndex {0};
    std::uint64_t orderIndex {0};
    std::uint64_t phaseIncrementQ32 {0};
    float gain {1.0f};
    int mixerChannelIndex {0};
};

struct PreparedPianoRoll
{
    std::int64_t milliBpm {0};
    std::int64_t sampleRate {0};
    int rootPitch {60};
    std::vector<PreparedPianoRollNote> notes;
};

// One playlist Piano Roll clip. Sequence notes are offset by startTick and
// gated at clip end. There is no automatic sequence repetition.
struct PreparedPianoRollArrangementClip
{
    int orderIndex {0};
    int sequenceIndex {0};
    core::MusicalTick startTick {0};
    core::MusicalTick lengthTicks {0};
};

struct PreparedPianoRollArrangement
{
    std::int64_t milliBpm {0};
    std::int64_t sampleRate {0};
    std::vector<PreparedPianoRoll> sequences;
    std::vector<PreparedPianoRollArrangementClip> clips;
};

inline constexpr int liveMidiPitchCount = 128;
inline constexpr int liveMidiVelocityCount = 128;

// Compiled from the selected PianoRollSequence on the control thread.
// Audio callback NoteOn reads these tables; it does not call exp2/pow.
struct PreparedLiveMidiInstrument
{
    bool playable {false};
    int sourceIndex {-1};
    int mixerChannelIndex {0};
    std::uint64_t phaseIncrementQ32[liveMidiPitchCount] {};
    float velocityGain[liveMidiVelocityCount] {};
};

struct HostedNoteEvent
{
    std::int64_t sample {0};
    int pitch {60};
    int velocity {0}; // zero means note off
};

struct PreparedInstrument
{
    std::uint64_t runtimeToken {0};
    int hostedIndex {-1};
    int mixerChannelIndex {0};
    bool bypass {false};
    std::vector<HostedNoteEvent> events;
};

struct EngineSnapshot
{
    std::uint64_t generation {0};
    double renderSampleRate {0.0};
    std::int64_t milliBpm {core::defaultMilliBpm};
    std::vector<PreparedBuffer> buffers;
    std::vector<PreparedClip> clips;
    std::vector<PreparedSamplerSource> samplerSources;
    std::vector<PreparedSamplerTrigger> samplerTriggers;
    PreparedPattern preparedPattern;
    PreparedArrangement arrangement;
    PreparedPianoRoll pianoRoll;
    PreparedPianoRollArrangement pianoRollArrangement;
    PreparedLiveMidiInstrument liveMidi;
    PreparedMixer mixer;
    std::vector<PreparedInstrument> instruments;
    int liveHostedIndex {-1};
};

[[nodiscard]] inline const float* snapshotChannel(const PreparedBuffer& buffer, int channel) noexcept
{
    if (channel < 0 || channel >= buffer.channelCount || buffer.frameCount <= 0)
        return nullptr;

    const auto offset = static_cast<std::size_t>(channel) * static_cast<std::size_t>(buffer.frameCount);
    if (offset >= buffer.planar.size())
        return nullptr;

    return buffer.planar.data() + offset;
}

}

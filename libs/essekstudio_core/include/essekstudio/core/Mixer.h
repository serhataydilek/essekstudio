#pragma once

#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/Pattern.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace essekstudio::core {

inline constexpr int maxMixerChannels = 64;
inline constexpr int minMixerChannelCount = 1;
inline constexpr std::int32_t minMixerMilliDb = -60000;
inline constexpr std::int32_t maxMixerMilliDb = 12000;
inline constexpr std::int32_t unityMixerMilliDb = 0;
inline constexpr int minMixerPanMilli = -1000;
inline constexpr int maxMixerPanMilli = 1000;
inline constexpr int mixerNameMaxBytes = maxPatternNameBytes;

inline constexpr int maxMixerFxSlots = 8;
inline constexpr std::size_t maxPluginStateBytes = 16u * 1024u * 1024u;
inline constexpr const char* pluginFormatVst3 = "VST3";

enum class MixerFxType
{
    UtilityGain,
    HardClip,
    ExternalPlugin
};

enum class PluginRole { AudioEffect, Instrument };

struct MixerFxPluginDescriptor
{
    PluginRole role {PluginRole::AudioEffect};
    std::string format {pluginFormatVst3};
    std::string name;
    std::string manufacturer;
    std::string uniqueId;
    std::string fileOrIdentifier;
    std::string identifierString;
    std::string version;
    std::string descriptiveName;
};

inline constexpr std::int32_t minUtilityGainMilliDb = -24000;
inline constexpr std::int32_t maxUtilityGainMilliDb = 24000;
inline constexpr std::int32_t unityUtilityGainMilliDb = 0;
inline constexpr int minHardClipThresholdMilli = 10;
inline constexpr int maxHardClipThresholdMilli = 1000;
inline constexpr int defaultHardClipThresholdMilli = 1000;

// Persistent insert FX slot. Identity is EntityId, unique among all mixer FX
// slots in the project. Vector order is processing order.
struct MixerFxSlot
{
    EntityId id;
    MixerFxType type {MixerFxType::UtilityGain};
    bool bypass {false};
    std::int32_t gainMilliDb {unityUtilityGainMilliDb};
    int thresholdMilli {defaultHardClipThresholdMilli};
    MixerFxPluginDescriptor plugin;
    std::vector<std::uint8_t> pluginState;
};

// Persistent regular mixer insert. Identity is EntityId, not name or index.
struct MixerChannel
{
    EntityId id;
    std::string name {"Insert 1"};
    std::int32_t volumeMilliDb {unityMixerMilliDb};
    int panMilli {0};
    bool mute {false};
    bool solo {false};
    std::vector<MixerFxSlot> fxSlots;
};

// Persistent Master bus. There is one Master per project. It is not a routing
// target and has no EntityId; sources route to regular inserts, inserts sum here.
struct MixerMaster
{
    std::int32_t volumeMilliDb {unityMixerMilliDb};
    bool mute {false};
    std::vector<MixerFxSlot> fxSlots;
};

struct MixerContents
{
    MixerMaster master;
    std::vector<MixerChannel> channels;
};

[[nodiscard]] bool isValidMixerMilliDb(std::int32_t milliDb) noexcept;
[[nodiscard]] bool isValidMixerPanMilli(int panMilli) noexcept;
[[nodiscard]] bool isValidMixerName(std::string_view name) noexcept;
[[nodiscard]] std::string trimMixerName(std::string name);

[[nodiscard]] bool isValidMixerFxType(MixerFxType type) noexcept;
[[nodiscard]] bool isValidUtilityGainMilliDb(std::int32_t milliDb) noexcept;
[[nodiscard]] bool isValidHardClipThresholdMilli(int thresholdMilli) noexcept;
[[nodiscard]] bool isValidMixerFxPluginDescriptor(const MixerFxPluginDescriptor& descriptor) noexcept;
[[nodiscard]] bool pluginDescriptorsMatch(const MixerFxPluginDescriptor& left,
                                          const MixerFxPluginDescriptor& right) noexcept;
[[nodiscard]] bool isValidMixerFxSlot(const MixerFxSlot& slot) noexcept;
[[nodiscard]] MixerFxSlot makeDefaultMixerFxSlot(MixerFxType type);
[[nodiscard]] MixerFxSlot makeExternalPluginFxSlot(MixerFxPluginDescriptor descriptor,
                                                   std::vector<std::uint8_t> pluginState = {});

[[nodiscard]] const char* mixerFxTypeName(MixerFxType type) noexcept;
[[nodiscard]] bool mixerFxTypeFromName(std::string_view name, MixerFxType& type) noexcept;

// 0 milli-dB is exactly 1.0f. Other values are 10^(dB/20) with dB = milliDb/1000.
// -60 dB is a finite linear gain, not -inf / hard silence.
[[nodiscard]] float mixerMilliDbToLinear(std::int32_t milliDb) noexcept;

// Utility Gain uses the same conversion with its own range (-24..+24 dB).
[[nodiscard]] float utilityGainMilliDbToLinear(std::int32_t milliDb) noexcept;

[[nodiscard]] float hardClipThreshold(int thresholdMilli) noexcept;

// Stereo balance, matching clip pan: center L=1 R=1, full left R=0, full right L=0.
// panMilli is mapped to [-1, +1]. linearGain is applied together with balance.
void mixerBalanceMultipliers(float linearGain, int panMilli, float& left, float& right) noexcept;

[[nodiscard]] MixerContents makeDefaultMixerContents();
[[nodiscard]] std::string unusedMixerInsertName(const std::vector<MixerChannel>& channels);

} // namespace essekstudio::core

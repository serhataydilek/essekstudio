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

// Persistent regular mixer insert. Identity is EntityId, not name or index.
struct MixerChannel
{
    EntityId id;
    std::string name {"Insert 1"};
    std::int32_t volumeMilliDb {unityMixerMilliDb};
    int panMilli {0};
    bool mute {false};
    bool solo {false};
};

// Persistent Master bus. There is one Master per project. It is not a routing
// target and has no EntityId; sources route to regular inserts, inserts sum here.
struct MixerMaster
{
    std::int32_t volumeMilliDb {unityMixerMilliDb};
    bool mute {false};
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

// 0 milli-dB is exactly 1.0f. Other values are 10^(dB/20) with dB = milliDb/1000.
// -60 dB is a finite linear gain, not -inf / hard silence.
[[nodiscard]] float mixerMilliDbToLinear(std::int32_t milliDb) noexcept;

// Stereo balance, matching clip pan: center L=1 R=1, full left R=0, full right L=0.
// panMilli is mapped to [-1, +1]. linearGain is applied together with balance.
void mixerBalanceMultipliers(float linearGain, int panMilli, float& left, float& right) noexcept;

[[nodiscard]] MixerContents makeDefaultMixerContents();
[[nodiscard]] std::string unusedMixerInsertName(const std::vector<MixerChannel>& channels);

} // namespace essekstudio::core

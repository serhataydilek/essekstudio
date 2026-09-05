#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>

#include <cmath>

namespace essekstudio::core {

bool isValidMixerMilliDb(std::int32_t milliDb) noexcept
{
    return milliDb >= minMixerMilliDb && milliDb <= maxMixerMilliDb;
}

bool isValidMixerPanMilli(int panMilli) noexcept
{
    return panMilli >= minMixerPanMilli && panMilli <= maxMixerPanMilli;
}

std::string trimMixerName(std::string name)
{
    return trimPatternName(std::move(name));
}

bool isValidMixerName(std::string_view name) noexcept
{
    return isValidPatternName(name);
}

bool isValidMixerFxType(MixerFxType type) noexcept
{
    return type == MixerFxType::UtilityGain
        || type == MixerFxType::HardClip
        || type == MixerFxType::ExternalPlugin;
}

bool isValidUtilityGainMilliDb(std::int32_t milliDb) noexcept
{
    return milliDb >= minUtilityGainMilliDb && milliDb <= maxUtilityGainMilliDb;
}

bool isValidHardClipThresholdMilli(int thresholdMilli) noexcept
{
    return thresholdMilli >= minHardClipThresholdMilli && thresholdMilli <= maxHardClipThresholdMilli;
}

bool isValidMixerFxPluginDescriptor(const MixerFxPluginDescriptor& descriptor) noexcept
{
    return (descriptor.role == PluginRole::AudioEffect || descriptor.role == PluginRole::Instrument)
        && descriptor.format == pluginFormatVst3
        && !descriptor.name.empty()
        && !descriptor.uniqueId.empty()
        && !descriptor.fileOrIdentifier.empty();
}

bool pluginDescriptorsMatch(const MixerFxPluginDescriptor& left, const MixerFxPluginDescriptor& right) noexcept
{
    if (left.role != right.role || left.format != right.format || left.uniqueId != right.uniqueId)
        return false;
    if (!left.identifierString.empty() && !right.identifierString.empty())
        return left.identifierString == right.identifierString;
    return left.fileOrIdentifier == right.fileOrIdentifier;
}

bool isValidMixerFxSlot(const MixerFxSlot& slot) noexcept
{
    if (slot.id.empty() || !isValidMixerFxType(slot.type))
        return false;
    if (slot.pluginState.size() > maxPluginStateBytes)
        return false;
    if (slot.type == MixerFxType::UtilityGain)
        return isValidUtilityGainMilliDb(slot.gainMilliDb);
    if (slot.type == MixerFxType::HardClip)
        return isValidHardClipThresholdMilli(slot.thresholdMilli);
    return isValidMixerFxPluginDescriptor(slot.plugin);
}

MixerFxSlot makeDefaultMixerFxSlot(MixerFxType type)
{
    MixerFxSlot slot;
    slot.id = makeEntityId();
    slot.type = type;
    slot.bypass = false;
    slot.gainMilliDb = unityUtilityGainMilliDb;
    slot.thresholdMilli = defaultHardClipThresholdMilli;
    return slot;
}

MixerFxSlot makeExternalPluginFxSlot(MixerFxPluginDescriptor descriptor, std::vector<std::uint8_t> pluginState)
{
    MixerFxSlot slot = makeDefaultMixerFxSlot(MixerFxType::ExternalPlugin);
    slot.plugin = std::move(descriptor);
    slot.pluginState = std::move(pluginState);
    return slot;
}

const char* mixerFxTypeName(MixerFxType type) noexcept
{
    switch (type)
    {
        case MixerFxType::UtilityGain:
            return "utilityGain";
        case MixerFxType::HardClip:
            return "hardClip";
        case MixerFxType::ExternalPlugin:
            return "externalPlugin";
    }
    return "";
}

bool mixerFxTypeFromName(std::string_view name, MixerFxType& type) noexcept
{
    if (name == "utilityGain")
    {
        type = MixerFxType::UtilityGain;
        return true;
    }
    if (name == "hardClip")
    {
        type = MixerFxType::HardClip;
        return true;
    }
    if (name == "externalPlugin")
    {
        type = MixerFxType::ExternalPlugin;
        return true;
    }
    return false;
}

float mixerMilliDbToLinear(std::int32_t milliDb) noexcept
{
    if (!isValidMixerMilliDb(milliDb))
        return 0.0f;
    if (milliDb == unityMixerMilliDb)
        return 1.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(milliDb) / 1000.0 / 20.0));
}

float utilityGainMilliDbToLinear(std::int32_t milliDb) noexcept
{
    if (!isValidUtilityGainMilliDb(milliDb))
        return 0.0f;
    if (milliDb == unityUtilityGainMilliDb)
        return 1.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(milliDb) / 1000.0 / 20.0));
}

float hardClipThreshold(int thresholdMilli) noexcept
{
    if (!isValidHardClipThresholdMilli(thresholdMilli))
        return 0.0f;
    return static_cast<float>(thresholdMilli) / 1000.0f;
}

void mixerBalanceMultipliers(float linearGain, int panMilli, float& left, float& right) noexcept
{
    if (!isValidMixerPanMilli(panMilli))
    {
        left = 0.0f;
        right = 0.0f;
        return;
    }

    const float pan = static_cast<float>(panMilli) / 1000.0f;
    clipBalanceMultipliers(linearGain, pan, left, right);
}

MixerContents makeDefaultMixerContents()
{
    MixerContents mixer;
    MixerChannel channel;
    channel.id = makeEntityId();
    channel.name = "Insert 1";
    mixer.channels.push_back(std::move(channel));
    return mixer;
}

std::string unusedMixerInsertName(const std::vector<MixerChannel>& channels)
{
    for (int n = 1; n < 100000; ++n)
    {
        auto name = std::string("Insert ") + std::to_string(n);
        bool used = false;
        for (const auto& channel : channels)
        {
            if (channel.name == name)
            {
                used = true;
                break;
            }
        }
        if (!used)
            return name;
    }
    return "Insert";
}

} // namespace essekstudio::core

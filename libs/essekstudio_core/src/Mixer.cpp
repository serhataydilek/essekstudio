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

float mixerMilliDbToLinear(std::int32_t milliDb) noexcept
{
    if (!isValidMixerMilliDb(milliDb))
        return 0.0f;
    if (milliDb == unityMixerMilliDb)
        return 1.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(milliDb) / 1000.0 / 20.0));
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

#include <essekstudio/engine/TestToneRenderer.h>

#include <cmath>

namespace essekstudio::engine {
namespace {

constexpr double twoPi = 6.283185307179586476925286766559;

[[nodiscard]] bool isUsablePointer(float* pointer) noexcept
{
    return pointer != nullptr;
}

} // namespace

TestToneRenderer::TestToneRenderer()
{
    updateSmootherCoefficient();
}

void TestToneRenderer::updateSmootherCoefficient() noexcept
{
    const double safeRate = currentSampleRate > 1.0 ? currentSampleRate : 44100.0;
    smootherCoefficient = static_cast<float>(1.0 - std::exp(-1.0 / (safeRate * rampSeconds)));
}

void TestToneRenderer::setSampleRate(double newSampleRate) noexcept
{
    currentSampleRate = newSampleRate > 1.0 ? newSampleRate : 44100.0;
    updateSmootherCoefficient();
}

void TestToneRenderer::setEnabled(bool shouldEnable) noexcept
{
    enabledFlag.store(shouldEnable, std::memory_order_relaxed);
}

void TestToneRenderer::reset() noexcept
{
    phase = 0.0;
    smoothedGain = 0.0f;
    blockPeak = 0.0f;
    updateSmootherCoefficient();
}

bool TestToneRenderer::enabled() const noexcept
{
    return enabledFlag.load(std::memory_order_relaxed);
}

double TestToneRenderer::sampleRate() const noexcept
{
    return currentSampleRate;
}

void TestToneRenderer::render(float* const* channels, int channelCount, int sampleCount) noexcept
{
    blockPeak = 0.0f;

    if (sampleCount <= 0)
        return;

    const double safeRate = currentSampleRate > 1.0 ? currentSampleRate : 44100.0;
    const double phaseStep = twoPi * defaultFrequencyHz / safeRate;
    const float targetGain = enabledFlag.load(std::memory_order_relaxed) ? defaultGain : 0.0f;
    float peak = 0.0f;

    for (int sample = 0; sample < sampleCount; ++sample)
    {
        smoothedGain += (targetGain - smoothedGain) * smootherCoefficient;
        if (smoothedGain < 1.0e-8f && targetGain <= 0.0f)
            smoothedGain = 0.0f;

        const float value = static_cast<float>(std::sin(phase)) * smoothedGain;
        const float absValue = value < 0.0f ? -value : value;
        if (absValue > peak)
            peak = absValue;

        if (channels != nullptr)
        {
            for (int channel = 0; channel < channelCount; ++channel)
            {
                if (isUsablePointer(channels[channel]))
                    channels[channel][sample] = value;
            }
        }

        phase += phaseStep;
        if (!std::isfinite(phase))
            phase = 0.0;
        while (phase >= twoPi)
            phase -= twoPi;
    }

    blockPeak = peak;
}

void TestToneRenderer::mix(float* const* channels, int channelCount, int sampleCount) noexcept
{
    blockPeak = 0.0f;

    if (sampleCount <= 0)
        return;

    const double safeRate = currentSampleRate > 1.0 ? currentSampleRate : 44100.0;
    const double phaseStep = twoPi * defaultFrequencyHz / safeRate;
    const float targetGain = enabledFlag.load(std::memory_order_relaxed) ? defaultGain : 0.0f;
    float peak = 0.0f;

    for (int sample = 0; sample < sampleCount; ++sample)
    {
        smoothedGain += (targetGain - smoothedGain) * smootherCoefficient;
        if (smoothedGain < 1.0e-8f && targetGain <= 0.0f)
            smoothedGain = 0.0f;

        const float value = static_cast<float>(std::sin(phase)) * smoothedGain;

        if (channels != nullptr)
        {
            for (int channel = 0; channel < channelCount; ++channel)
            {
                if (!isUsablePointer(channels[channel]))
                    continue;

                const float mixed = channels[channel][sample] + value;
                channels[channel][sample] = mixed;
                const float absValue = mixed < 0.0f ? -mixed : mixed;
                if (absValue > peak)
                    peak = absValue;
            }
        }
        else
        {
            const float absValue = value < 0.0f ? -value : value;
            if (absValue > peak)
                peak = absValue;
        }

        phase += phaseStep;
        if (!std::isfinite(phase))
            phase = 0.0;
        while (phase >= twoPi)
            phase -= twoPi;
    }

    blockPeak = peak;
}

}

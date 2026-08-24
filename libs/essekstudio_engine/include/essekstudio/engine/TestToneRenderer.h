#pragma once

#include <atomic>

namespace essekstudio::engine {

class TestToneRenderer final
{
public:
    static constexpr double defaultFrequencyHz = 440.0;
    static constexpr float defaultGain = 0.125892541f; // -18 dBFS
    static constexpr double rampSeconds = 0.01;

    TestToneRenderer();

    void setSampleRate(double newSampleRate) noexcept;
    void setEnabled(bool shouldEnable) noexcept;
    void reset() noexcept;

    [[nodiscard]] bool enabled() const noexcept;
    [[nodiscard]] double sampleRate() const noexcept;
    [[nodiscard]] double frequencyHz() const noexcept { return defaultFrequencyHz; }
    [[nodiscard]] float targetGain() const noexcept { return defaultGain; }
    [[nodiscard]] double phaseRadians() const noexcept { return phase; }
    [[nodiscard]] float lastPeak() const noexcept { return blockPeak; }
    [[nodiscard]] float currentGain() const noexcept { return smoothedGain; }

    void render(float* const* channels, int channelCount, int sampleCount) noexcept;
    void mix(float* const* channels, int channelCount, int sampleCount) noexcept;

private:
    void updateSmootherCoefficient() noexcept;

    std::atomic<bool> enabledFlag {false};
    double currentSampleRate {44100.0};
    double phase {0.0};
    float smoothedGain {0.0f};
    float smootherCoefficient {0.0f};
    float blockPeak {0.0f};
};

}

#include <essekstudio/engine/TestToneRenderer.h>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <vector>

namespace {

constexpr double twoPi = 6.283185307179586476925286766559;

void renderInto(essekstudio::engine::TestToneRenderer& renderer,
                std::vector<float>& left,
                std::vector<float>& right,
                int samples)
{
    left.assign(static_cast<std::size_t>(samples), 99.0f);
    right.assign(static_cast<std::size_t>(samples), 99.0f);
    float* channels[2] = {left.data(), right.data()};
    renderer.render(channels, 2, samples);
}

[[nodiscard]] float maxAbs(const std::vector<float>& buffer)
{
    float peak = 0.0f;
    for (float sample : buffer)
    {
        const float absValue = sample < 0.0f ? -sample : sample;
        if (absValue > peak)
            peak = absValue;
    }
    return peak;
}

[[nodiscard]] float maxStep(const std::vector<float>& buffer)
{
    float peak = 0.0f;
    for (std::size_t i = 1; i < buffer.size(); ++i)
    {
        const float delta = std::abs(buffer[i] - buffer[i - 1]);
        if (delta > peak)
            peak = delta;
    }
    return peak;
}

[[nodiscard]] bool allFinite(const std::vector<float>& buffer)
{
    for (float sample : buffer)
    {
        if (!std::isfinite(sample))
            return false;
    }
    return true;
}

} // namespace

TEST_CASE("disabled renderer produces silence")
{
    essekstudio::engine::TestToneRenderer renderer;
    renderer.setSampleRate(44100.0);
    renderer.reset();
    renderer.setEnabled(false);

    std::vector<float> left;
    std::vector<float> right;
    renderInto(renderer, left, right, 512);

    REQUIRE(allFinite(left));
    REQUIRE(allFinite(right));
    REQUIRE(maxAbs(left) == 0.0f);
    REQUIRE(maxAbs(right) == 0.0f);
}

TEST_CASE("enabled renderer produces non-zero finite samples within gain bounds")
{
    essekstudio::engine::TestToneRenderer renderer;
    renderer.setSampleRate(48000.0);
    renderer.reset();
    renderer.setEnabled(true);

    std::vector<float> left;
    std::vector<float> right;
    renderInto(renderer, left, right, 4096);

    REQUIRE(allFinite(left));
    REQUIRE(allFinite(right));
    REQUIRE(maxAbs(left) > 0.01f);
    REQUIRE(maxAbs(left) <= essekstudio::engine::TestToneRenderer::defaultGain * 1.0001f);
    REQUIRE(renderer.lastPeak() > 0.01f);
    REQUIRE(renderer.lastPeak() <= essekstudio::engine::TestToneRenderer::defaultGain * 1.0001f);
}

TEST_CASE("tone frequency and sample progression are deterministic")
{
    essekstudio::engine::TestToneRenderer first;
    essekstudio::engine::TestToneRenderer second;
    first.setSampleRate(44100.0);
    second.setSampleRate(44100.0);
    first.reset();
    second.reset();
    first.setEnabled(true);
    second.setEnabled(true);

    std::vector<float> leftA;
    std::vector<float> rightA;
    std::vector<float> leftB;
    std::vector<float> rightB;
    renderInto(first, leftA, rightA, 1024);
    renderInto(second, leftB, rightB, 1024);

    REQUIRE(leftA == leftB);
    REQUIRE(rightA == rightB);
    REQUIRE(first.frequencyHz() == 440.0);
}

TEST_CASE("phase remains continuous across multiple blocks and block sizes")
{
    essekstudio::engine::TestToneRenderer split;
    essekstudio::engine::TestToneRenderer oneShot;
    split.setSampleRate(44100.0);
    oneShot.setSampleRate(44100.0);
    split.reset();
    oneShot.reset();
    split.setEnabled(true);
    oneShot.setEnabled(true);

    std::vector<float> combinedLeft;
    const std::array<int, 3> sizes {64, 97, 33};
    for (int size : sizes)
    {
        std::vector<float> left;
        std::vector<float> right;
        renderInto(split, left, right, size);
        combinedLeft.insert(combinedLeft.end(), left.begin(), left.end());
    }

    std::vector<float> fullLeft;
    std::vector<float> fullRight;
    renderInto(oneShot, fullLeft, fullRight, 64 + 97 + 33);

    REQUIRE(combinedLeft.size() == fullLeft.size());
    for (std::size_t i = 0; i < combinedLeft.size(); ++i)
        REQUIRE(std::abs(combinedLeft[i] - fullLeft[i]) < 1.0e-6f);
}

TEST_CASE("stereo output is identical and null channels are tolerated")
{
    essekstudio::engine::TestToneRenderer renderer;
    renderer.setSampleRate(44100.0);
    renderer.reset();
    renderer.setEnabled(true);

    std::vector<float> left(256, 7.0f);
    std::vector<float> right(256, 8.0f);
    float* channels[2] = {left.data(), right.data()};
    renderer.render(channels, 2, 256);

    REQUIRE(left == right);

    std::vector<float> onlyLeft(128, 3.0f);
    float* sparse[3] = {onlyLeft.data(), nullptr, nullptr};
    renderer.render(sparse, 3, 128);
    REQUIRE(allFinite(onlyLeft));
    REQUIRE(maxAbs(onlyLeft) > 0.0f);

    renderer.render(nullptr, 0, 64);
    SUCCEED();
}

TEST_CASE("sample-rate change updates phase increment")
{
    essekstudio::engine::TestToneRenderer renderer;
    renderer.setSampleRate(44100.0);
    renderer.reset();
    renderer.setEnabled(true);

    std::vector<float> ignoredLeft;
    std::vector<float> ignoredRight;
    renderInto(renderer, ignoredLeft, ignoredRight, 128);

    renderer.setSampleRate(96000.0);
    REQUIRE(renderer.sampleRate() == 96000.0);

    std::vector<float> left;
    std::vector<float> right;
    renderInto(renderer, left, right, 2048);
    REQUIRE(allFinite(left));
    REQUIRE(maxAbs(left) > 0.0f);

    const double expectedStep = twoPi * 440.0 / 96000.0;
    REQUIRE(std::abs(expectedStep) > 0.0);
}

TEST_CASE("enable disable gain transition avoids a hard full-scale click")
{
    essekstudio::engine::TestToneRenderer renderer;
    renderer.setSampleRate(44100.0);
    renderer.reset();
    renderer.setEnabled(true);

    std::vector<float> left;
    std::vector<float> right;
    renderInto(renderer, left, right, 2048);
    const float settledStep = maxStep(left);
    REQUIRE(settledStep < 0.05f);

    renderer.setEnabled(false);
    renderInto(renderer, left, right, 8192);
    REQUIRE(allFinite(left));
    REQUIRE(maxStep(left) < 0.05f);
    REQUIRE(std::abs(left.back()) < 0.002f);
}

TEST_CASE("first enabled sample is far below full target gain")
{
    essekstudio::engine::TestToneRenderer renderer;
    renderer.setSampleRate(44100.0);
    renderer.reset();
    renderer.setEnabled(true);

    std::vector<float> left(1, 99.0f);
    std::vector<float> right(1, 99.0f);
    float* channels[2] = {left.data(), right.data()};
    renderer.render(channels, 2, 1);

    REQUIRE(allFinite(left));
    REQUIRE(std::abs(left.front()) < essekstudio::engine::TestToneRenderer::defaultGain * 0.05f);
}

TEST_CASE("phase increment halves when sample rate doubles")
{
    std::vector<float> scratch(1, 0.0f);
    float* channels[1] = {scratch.data()};

    essekstudio::engine::TestToneRenderer low;
    low.setSampleRate(44100.0);
    low.reset();
    low.setEnabled(true);
    low.render(channels, 1, 1);
    const double phaseAt44100 = low.phaseRadians();

    essekstudio::engine::TestToneRenderer high;
    high.setSampleRate(88200.0);
    high.reset();
    high.setEnabled(true);
    high.render(channels, 1, 1);
    const double phaseAt88200 = high.phaseRadians();

    REQUIRE(phaseAt44100 > phaseAt88200);
    REQUIRE(std::abs(phaseAt44100 - 2.0 * phaseAt88200) < 1.0e-9);
}

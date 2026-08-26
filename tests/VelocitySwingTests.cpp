#include "WavTestSupport.h"

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/PatternPlayback.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#include <malloc.h>
#endif

using essekstudio::core::defaultMilliBpm;
using essekstudio::core::defaultMilliPercent;
using essekstudio::core::makeEntityId;
using essekstudio::core::Pattern;
using essekstudio::core::sampleForPatternStep;
using essekstudio::core::stepVelocityToGain;
using essekstudio::core::Swing;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::preparedPatternEventSample;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerEngine;

namespace {

struct PreparedFixture
{
    juce::File file;
    essekstudio::core::ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
};

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem, double sampleRate = 48000.0)
{
    PreparedFixture fixture;
    fixture.file = essekstudio::tests::writeTempWav(stem, sampleRate, 1, frames,
        [level](int, int) { return level; });
    auto decoded = decodeWavFile(fixture.file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = sampleRate;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

EngineSnapshot compilePattern(PreparedFixture& fixture,
                              const Pattern& pattern,
                              std::int64_t milliBpm = defaultMilliBpm,
                              std::int64_t milliPercent = defaultMilliPercent,
                              double sampleRate = 48000.0,
                              std::uint64_t generation = 1)
{
    PatternCompileInput input;
    input.pattern = &pattern;
    input.milliBpm = milliBpm;
    input.milliPercent = milliPercent;
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, sampleRate, generation, {}, input);
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

void mixGraph(const EngineSnapshot& snapshot,
              SamplerEngine& sampler,
              std::int64_t blockStart,
              int sampleCount,
              float* left,
              float* right)
{
    float* channels[2] = { left, right };
    std::fill(left, left + sampleCount, 0.0f);
    std::fill(right, right + sampleCount, 0.0f);
    mixPreparedClips(snapshot, blockStart, sampleCount, channels, 2);
    sampler.mix(snapshot, blockStart, sampleCount, channels, 2);
}

OfflineRenderBuffers renderRealtime(const EngineSnapshot& snapshot,
                                    std::int64_t startSample,
                                    std::int64_t frameCount,
                                    int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frameCount), 0.0f);
    out.right.assign(static_cast<std::size_t>(frameCount), 0.0f);
    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    SamplerEngine sampler;
    std::int64_t done = 0;
    while (done < frameCount)
    {
        const auto remaining = frameCount - done;
        const auto count = remaining < static_cast<std::int64_t>(blockSize)
                               ? static_cast<int>(remaining)
                               : blockSize;
        mixGraph(snapshot, sampler, startSample + done, count, left.data(), right.data());
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        std::copy(right.begin(), right.begin() + count, out.right.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    return out;
}

void requireEqual(const std::vector<float>& left, const std::vector<float>& right, float margin = 1.0e-6f)
{
    REQUIRE(left.size() == right.size());
    for (std::size_t i = 0; i < left.size(); ++i)
        REQUIRE(left[i] == Catch::Approx(right[i]).margin(margin));
}

// Independent musical-position reference: llround of 2k + 2S sixteenths, not the engine helper.
std::int64_t independentSwungSample(std::int64_t n,
                                    std::int64_t rate,
                                    std::int64_t milliBpm,
                                    std::int64_t milliPercent)
{
    const double bpm = static_cast<double>(milliBpm) / 1000.0;
    double sixteenths = static_cast<double>(n);
    if ((n % 2) != 0)
        sixteenths = static_cast<double>(n - 1)
                     + 2.0 * static_cast<double>(milliPercent) / 100000.0;
    return std::llround(sixteenths * static_cast<double>(rate) * 15.0 / bpm);
}

#ifdef _MSC_VER
std::size_t crtHeapUsedBytes()
{
    _HEAPINFO info {};
    info._pentry = nullptr;
    std::size_t used = 0;
    int status = _HEAPOK;
    while ((status = _heapwalk(&info)) == _HEAPOK)
    {
        if (info._useflag == _USEDENTRY)
            used += info._size;
    }
    return status == _HEAPEND ? used : static_cast<std::size_t>(-1);
}
#endif

} // namespace

TEST_CASE("swing milli-percent rejects invalid values without changing state")
{
    Swing swing;
    REQUIRE(swing.milliPercent() == defaultMilliPercent);
    REQUIRE(swing.percent() == Catch::Approx(50.0));
    REQUIRE_FALSE(swing.setPercent(49.0));
    REQUIRE_FALSE(swing.setPercent(76.0));
    REQUIRE_FALSE(swing.setMilliPercent(49999));
    REQUIRE_FALSE(swing.setMilliPercent(75001));
    REQUIRE(swing.milliPercent() == defaultMilliPercent);
    REQUIRE(swing.setPercent(60.0));
    REQUIRE(swing.milliPercent() == 60000);
    REQUIRE(swing.setPercent(75.0));
    REQUIRE(swing.milliPercent() == 75000);
}

TEST_CASE("velocity 127 is unity gain and other velocities scale linearly")
{
    REQUIRE(stepVelocityToGain(127) == 1.0f);
    REQUIRE(stepVelocityToGain(64) == Catch::Approx(64.0f / 127.0f));
    REQUIRE(stepVelocityToGain(1) == Catch::Approx(1.0f / 127.0f));

    auto fixture = makeLevelAsset(4, 0.1f, "essek-vel-unity");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    REQUIRE(pattern.stepVelocity(channel, 0) == 127);
    const auto unity = compilePattern(fixture, pattern);
    REQUIRE(unity.preparedPattern.events.front().gain == 1.0f);

    SamplerEngine sampler;
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixGraph(unity, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));

    REQUIRE(pattern.setStepVelocity(channel, 0, 64));
    const auto half = compilePattern(fixture, pattern);
    SamplerEngine scaled;
    mixGraph(half, scaled, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f * 64.0f / 127.0f).margin(0.002f));

    REQUIRE(pattern.setStepVelocity(channel, 0, 1));
    const auto quiet = compilePattern(fixture, pattern);
    SamplerEngine low;
    mixGraph(quiet, low, 0, 4, left.data(), right.data());
    REQUIRE(left[0] > 0.0f);
    REQUIRE(left[0] == Catch::Approx(0.1f / 127.0f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("overlapping voices keep independent velocity gains")
{
    auto a = makeLevelAsset(8, 0.1f, "essek-vel-a");
    auto b = makeLevelAsset(8, 0.1f, "essek-vel-b");
    a.document.addAsset(*b.document.findAsset(b.assetId));
    a.prepared.emplace(b.assetId.value, b.prepared.begin()->second);

    Pattern pattern;
    const auto first = pattern.addChannel(a.assetId);
    const auto second = pattern.addChannel(b.assetId);
    REQUIRE(pattern.setStep(first, 0, true));
    REQUIRE(pattern.setStep(second, 0, true));
    REQUIRE(pattern.setStepVelocity(first, 0, 127));
    REQUIRE(pattern.setStepVelocity(second, 0, 64));
    const auto snapshot = compilePattern(a, pattern);

    SamplerEngine sampler;
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixGraph(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f + 0.1f * 64.0f / 127.0f).margin(0.003f));
    a.file.deleteFile();
    b.file.deleteFile();
}

TEST_CASE("already-started voice keeps captured velocity after a snapshot edit")
{
    auto fixture = makeLevelAsset(20000, 0.1f, "essek-vel-tail");
    Pattern first;
    const auto channel = first.addChannel(fixture.assetId);
    REQUIRE(first.setStep(channel, 0, true));
    REQUIRE(first.setStepVelocity(channel, 0, 32));
    auto snapshotA = compilePattern(fixture, first, defaultMilliBpm, defaultMilliPercent, 48000.0, 1);

    Pattern second = first;
    REQUIRE(second.setStepVelocity(channel, 0, 127));
    REQUIRE(second.setStep(channel, 2, true));
    REQUIRE(second.setStepVelocity(channel, 2, 127));
    auto snapshotB = compilePattern(fixture, second, defaultMilliBpm, defaultMilliPercent, 48000.0, 2);

    SamplerEngine sampler;
    std::vector<float> left(8000, 0.0f);
    std::vector<float> right(8000, 0.0f);
    mixGraph(snapshotA, sampler, 0, 8000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f * 32.0f / 127.0f).margin(0.002f));

    std::vector<float> next(8000, 0.0f);
    std::vector<float> nextRight(8000, 0.0f);
    mixGraph(snapshotB, sampler, 8000, 8000, next.data(), nextRight.data());
    REQUIRE(next[0] == Catch::Approx(0.1f * 32.0f / 127.0f).margin(0.002f));
    REQUIRE(next[3999] == Catch::Approx(0.1f * 32.0f / 127.0f).margin(0.002f));
    REQUIRE(next[4000] == Catch::Approx(0.1f * 32.0f / 127.0f + 0.1f).margin(0.003f));
    fixture.file.deleteFile();
}

TEST_CASE("50 percent swing matches Phase 3C straight sample positions exactly")
{
    const std::int64_t rates[] = {48000, 44100};
    const std::int64_t tempos[] = {defaultMilliBpm, 123456};
    for (auto rate : rates)
    {
        for (auto tempo : tempos)
        {
            for (std::int64_t n = 0; n < 64; ++n)
            {
                REQUIRE(sampleForPatternStep(n, rate, tempo, defaultMilliPercent)
                        == sampleForPatternStep(n, rate, tempo));
            }
        }
    }
}

TEST_CASE("even swung steps stay on the straight grid for several swing values")
{
    const std::int64_t swings[] = {50000, 60000, 66667, 75000};
    for (auto swing : swings)
    {
        for (std::int64_t k = 0; k < 40; ++k)
        {
            const auto even = k * 2;
            REQUIRE(sampleForPatternStep(even, 48000, defaultMilliBpm, swing)
                    == sampleForPatternStep(even, 48000, defaultMilliBpm));
            REQUIRE(sampleForPatternStep(even, 44100, 123456, swing)
                    == sampleForPatternStep(even, 44100, 123456));
        }
    }
}

TEST_CASE("known 48 kHz 120 BPM swing positions are exact")
{
    REQUIRE(sampleForPatternStep(0, 48000, defaultMilliBpm, 50000) == 0);
    REQUIRE(sampleForPatternStep(1, 48000, defaultMilliBpm, 50000) == 6000);
    REQUIRE(sampleForPatternStep(2, 48000, defaultMilliBpm, 50000) == 12000);
    REQUIRE(sampleForPatternStep(1, 48000, defaultMilliBpm, 60000) == 7200);
    REQUIRE(sampleForPatternStep(1, 48000, defaultMilliBpm, 75000) == 9000);
    REQUIRE(sampleForPatternStep(2, 48000, defaultMilliBpm, 75000) == 12000);

    auto fixture = makeLevelAsset(2, 0.1f, "essek-swing-known");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 1, true));
    const auto snapshot = compilePattern(fixture, pattern, defaultMilliBpm, 75000);
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 0, 1) == 9000);
    fixture.file.deleteFile();
}

TEST_CASE("fractional swing boundaries match an independent absolute calculation")
{
    const std::int64_t swings[] = {50000, 60000, 66667, 75000};
    const std::int64_t tempos[] = {defaultMilliBpm, 123456};
    const std::int64_t rates[] = {44100, 48000};
    for (auto rate : rates)
    {
        for (auto tempo : tempos)
        {
            for (auto swing : swings)
            {
                for (std::int64_t n : {0, 1, 2, 3, 7, 15, 16, 31})
                {
                    const auto got = sampleForPatternStep(n, rate, tempo, swing);
                    const auto ref = independentSwungSample(n, rate, tempo, swing);
                    REQUIRE(std::llabs(got - ref) <= 1);
                    if ((n % 2) == 0 || swing == defaultMilliPercent)
                        REQUIRE(got == sampleForPatternStep(n, rate, tempo));
                }
            }
        }
    }
}

TEST_CASE("long-run swing does not drift from the absolute formula")
{
    const std::int64_t ordinals[] = {1, 101, 1001, 10001, 100001};
    constexpr std::int64_t swing = 66667;
    for (auto n : ordinals)
    {
        const auto swung = sampleForPatternStep(n, 44100, 123456, swing);
        const auto ref = independentSwungSample(n, 44100, 123456, swing);
        REQUIRE(std::llabs(swung - ref) <= 1);
        if ((n % 2) == 0)
            REQUIRE(swung == sampleForPatternStep(n, 44100, 123456));
    }

    auto fixture = makeLevelAsset(2, 0.1f, "essek-swing-long", 44100.0);
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    const auto snapshot = compilePattern(fixture, pattern, defaultMilliBpm, 75000, 44100.0);
    const auto distantEven = preparedPatternEventSample(snapshot.preparedPattern, 500, 0);
    REQUIRE(distantEven == sampleForPatternStep(500 * 16, 44100, defaultMilliBpm));
    fixture.file.deleteFile();
}

TEST_CASE("odd-length patterns follow absolute swing parity across cycles")
{
    auto fixture = makeLevelAsset(2, 0.1f, "essek-swing-odd");
    Pattern pattern;
    REQUIRE(pattern.setStepCount(15));
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    const auto snapshot = compilePattern(fixture, pattern, defaultMilliBpm, 75000);
    REQUIRE(snapshot.preparedPattern.stepCount == 15);

    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 0, 0)
            == sampleForPatternStep(0, 48000, defaultMilliBpm));
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 1, 0)
            == sampleForPatternStep(15, 48000, defaultMilliBpm, 75000));
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 2, 0)
            == sampleForPatternStep(30, 48000, defaultMilliBpm));
    REQUIRE(sampleForPatternStep(15, 48000, defaultMilliBpm, 75000)
            != sampleForPatternStep(15, 48000, defaultMilliBpm));
    REQUIRE(sampleForPatternStep(30, 48000, defaultMilliBpm, 75000)
            == sampleForPatternStep(30, 48000, defaultMilliBpm));
    REQUIRE(sampleForPatternStep(15, 48000, defaultMilliBpm) == 90000);
    fixture.file.deleteFile();
}

TEST_CASE("swung velocity patterns are invariant across callback block sizes")
{
    auto kick = makeLevelAsset(12, 0.1f, "essek-sw-blk-a", 44100.0);
    auto snare = makeLevelAsset(8, 0.1f, "essek-sw-blk-b", 44100.0);
    kick.document.addAsset(*snare.document.findAsset(snare.assetId));
    kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);

    Pattern pattern;
    const auto ch0 = pattern.addChannel(kick.assetId);
    const auto ch1 = pattern.addChannel(snare.assetId);
    REQUIRE(pattern.setStep(ch0, 0, true));
    REQUIRE(pattern.setStep(ch0, 1, true));
    REQUIRE(pattern.setStep(ch1, 0, true));
    REQUIRE(pattern.setStep(ch1, 3, true));
    REQUIRE(pattern.setStepVelocity(ch0, 1, 64));
    REQUIRE(pattern.setStepVelocity(ch1, 3, 90));
    const auto snapshot = compilePattern(kick, pattern, defaultMilliBpm, 60000, 44100.0);

    const auto frames = sampleForPatternStep(32, 44100, defaultMilliBpm) + 16;
    const int blocks[] = {1, 17, 33, 64, 128, 256, 512};
    OfflineRenderBuffers first;
    bool haveFirst = false;
    for (int block : blocks)
    {
        const auto realtime = renderRealtime(snapshot, 0, frames, block);
        OfflineRenderBuffers offline;
        REQUIRE(renderOfflineToBuffers(snapshot, 0, frames, block, offline).ok);
        requireEqual(realtime.left, offline.left);
        if (!haveFirst)
        {
            first = realtime;
            haveFirst = true;
        }
        else
        {
            requireEqual(first.left, realtime.left);
        }
    }
    kick.file.deleteFile();
    snare.file.deleteFile();
}

TEST_CASE("cycle wrap keeps original velocity and overlaps the next swung cycle")
{
    auto fixture = makeLevelAsset(20000, 0.1f, "essek-sw-wrap");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 15, true));
    REQUIRE(pattern.setStep(channel, 0, true));
    REQUIRE(pattern.setStepVelocity(channel, 15, 64));
    const auto snapshot = compilePattern(fixture, pattern, defaultMilliBpm, 75000);
    const auto rendered = renderRealtime(snapshot, 0, 110000, 256);
    const std::int64_t step15 = sampleForPatternStep(15, 48000, defaultMilliBpm, 75000);
    const std::int64_t cycle1 = sampleForPatternStep(16, 48000, defaultMilliBpm, 75000);
    REQUIRE(step15 == 93000);
    REQUIRE(cycle1 == 96000);
    REQUIRE(rendered.left[static_cast<std::size_t>(step15)]
            == Catch::Approx(0.1f * 64.0f / 127.0f).margin(0.003f));
    REQUIRE(rendered.left[static_cast<std::size_t>(cycle1)]
            == Catch::Approx(0.1f * 64.0f / 127.0f + 0.1f).margin(0.003f));
    fixture.file.deleteFile();
}

TEST_CASE("realtime-style and offline swung velocity rendering match at 48 kHz and 44.1 kHz")
{
    const double rates[] = {48000.0, 44100.0};
    for (double rate : rates)
    {
        auto kick = makeLevelAsset(12, 0.1f, "essek-sw-eq-a", rate);
        auto snare = makeLevelAsset(8, 0.1f, "essek-sw-eq-b", rate);
        kick.document.addAsset(*snare.document.findAsset(snare.assetId));
        kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);

        Pattern pattern;
        const auto ch0 = pattern.addChannel(kick.assetId);
        const auto ch1 = pattern.addChannel(snare.assetId);
        REQUIRE(pattern.setStep(ch0, 0, true));
        REQUIRE(pattern.setStep(ch0, 1, true));
        REQUIRE(pattern.setStep(ch1, 0, true));
        REQUIRE(pattern.setStep(ch1, 2, true));
        REQUIRE(pattern.setStepVelocity(ch1, 0, 80));
        const auto snapshot = compilePattern(kick, pattern, defaultMilliBpm, 66667, rate);
        const auto frames = sampleForPatternStep(32, static_cast<std::int64_t>(rate), defaultMilliBpm) + 16;
        const auto realtime = renderRealtime(snapshot, 0, frames, 17);
        OfflineRenderBuffers offline;
        REQUIRE(renderOfflineToBuffers(snapshot, 0, frames, 64, offline).ok);
        requireEqual(realtime.left, offline.left);
        requireEqual(realtime.right, offline.right);
        kick.file.deleteFile();
        snare.file.deleteFile();
    }
}

TEST_CASE("swing snapshot edits move future events without duplicating or using the live queue")
{
    auto fixture = makeLevelAsset(20000, 0.1f, "essek-sw-live");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    REQUIRE(pattern.setStep(channel, 1, true));
    auto straight = compilePattern(fixture, pattern, defaultMilliBpm, 50000, 48000.0, 1);
    auto swung = compilePattern(fixture, pattern, defaultMilliBpm, 75000, 48000.0, 2);

    SamplerEngine sampler;
    std::vector<float> left(4000, 0.0f);
    std::vector<float> right(4000, 0.0f);
    mixGraph(straight, sampler, 0, 4000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);

    std::vector<float> next(8000, 0.0f);
    std::vector<float> nextRight(8000, 0.0f);
    mixGraph(swung, sampler, 4000, 8000, next.data(), nextRight.data());
    REQUIRE(next[1999] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(next[2000] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(next[4999] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(next[5000] == Catch::Approx(0.2f).margin(0.003f));
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("swung velocity mix path does not grow the CRT heap")
{
    auto fixture = makeLevelAsset(8, 0.1f, "essek-sw-heap");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    REQUIRE(pattern.setStep(channel, 1, true));
    REQUIRE(pattern.setStepVelocity(channel, 1, 64));
    const auto snapshot = compilePattern(fixture, pattern, defaultMilliBpm, 60000);

    SamplerEngine sampler;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(snapshot, sampler, 0, 64, left.data(), right.data());
#ifdef _MSC_VER
    const auto before = crtHeapUsedBytes();
#endif
    std::int64_t position = 64;
    for (int i = 0; i < 2000; ++i)
    {
        mixGraph(snapshot, sampler, position, 64, left.data(), right.data());
        position += 64;
    }
#ifdef _MSC_VER
    const auto after = crtHeapUsedBytes();
    REQUIRE(before != static_cast<std::size_t>(-1));
    REQUIRE(after != static_cast<std::size_t>(-1));
    REQUIRE(after <= before);
#endif
    REQUIRE(snapshot.samplerTriggers.empty());
    fixture.file.deleteFile();
}

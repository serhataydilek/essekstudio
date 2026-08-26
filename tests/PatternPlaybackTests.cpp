#include "WavTestSupport.h"

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/PatternPlayback.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/TransportClock.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#include <malloc.h>
#endif

using essekstudio::core::defaultMilliBpm;
using essekstudio::core::enumerateActiveSteps;
using essekstudio::core::makeEntityId;
using essekstudio::core::Pattern;
using essekstudio::core::sampleForPatternStep;
using essekstudio::core::Tempo;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::preparedPatternEventSample;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerEngine;
using essekstudio::engine::TransportClock;

namespace {

struct PreparedFixture
{
    juce::File file;
    essekstudio::core::ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
    int frames {0};
    double sampleRate {48000.0};
};

PreparedFixture makeLevelAsset(int frames,
                               float level,
                               const std::string& stem,
                               double sampleRate = 48000.0)
{
    PreparedFixture fixture;
    fixture.frames = frames;
    fixture.sampleRate = sampleRate;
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

PreparedFixture makeRampAsset(int frames,
                              const std::string& stem = "essek-pat-ramp",
                              double sampleRate = 48000.0)
{
    PreparedFixture fixture;
    fixture.frames = frames;
    fixture.sampleRate = sampleRate;
    fixture.file = essekstudio::tests::writeTempWav(stem, sampleRate, 1, frames,
        [](int, int frame) { return static_cast<float>(frame + 1) / 100.0f; });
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
                              double sampleRate = 48000.0,
                              std::uint64_t generation = 1)
{
    PatternCompileInput input;
    input.pattern = &pattern;
    input.milliBpm = milliBpm;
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

TEST_CASE("tempo milli-BPM rejects invalid values without changing state")
{
    Tempo tempo;
    REQUIRE(tempo.milliBpm() == defaultMilliBpm);
    REQUIRE(tempo.bpm() == Catch::Approx(120.0));
    REQUIRE_FALSE(tempo.setBpm(19.0));
    REQUIRE_FALSE(tempo.setBpm(301.0));
    REQUIRE_FALSE(tempo.setMilliBpm(19999));
    REQUIRE_FALSE(tempo.setMilliBpm(300001));
    REQUIRE_FALSE(tempo.setBpm(std::nan("1")));
    REQUIRE(tempo.milliBpm() == defaultMilliBpm);
    REQUIRE(tempo.setBpm(123.456));
    REQUIRE(tempo.milliBpm() == 123456);
    REQUIRE(tempo.setBpm(20.0));
    REQUIRE(tempo.milliBpm() == 20000);
    REQUIRE(tempo.setBpm(300.0));
    REQUIRE(tempo.milliBpm() == 300000);
}

TEST_CASE("empty pattern compiles no playback events and leaves clip audio unchanged")
{
    auto fixture = makeRampAsset(8, "essek-pat-empty");
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = essekstudio::core::samplesToTicks(8, 48000LL);
    fixture.document.addClip(clip);

    Pattern pattern;
    const auto withoutPattern = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1);
    const auto withEmpty = compilePattern(fixture, pattern);
    REQUIRE(withoutPattern.ok);
    REQUIRE(withEmpty.preparedPattern.events.empty());
    REQUIRE(withEmpty.samplerTriggers.empty());

    SamplerEngine a;
    SamplerEngine b;
    std::vector<float> leftA(8, 0.0f);
    std::vector<float> rightA(8, 0.0f);
    std::vector<float> leftB(8, 0.0f);
    std::vector<float> rightB(8, 0.0f);
    mixGraph(withoutPattern.snapshot, a, 0, 8, leftA.data(), rightA.data());
    mixGraph(withEmpty, b, 0, 8, leftB.data(), rightB.data());
    requireEqual(leftA, leftB);
    fixture.file.deleteFile();
}

TEST_CASE("single active step 0 triggers at transport sample 0 at 120 BPM 48 kHz")
{
    auto fixture = makeRampAsset(4, "essek-pat-step0");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));

    const auto snapshot = compilePattern(fixture, pattern);
    REQUIRE(snapshot.samplerTriggers.empty());
    REQUIRE(snapshot.preparedPattern.events.size() == 1);
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 0, 0) == 0);

    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(snapshot, sampler, 0, 8, left.data(), right.data());
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(left[3] == Catch::Approx(0.04f).margin(0.0005f));
    REQUIRE(left[4] == Catch::Approx(0.0f));
    fixture.file.deleteFile();
}

TEST_CASE("120 BPM 48 kHz maps sixteenths onto a 6000-sample grid")
{
    auto fixture = makeRampAsset(2, "essek-pat-grid");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    REQUIRE(pattern.setStep(channel, 1, true));
    REQUIRE(pattern.setStep(channel, 2, true));
    REQUIRE(pattern.setStep(channel, 3, true));

    const auto snapshot = compilePattern(fixture, pattern);
    for (int step = 0; step < 4; ++step)
        REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 0, step) == static_cast<std::int64_t>(step) * 6000);
    REQUIRE(sampleForPatternStep(0, 48000, defaultMilliBpm) == 0);
    REQUIRE(sampleForPatternStep(1, 48000, defaultMilliBpm) == 6000);
    REQUIRE(sampleForPatternStep(4, 48000, defaultMilliBpm) == 24000);
    fixture.file.deleteFile();
}

TEST_CASE("44100 Hz 120 BPM uses absolute rounding instead of accumulated 5513-sample steps")
{
    REQUIRE(sampleForPatternStep(0, 44100, defaultMilliBpm) == 0);
    REQUIRE(sampleForPatternStep(1, 44100, defaultMilliBpm) == 5513);
    REQUIRE(sampleForPatternStep(2, 44100, defaultMilliBpm) == 11025);
    REQUIRE(sampleForPatternStep(3, 44100, defaultMilliBpm) == 16538);
    REQUIRE(sampleForPatternStep(4, 44100, defaultMilliBpm) == 22050);

    std::int64_t naive = 0;
    const std::int64_t roundedStep = 5513;
    naive += roundedStep;
    REQUIRE(naive == 5513);
    naive += roundedStep;
    REQUIRE(naive == 11026);
    REQUIRE(sampleForPatternStep(2, 44100, defaultMilliBpm) != naive);

    auto fixture = makeRampAsset(2, "essek-pat-44100", 44100.0);
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 2, true));
    const auto snapshot = compilePattern(fixture, pattern, defaultMilliBpm, 44100.0);
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 0, 2) == 11025);

    const auto rendered = renderRealtime(snapshot, 11020, 10, 3);
    REQUIRE(rendered.left[5] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(rendered.left[4] == Catch::Approx(0.0f));
    fixture.file.deleteFile();
}

TEST_CASE("non-round 123.456 BPM step boundaries match the absolute formula")
{
    constexpr std::int64_t milliBpm = 123456;
    constexpr std::int64_t rate = 48000;
    for (std::int64_t n = 0; n < 64; ++n)
        REQUIRE(sampleForPatternStep(n, rate, milliBpm)
                == (n * rate * 15000 + milliBpm / 2) / milliBpm);

    auto fixture = makeRampAsset(2, "essek-pat-fracbpm");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 7, true));
    const auto snapshot = compilePattern(fixture, pattern, milliBpm);
    const auto expected = sampleForPatternStep(7, rate, milliBpm);
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 0, 7) == expected);

    SamplerEngine sampler;
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixGraph(snapshot, sampler, expected, 2, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("simultaneous channel events share a sample and keep channel order")
{
    auto kick = makeRampAsset(4, "essek-pat-k");
    auto snare = makeRampAsset(4, "essek-pat-s");
    kick.document.addAsset(*snare.document.findAsset(snare.assetId));
    kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);

    Pattern pattern;
    const auto first = pattern.addChannel(kick.assetId);
    const auto second = pattern.addChannel(snare.assetId);
    REQUIRE(pattern.setStep(first, 0, true));
    REQUIRE(pattern.setStep(second, 0, true));

    PatternCompileInput input;
    input.pattern = &pattern;
    auto compiled = compileSnapshot(kick.document, kick.prepared, 48000.0, 1, {}, input);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.preparedPattern.events.size() == 2);
    REQUIRE(compiled.snapshot.preparedPattern.events[0].channelOrder == 0);
    REQUIRE(compiled.snapshot.preparedPattern.events[1].channelOrder == 1);
    REQUIRE(compiled.snapshot.preparedPattern.events[0].stepIndex == 0);
    REQUIRE(compiled.snapshot.preparedPattern.events[1].stepIndex == 0);
    kick.file.deleteFile();
    snare.file.deleteFile();
}

TEST_CASE("missing pattern asset is omitted without mutating or rebinding the Pattern")
{
    auto fixture = makeRampAsset(4, "essek-pat-miss");
    const auto missingId = makeEntityId();
    Pattern pattern;
    const auto valid = pattern.addChannel(fixture.assetId);
    const auto missing = pattern.addChannel(missingId);
    REQUIRE(pattern.setStep(valid, 0, true));
    REQUIRE(pattern.setStep(missing, 0, true));
    REQUIRE(pattern.channels().size() == 2);
    REQUIRE(pattern.channels()[1].assetId == missingId);

    PatternCompileInput input;
    input.pattern = &pattern;
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1, {}, input);
    REQUIRE(compiled.ok);
    REQUIRE_FALSE(compiled.warning.empty());
    REQUIRE(compiled.snapshot.preparedPattern.events.size() == 1);
    REQUIRE(compiled.snapshot.preparedPattern.events[0].sourceIndex == 0);
    REQUIRE(pattern.channels().size() == 2);
    REQUIRE(pattern.channels()[1].assetId == missingId);
    REQUIRE(pattern.channels()[0].assetId == fixture.assetId);
    fixture.file.deleteFile();
}

TEST_CASE("16-step pattern repeats from absolute cycle ordinals")
{
    auto fixture = makeRampAsset(2, "essek-pat-16");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    const auto snapshot = compilePattern(fixture, pattern);

    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 0, 0) == 0);
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 1, 0) == 96000);
    REQUIRE(preparedPatternEventSample(snapshot.preparedPattern, 2, 0) == 192000);
    REQUIRE(sampleForPatternStep(16, 48000, defaultMilliBpm) == 96000);
    REQUIRE(sampleForPatternStep(32, 48000, defaultMilliBpm) == 192000);

    const auto rendered = renderRealtime(snapshot, 0, 192002, 512);
    REQUIRE(rendered.left[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(rendered.left[96000] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(rendered.left[192000] == Catch::Approx(0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("32-step and 64-step patterns lengthen instead of squeezing into one bar")
{
    auto fixture = makeRampAsset(2, "essek-pat-len");
    Pattern thirtyTwo;
    REQUIRE(thirtyTwo.setStepCount(32));
    const auto ch32 = thirtyTwo.addChannel(fixture.assetId);
    REQUIRE(thirtyTwo.setStep(ch32, 16, true));
    const auto snap32 = compilePattern(fixture, thirtyTwo);
    REQUIRE(preparedPatternEventSample(snap32.preparedPattern, 0, 16) == 96000);
    REQUIRE(preparedPatternEventSample(snap32.preparedPattern, 1, 0) == 192000);

    Pattern sixtyFour;
    REQUIRE(sixtyFour.setStepCount(64));
    const auto ch64 = sixtyFour.addChannel(fixture.assetId);
    REQUIRE(sixtyFour.setStep(ch64, 32, true));
    const auto snap64 = compilePattern(fixture, sixtyFour);
    REQUIRE(preparedPatternEventSample(snap64.preparedPattern, 0, 32) == 192000);
    REQUIRE(preparedPatternEventSample(snap64.preparedPattern, 1, 0) == 384000);
    fixture.file.deleteFile();
}

TEST_CASE("long-run pattern timing matches the absolute formula rather than incremental rounding")
{
    constexpr std::int64_t rate = 44100;
    constexpr std::int64_t distant = 16 * 1000;
    const auto expected = sampleForPatternStep(distant, rate, defaultMilliBpm);
    REQUIRE(expected == preparedPatternEventSample(
        essekstudio::engine::PreparedPattern {16, defaultMilliBpm, essekstudio::core::defaultMilliPercent, rate, {}}, 1000, 0));

    std::int64_t naive = 0;
    for (std::int64_t i = 0; i < distant; ++i)
        naive += 5513;
    REQUIRE(naive != expected);

    auto fixture = makeRampAsset(2, "essek-pat-long", 44100.0);
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    const auto snapshot = compilePattern(fixture, pattern, defaultMilliBpm, 44100.0);

    SamplerEngine sampler;
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixGraph(snapshot, sampler, expected, 2, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("pattern playback is invariant across callback block sizes including boundary hits")
{
    auto fixture = makeRampAsset(4, "essek-pat-blocks");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    REQUIRE(pattern.setStep(channel, 1, true));
    const auto snapshot = compilePattern(fixture, pattern);
    const int blocks[] = {1, 17, 33, 64, 128, 256, 512};
    OfflineRenderBuffers first;
    bool haveFirst = false;
    constexpr std::int64_t frames = 12010;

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

    REQUIRE(first.left[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(first.left[5999] == Catch::Approx(0.0f));
    REQUIRE(first.left[6000] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(first.left[6001] == Catch::Approx(0.02f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("pattern cycle wrap does not cut a long one-shot tail")
{
    auto fixture = makeLevelAsset(20000, 0.1f, "essek-pat-tail");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 15, true));
    REQUIRE(pattern.setStep(channel, 0, true));
    const auto snapshot = compilePattern(fixture, pattern);

    const auto rendered = renderRealtime(snapshot, 0, 110000, 256);
    const std::int64_t step15 = 90000;
    const std::int64_t cycle1 = 96000;
    REQUIRE(rendered.left[static_cast<std::size_t>(step15)] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(rendered.left[static_cast<std::size_t>(cycle1 - 1)] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(rendered.left[static_cast<std::size_t>(cycle1)] == Catch::Approx(0.2f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("stopped transport does not start pattern events and restart from zero is deterministic")
{
    auto fixture = makeRampAsset(4, "essek-pat-transport");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    const auto snapshot = compilePattern(fixture, pattern);

    TransportClock transport;
    transport.setSampleRate(48000.0);
    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);

    transport.processBlock(8);
    REQUIRE_FALSE(transport.isPlaying());
    REQUIRE(transport.samplePosition() == 0);
    REQUIRE(left[0] == Catch::Approx(0.0f));

    transport.requestPlay();
    transport.applyPendingCommands();
    REQUIRE(transport.isPlaying());
    mixGraph(snapshot, sampler, transport.samplePosition(), 8, left.data(), right.data());
    transport.advance(8);
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(0.0005f));

    transport.requestReturnToStart();
    transport.requestPlay();
    transport.applyPendingCommands();
    REQUIRE(transport.samplePosition() == 0);
    SamplerEngine restarted;
    std::vector<float> again(8, 0.0f);
    std::vector<float> againRight(8, 0.0f);
    mixGraph(snapshot, restarted, 0, 8, again.data(), againRight.data());
    REQUIRE(again[0] == Catch::Approx(0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("realtime-style and offline pattern rendering match at 48 kHz and 44.1 kHz")
{
    const double rates[] = {48000.0, 44100.0};
    for (double rate : rates)
    {
        auto kick = makeRampAsset(12, "essek-pat-eq-a", rate);
        auto snare = makeRampAsset(8, "essek-pat-eq-b", rate);
        kick.document.addAsset(*snare.document.findAsset(snare.assetId));
        kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);

        Pattern pattern;
        const auto ch0 = pattern.addChannel(kick.assetId);
        const auto ch1 = pattern.addChannel(snare.assetId);
        REQUIRE(pattern.setStep(ch0, 0, true));
        REQUIRE(pattern.setStep(ch0, 4, true));
        REQUIRE(pattern.setStep(ch1, 0, true));
        REQUIRE(pattern.setStep(ch1, 2, true));

        const auto snapshot = compilePattern(kick, pattern, defaultMilliBpm, rate);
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

TEST_CASE("published pattern snapshot updates future events without cutting an active voice")
{
    auto fixture = makeLevelAsset(20000, 0.1f, "essek-pat-liveedit");
    Pattern first;
    const auto channel = first.addChannel(fixture.assetId);
    REQUIRE(first.setStep(channel, 0, true));
    auto snapshotA = compilePattern(fixture, first, defaultMilliBpm, 48000.0, 1);

    Pattern second;
    const auto channelB = second.addChannel(fixture.assetId);
    REQUIRE(second.setStep(channelB, 2, true));
    auto snapshotB = compilePattern(fixture, second, defaultMilliBpm, 48000.0, 2);

    SamplerEngine sampler;
    std::vector<float> left(8000, 0.0f);
    std::vector<float> right(8000, 0.0f);
    mixGraph(snapshotA, sampler, 0, 8000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(sampler.activeVoiceCount() == 1);

    std::vector<float> next(8000, 0.0f);
    std::vector<float> nextRight(8000, 0.0f);
    mixGraph(snapshotB, sampler, 8000, 8000, next.data(), nextRight.data());
    REQUIRE(next[0] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(next[3999] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(next[4000] == Catch::Approx(0.2f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("pattern playback does not consume the live Trigger Sample queue")
{
    auto fixture = makeRampAsset(4, "essek-pat-noqueue");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    const auto snapshot = compilePattern(fixture, pattern);

    SamplerEngine sampler;
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);
    const auto rendered = renderRealtime(snapshot, 0, 16, 5);
    REQUIRE(rendered.left[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);

    sampler.requestLiveTrigger(0);
    REQUIRE(sampler.pendingLiveTriggerCount() == 1);
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixGraph(snapshot, sampler, 16, 4, left.data(), right.data());
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("pattern mix path does not grow the CRT heap during repeating playback")
{
    auto fixture = makeRampAsset(8, "essek-pat-heap");
    Pattern pattern;
    const auto channel = pattern.addChannel(fixture.assetId);
    REQUIRE(pattern.setStep(channel, 0, true));
    REQUIRE(pattern.setStep(channel, 1, true));
    const auto snapshot = compilePattern(fixture, pattern);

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

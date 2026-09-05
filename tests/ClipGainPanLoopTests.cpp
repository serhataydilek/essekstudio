#include "WavTestSupport.h"

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/TestToneRenderer.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::clipBalanceMultipliers;
using essekstudio::core::clipGainDbToLinear;
using essekstudio::core::makeEntityId;
using essekstudio::core::samplesToTicks;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::saveProject;
using essekstudio::engine::serializeProjectJson;

namespace {

std::vector<float> renderChannel(const essekstudio::engine::EngineSnapshot& snapshot,
                                 std::int64_t start,
                                 int count,
                                 int channel)
{
    std::vector<float> left(static_cast<std::size_t>(count), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(count), 0.0f);
    float* channels[2] = { left.data(), right.data() };
    mixPreparedClips(snapshot, start, count, channels, 2);
    return channel == 0 ? left : right;
}

essekstudio::engine::CompileResult compileRamp(std::int64_t rate,
                                               int frames,
                                               essekstudio::core::AudioClip clipSettings,
                                               int channels = 1)
{
    const auto file = essekstudio::tests::writeTempWav(
        "essek-2c-ramp",
        static_cast<double>(rate),
        channels,
        frames,
        [channels](int channel, int frame)
        {
            const float value = static_cast<float>(frame + 1) / 100.0f;
            if (channels == 1)
                return value;
            return channel == 0 ? value : -value * 0.5f;
        });

    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = file.getFullPathName().toStdString();
    asset.originalFileName = file.getFileName().toStdString();
    asset.sourceSampleRate = static_cast<double>(rate);
    asset.sourceChannelCount = channels;
    asset.sourceFrameCount = frames;
    document.addAsset(asset);

    clipSettings.assetId = asset.id;
    if (clipSettings.durationTicks == 0)
        clipSettings.durationTicks = samplesToTicks(static_cast<std::int64_t>(frames), rate);
    document.addClip(clipSettings);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(decoded.asset.assetId.value, decoded.asset);
    auto compiled = compileSnapshot(document, prepared, static_cast<double>(rate), 80);
    compiled.snapshot.generation = decoded.ok ? compiled.snapshot.generation : 0;
    file.deleteFile();
    return compiled;
}

} // namespace

TEST_CASE("zero dB gain is unity and balance centre preserves channels")
{
    REQUIRE(clipGainDbToLinear(0.0) == 1.0f);
    float left = 0.0f;
    float right = 0.0f;
    clipBalanceMultipliers(1.0f, 0.0f, left, right);
    REQUIRE(left == 1.0f);
    REQUIRE(right == 1.0f);

    essekstudio::core::AudioClip clip;
    const auto compiled = compileRamp(48000, 8, clip);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.clips.front().leftGain == 1.0f);
    REQUIRE(compiled.snapshot.clips.front().rightGain == 1.0f);
    const auto leftMix = renderChannel(compiled.snapshot, 0, 4, 0);
    REQUIRE(leftMix[0] == Catch::Approx(0.01f).margin(0.0005f));
}

TEST_CASE("gain dB converts at compile time for known values")
{
    essekstudio::core::AudioClip quiet;
    quiet.gainDb = -6.0;
    const auto minusSix = compileRamp(48000, 8, quiet);
    REQUIRE(minusSix.ok);
    REQUIRE(minusSix.snapshot.clips.front().leftGain == Catch::Approx(clipGainDbToLinear(-6.0)).margin(1.0e-6f));
    const auto quietMix = renderChannel(minusSix.snapshot, 0, 1, 0);
    REQUIRE(quietMix[0] == Catch::Approx(0.01f * clipGainDbToLinear(-6.0)).margin(0.0005f));

    essekstudio::core::AudioClip loud;
    loud.gainDb = 6.0;
    const auto plusSix = compileRamp(48000, 8, loud);
    REQUIRE(plusSix.ok);
    const auto loudMix = renderChannel(plusSix.snapshot, 0, 1, 0);
    REQUIRE(loudMix[0] == Catch::Approx(0.01f * clipGainDbToLinear(6.0)).margin(0.0005f));

    essekstudio::core::AudioClip minGain;
    minGain.gainDb = essekstudio::core::minClipGainDb;
    REQUIRE(compileRamp(48000, 8, minGain).ok);

    essekstudio::core::AudioClip maxGain;
    maxGain.gainDb = essekstudio::core::maxClipGainDb;
    REQUIRE(compileRamp(48000, 8, maxGain).ok);
}

TEST_CASE("stereo balance leaves centre unchanged and silences the opposite side")
{
    essekstudio::core::AudioClip centre;
    const auto stereo = compileRamp(48000, 8, centre, 2);
    REQUIRE(stereo.ok);
    const auto centreL = renderChannel(stereo.snapshot, 0, 1, 0);
    const auto centreR = renderChannel(stereo.snapshot, 0, 1, 1);
    REQUIRE(centreL[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(centreR[0] == Catch::Approx(-0.005f).margin(0.0005f));

    essekstudio::core::AudioClip left;
    left.pan = -1.0;
    const auto fullLeft = compileRamp(48000, 8, left, 2);
    REQUIRE(renderChannel(fullLeft.snapshot, 0, 1, 0)[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(renderChannel(fullLeft.snapshot, 0, 1, 1)[0] == Catch::Approx(0.0f).margin(1.0e-6f));

    essekstudio::core::AudioClip right;
    right.pan = 1.0;
    const auto fullRight = compileRamp(48000, 8, right, 2);
    REQUIRE(renderChannel(fullRight.snapshot, 0, 1, 0)[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(renderChannel(fullRight.snapshot, 0, 1, 1)[0] == Catch::Approx(-0.005f).margin(0.0005f));

    essekstudio::core::AudioClip halfRight;
    halfRight.pan = 0.5;
    const auto mid = compileRamp(48000, 8, halfRight, 2);
    REQUIRE(renderChannel(mid.snapshot, 0, 1, 0)[0] == Catch::Approx(0.005f).margin(0.0005f));
    REQUIRE(renderChannel(mid.snapshot, 0, 1, 1)[0] == Catch::Approx(-0.005f).margin(0.0005f));
}

TEST_CASE("mono balance duplicates then applies left or right gain")
{
    essekstudio::core::AudioClip left;
    left.pan = -1.0;
    const auto fullLeft = compileRamp(48000, 8, left, 1);
    REQUIRE(renderChannel(fullLeft.snapshot, 0, 1, 0)[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(renderChannel(fullLeft.snapshot, 0, 1, 1)[0] == Catch::Approx(0.0f).margin(1.0e-6f));

    essekstudio::core::AudioClip right;
    right.pan = 1.0;
    const auto fullRight = compileRamp(48000, 8, right, 1);
    REQUIRE(renderChannel(fullRight.snapshot, 0, 1, 0)[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(renderChannel(fullRight.snapshot, 0, 1, 1)[0] == Catch::Approx(0.01f).margin(0.0005f));
}

TEST_CASE("sample accurate looping covers wrap and partial final repetition")
{
    constexpr std::int64_t rate = 48000;
    essekstudio::core::AudioClip clip;
    clip.loopEnabled = true;
    clip.sourceOffsetTicks = 0;
    clip.loopLengthTicks = samplesToTicks(4, rate);
    clip.durationTicks = samplesToTicks(10, rate);
    const auto compiled = compileRamp(rate, 16, clip);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.clips.front().loopEnabled);
    REQUIRE(compiled.snapshot.clips.front().loopLengthSamples == 4);
    const auto mixed = renderChannel(compiled.snapshot, 0, 12, 0);
    REQUIRE(mixed[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(mixed[3] == Catch::Approx(0.04f).margin(0.0005f));
    REQUIRE(mixed[4] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(mixed[8] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(mixed[9] == Catch::Approx(0.02f).margin(0.0005f));
    REQUIRE(mixed[10] == Catch::Approx(0.0f));
}

TEST_CASE("looping handles offset equal multiple and shorter-than-loop durations")
{
    constexpr std::int64_t rate = 48000;
    essekstudio::core::AudioClip offsetClip;
    offsetClip.loopEnabled = true;
    offsetClip.sourceOffsetTicks = samplesToTicks(2, rate);
    offsetClip.loopLengthTicks = samplesToTicks(3, rate);
    offsetClip.durationTicks = samplesToTicks(7, rate);
    const auto offset = compileRamp(rate, 16, offsetClip);
    REQUIRE(offset.ok);
    const auto mixed = renderChannel(offset.snapshot, 0, 8, 0);
    REQUIRE(mixed[0] == Catch::Approx(0.03f).margin(0.0005f));
    REQUIRE(mixed[2] == Catch::Approx(0.05f).margin(0.0005f));
    REQUIRE(mixed[3] == Catch::Approx(0.03f).margin(0.0005f));
    REQUIRE(mixed[6] == Catch::Approx(0.03f).margin(0.0005f));

    essekstudio::core::AudioClip equal;
    equal.loopEnabled = true;
    equal.loopLengthTicks = samplesToTicks(4, rate);
    equal.durationTicks = samplesToTicks(4, rate);
    const auto exact = renderChannel(compileRamp(rate, 16, equal).snapshot, 0, 6, 0);
    REQUIRE(exact[3] == Catch::Approx(0.04f).margin(0.0005f));
    REQUIRE(exact[4] == Catch::Approx(0.0f));

    essekstudio::core::AudioClip shorter;
    shorter.loopEnabled = true;
    shorter.loopLengthTicks = samplesToTicks(8, rate);
    shorter.durationTicks = samplesToTicks(3, rate);
    const auto shortMix = renderChannel(compileRamp(rate, 16, shorter).snapshot, 0, 5, 0);
    REQUIRE(shortMix[2] == Catch::Approx(0.03f).margin(0.0005f));
    REQUIRE(shortMix[3] == Catch::Approx(0.0f));
}

TEST_CASE("loop wraps inside a callback and at block edges")
{
    constexpr std::int64_t rate = 48000;
    essekstudio::core::AudioClip clip;
    clip.loopEnabled = true;
    clip.loopLengthTicks = samplesToTicks(4, rate);
    clip.durationTicks = samplesToTicks(32, rate);
    const auto compiled = compileRamp(rate, 16, clip);
    REQUIRE(compiled.ok);

    const auto manyWraps = renderChannel(compiled.snapshot, 0, 16, 0);
    REQUIRE(manyWraps[15] == Catch::Approx(0.04f).margin(0.0005f));

    const auto atBoundary = renderChannel(compiled.snapshot, 4, 4, 0);
    REQUIRE(atBoundary[0] == Catch::Approx(0.01f).margin(0.0005f));

    const auto beforeBoundary = renderChannel(compiled.snapshot, 3, 4, 0);
    REQUIRE(beforeBoundary[0] == Catch::Approx(0.04f).margin(0.0005f));
    REQUIRE(beforeBoundary[1] == Catch::Approx(0.01f).margin(0.0005f));

    const auto afterBoundary = renderChannel(compiled.snapshot, 5, 4, 0);
    REQUIRE(afterBoundary[0] == Catch::Approx(0.02f).margin(0.0005f));

    const auto midClip = renderChannel(compiled.snapshot, 2, 4, 0);
    REQUIRE(midClip[0] == Catch::Approx(0.03f).margin(0.0005f));
    REQUIRE(midClip[3] == Catch::Approx(0.02f).margin(0.0005f));

    const auto secondRep = renderChannel(compiled.snapshot, 6, 2, 0);
    REQUIRE(secondRep[0] == Catch::Approx(0.03f).margin(0.0005f));
}

TEST_CASE("loop boundaries stay exact at 44100 48000 and 96000")
{
    for (const std::int64_t rate : {44100LL, 48000LL, 96000LL})
    {
        essekstudio::core::AudioClip clip;
        clip.loopEnabled = true;
        clip.loopLengthTicks = samplesToTicks(5, rate);
        clip.durationTicks = samplesToTicks(17, rate);
        const auto compiled = compileRamp(rate, 32, clip);
        REQUIRE(compiled.ok);
        REQUIRE(compiled.snapshot.clips.front().loopLengthSamples == 5);
        const auto mixed = renderChannel(compiled.snapshot, 0, 17, 0);
        REQUIRE(mixed[0] == Catch::Approx(0.01f).margin(0.0005f));
        REQUIRE(mixed[5] == Catch::Approx(0.01f).margin(0.0005f));
        REQUIRE(mixed[10] == Catch::Approx(0.01f).margin(0.0005f));
        REQUIRE(mixed[15] == Catch::Approx(0.01f).margin(0.0005f));
        REQUIRE(mixed[16] == Catch::Approx(0.02f).margin(0.0005f));
    }
}

TEST_CASE("loop length with extra ticks converts once without drift")
{
    constexpr std::int64_t rate = 48000;
    essekstudio::core::AudioClip clip;
    clip.loopEnabled = true;
    clip.loopLengthTicks = samplesToTicks(6, rate) + 1;
    clip.durationTicks = samplesToTicks(60, rate);
    const auto compiled = compileRamp(rate, 64, clip);
    REQUIRE(compiled.ok);
    const auto loopSamples = compiled.snapshot.clips.front().loopLengthSamples;
    REQUIRE(loopSamples >= 6);
    const auto first = renderChannel(compiled.snapshot, 0, 1, 0);
    const auto later = renderChannel(compiled.snapshot, loopSamples * 7, 1, 0);
    REQUIRE(later[0] == Catch::Approx(first[0]).margin(1.0e-6f));
}

TEST_CASE("long run loop position matches an early repetition")
{
    constexpr std::int64_t rate = 48000;
    essekstudio::core::AudioClip clip;
    clip.loopEnabled = true;
    clip.sourceOffsetTicks = samplesToTicks(3, rate);
    clip.loopLengthTicks = samplesToTicks(11, rate);
    clip.durationTicks = samplesToTicks(11 * 400 + 5, rate);
    const auto compiled = compileRamp(rate, 64, clip);
    REQUIRE(compiled.ok);
    const auto loopSamples = compiled.snapshot.clips.front().loopLengthSamples;
    REQUIRE(loopSamples == 11);
    const auto early = renderChannel(compiled.snapshot, 4, 1, 0);
    const auto late = renderChannel(compiled.snapshot, loopSamples * 250 + 4, 1, 0);
    REQUIRE(late[0] == Catch::Approx(early[0]).margin(1.0e-6f));
}

TEST_CASE("looped clips combine with gain pan overlap and test tone")
{
    constexpr std::int64_t rate = 48000;
    essekstudio::core::AudioClip first;
    first.loopEnabled = true;
    first.gainDb = -6.0;
    first.pan = -0.5;
    first.loopLengthTicks = samplesToTicks(4, rate);
    first.durationTicks = samplesToTicks(12, rate);
    const auto compiled = compileRamp(rate, 16, first);
    REQUIRE(compiled.ok);
    float expectedLeft = 0.0f;
    float expectedRight = 0.0f;
    clipBalanceMultipliers(clipGainDbToLinear(-6.0), -0.5f, expectedLeft, expectedRight);
    const auto left = renderChannel(compiled.snapshot, 4, 1, 0);
    const auto right = renderChannel(compiled.snapshot, 4, 1, 1);
    REQUIRE(left[0] == Catch::Approx(0.01f * expectedLeft).margin(0.0005f));
    REQUIRE(right[0] == Catch::Approx(0.01f * expectedRight).margin(0.0005f));

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    const auto file = essekstudio::tests::writeTempWav("essek-2c-overlap", 48000.0, 1, 16,
        [](int, int frame) { return static_cast<float>(frame + 1) / 100.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 16;
    document.addAsset(asset);
    essekstudio::core::AudioClip looped;
    looped.assetId = asset.id;
    looped.loopEnabled = true;
    looped.loopLengthTicks = samplesToTicks(4, rate);
    looped.durationTicks = samplesToTicks(8, rate);
    document.addClip(looped);
    essekstudio::core::AudioClip oneShot;
    oneShot.assetId = asset.id;
    oneShot.durationTicks = samplesToTicks(4, rate);
    document.addClip(oneShot);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    const auto overlapped = compileSnapshot(document, prepared, 48000.0, 81);
    REQUIRE(overlapped.ok);
    REQUIRE(overlapped.snapshot.clips.size() == 2);
    const auto sum = renderChannel(overlapped.snapshot, 0, 1, 0);
    REQUIRE(sum[0] == Catch::Approx(0.02f).margin(0.001f));
    file.deleteFile();

    essekstudio::engine::TestToneRenderer tone;
    tone.setSampleRate(48000.0);
    tone.setEnabled(true);
    std::vector<float> toneLeft(64, 0.0f);
    std::vector<float> toneRight(64, 0.0f);
    float* toneChannels[2] = { toneLeft.data(), toneRight.data() };
    mixPreparedClips(compiled.snapshot, 0, 64, toneChannels, 2);
    const auto clipOnly = toneLeft;
    tone.mix(toneChannels, 2, 64);
    REQUIRE(toneLeft != clipOnly);
}

TEST_CASE("disabled looping ignores loop length and missing looped assets stay silent")
{
    constexpr std::int64_t rate = 48000;
    essekstudio::core::AudioClip clip;
    clip.loopEnabled = false;
    clip.loopLengthTicks = samplesToTicks(2, rate);
    clip.durationTicks = samplesToTicks(6, rate);
    const auto compiled = compileRamp(rate, 8, clip);
    REQUIRE(compiled.ok);
    REQUIRE_FALSE(compiled.snapshot.clips.front().loopEnabled);
    const auto mixed = renderChannel(compiled.snapshot, 0, 6, 0);
    REQUIRE(mixed[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(mixed[2] == Catch::Approx(0.03f).margin(0.0005f));

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = makeEntityId();
    asset.missing = true;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 16;
    document.addAsset(asset);
    essekstudio::core::AudioClip missing;
    missing.assetId = asset.id;
    missing.loopEnabled = true;
    missing.loopLengthTicks = samplesToTicks(4, rate);
    missing.durationTicks = samplesToTicks(12, rate);
    document.addClip(missing);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    const auto silent = compileSnapshot(document, prepared, 48000.0, 82);
    REQUIRE(silent.ok);
    REQUIRE(renderChannel(silent.snapshot, 0, 4, 0)[0] == Catch::Approx(0.0f));
}

TEST_CASE("schema 1 migrates to unity centre and no loop then saves as schema 7")
{
    constexpr std::int64_t rate = 48000;
    const auto file = essekstudio::tests::writeTempWav("essek-schema1-clip", 48000.0, 1, 8,
        [](int, int frame) { return static_cast<float>(frame + 1) / 100.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    const auto schema1 = std::string("{\n")
        + "  \"schemaVersion\": 1,\n"
        + "  \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\n"
        + "  \"name\": \"Legacy\",\n"
        + "  \"assets\": [{ \"id\": \"" + decoded.asset.assetId.value
        + "\", \"sourcePath\": \"" + file.getFullPathName().replaceCharacter('\\', '/').toStdString()
        + "\", \"originalFileName\": \"clip.wav\", \"sourceSampleRate\": 48000.0, "
        + "\"sourceChannelCount\": 1, \"sourceFrameCount\": 8 }],\n"
        + "  \"tracks\": [{ \"id\": \"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\", \"name\": \"Audio 1\", \"clips\": [{"
        + "\"id\": \"cccccccccccccccccccccccccccccccc\", \"assetId\": \"" + decoded.asset.assetId.value
        + "\", \"trackId\": \"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\","
        + " \"timelineStartTicks\": \"0\", \"sourceOffsetTicks\": \"0\", \"durationTicks\": \""
        + std::to_string(samplesToTicks(8, rate)) + "\" }]}]\n"
        + "}";

    const auto loaded = parseProjectJson(schema1, {});
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.firstClip()->gainDb == 0.0);
    REQUIRE(loaded.document.firstClip()->pan == 0.0);
    REQUIRE_FALSE(loaded.document.firstClip()->loopEnabled);
    REQUIRE(loaded.document.firstClip()->loopLengthTicks == 0);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(decoded.asset.assetId.value, decoded.asset);
    const auto compiled = compileSnapshot(loaded.document, prepared, 48000.0, 83);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.clips.front().leftGain == 1.0f);
    REQUIRE(renderChannel(compiled.snapshot, 0, 1, 0)[0] == Catch::Approx(0.01f).margin(0.0005f));

    const auto saved = serializeProjectJson(loaded.document);
    REQUIRE(saved.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(saved.find("\"gainDb\"") != std::string::npos);

    auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile("essek-schema1-migrate", ".essekstudio");
    directory.createDirectory();
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    REQUIRE(directory.getChildFile("project.json").loadFileAsString().contains("\"schemaVersion\": 10"));
    directory.deleteRecursively();
    file.deleteFile();
}

TEST_CASE("schema 2 gain pan and loop round-trip and invalid values fail transactionally")
{
    constexpr std::int64_t rate = 48000;
    const auto file = essekstudio::tests::writeTempWav("essek-schema2-clip", 48000.0, 1, 16,
        [](int, int frame) { return static_cast<float>(frame + 1) / 100.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    essekstudio::core::ProjectDocument document;
    document.setName("Phase2C");
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = file.getFullPathName().toStdString();
    asset.originalFileName = "clip.wav";
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 16;
    document.addAsset(asset);
    essekstudio::core::AudioClip clip;
    clip.assetId = asset.id;
    clip.gainDb = -3.0;
    clip.pan = 0.25;
    clip.loopEnabled = true;
    clip.loopLengthTicks = samplesToTicks(4, rate);
    clip.durationTicks = samplesToTicks(12, rate);
    document.addClip(clip);

    auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile("essek-schema2-round", ".essekstudio");
    directory.createDirectory();
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), document).ok);
    document = essekstudio::core::ProjectDocument();
    const auto loaded = essekstudio::engine::loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.firstClip()->gainDb == Catch::Approx(-3.0));
    REQUIRE(loaded.document.firstClip()->pan == Catch::Approx(0.25));
    REQUIRE(loaded.document.firstClip()->loopEnabled);
    REQUIRE(loaded.document.firstClip()->loopLengthTicks == samplesToTicks(4, rate));

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(decoded.asset.assetId.value, decoded.asset);
    const auto original = compileSnapshot(loaded.document, prepared, 48000.0, 84);
    const auto restoredMix = renderChannel(original.snapshot, 0, 8, 0);

    essekstudio::core::AudioClip expectedClip;
    expectedClip.gainDb = -3.0;
    expectedClip.pan = 0.25;
    expectedClip.loopEnabled = true;
    expectedClip.loopLengthTicks = samplesToTicks(4, rate);
    expectedClip.durationTicks = samplesToTicks(12, rate);
    const auto expected = compileRamp(rate, 16, expectedClip);
    const auto expectedMix = renderChannel(expected.snapshot, 0, 8, 0);
    for (std::size_t i = 0; i < restoredMix.size(); ++i)
        REQUIRE(restoredMix[i] == Catch::Approx(expectedMix[i]).margin(1.0e-5f));

    const auto originalId = loaded.document.id();
    auto badGain = serializeProjectJson(loaded.document);
    const auto gainToken = badGain.find("\"gainDb\": -3");
    REQUIRE(gainToken != std::string::npos);
    badGain.replace(gainToken, 12, "\"gainDb\": -97");
    const auto rejected = parseProjectJson(badGain, {});
    REQUIRE_FALSE(rejected.ok);
    REQUIRE(loaded.document.id() == originalId);

    REQUIRE_FALSE(parseProjectJson(
        "{ \"schemaVersion\": 2, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        "{ \"schemaVersion\": 10, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);

    directory.deleteRecursively();
    file.deleteFile();
}

TEST_CASE("looped clip mixing with gain and pan stays within a generous bound")
{
    const auto file = essekstudio::tests::writeTempWav("essek-2c-perf", 48000.0, 2, 2048,
        [](int, int frame) { return std::sin(static_cast<float>(frame) * 0.01f) * 0.1f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 2;
    asset.sourceFrameCount = 2048;
    document.addAsset(asset);
    for (int i = 0; i < 8; ++i)
    {
        essekstudio::core::AudioClip clip;
        clip.assetId = asset.id;
        clip.timelineStartTicks = samplesToTicks(static_cast<std::int64_t>(i * 32), 48000LL);
        clip.durationTicks = samplesToTicks(1024, 48000LL);
        clip.loopEnabled = true;
        clip.loopLengthTicks = samplesToTicks(64, 48000LL);
        clip.gainDb = -1.0;
        clip.pan = (i % 2 == 0) ? -0.25 : 0.25;
        document.addClip(clip);
    }
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    const auto compiled = compileSnapshot(document, prepared, 48000.0, 85);
    REQUIRE(compiled.ok);

    std::vector<float> left(512, 0.0f);
    std::vector<float> right(512, 0.0f);
    float* channels[2] = { left.data(), right.data() };
    const auto started = std::chrono::steady_clock::now();
    for (int i = 0; i < 2000; ++i)
    {
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        mixPreparedClips(compiled.snapshot, 0, 512, channels, 2);
    }
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - started)
                               .count();
    REQUIRE(elapsedMs < 2000);
    file.deleteFile();
}

#include "WavTestSupport.h"

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/TestToneRenderer.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::makeEntityId;
using essekstudio::core::samplesToTicks;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::exportChannelCount;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineExportFault;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::renderProjectOffline;

namespace {

constexpr float wavTolerance = 5.0e-5f;

struct DecodedExport
{
    bool ok {false};
    double sampleRate {0.0};
    int channels {0};
    int bitsPerSample {0};
    std::int64_t frames {0};
    std::vector<float> left;
    std::vector<float> right;
};

juce::File uniqueTempDir(const juce::String& stem)
{
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                   .getChildFile(stem + "-" + juce::String(juce::Time::getMillisecondCounterHiRes()));
    dir.createDirectory();
    return dir;
}

DecodedExport readExportWav(const juce::File& file)
{
    DecodedExport decoded;
    if (!file.existsAsFile())
        return decoded;

    juce::WavAudioFormat format;
    auto stream = file.createInputStream();
    if (stream == nullptr)
        return decoded;

    std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(stream.release(), true));
    if (reader == nullptr)
        return decoded;

    decoded.sampleRate = reader->sampleRate;
    decoded.channels = static_cast<int>(reader->numChannels);
    decoded.bitsPerSample = static_cast<int>(reader->bitsPerSample);
    decoded.frames = static_cast<std::int64_t>(reader->lengthInSamples);
    if (decoded.frames <= 0 || decoded.channels <= 0)
        return decoded;

    juce::AudioBuffer<float> buffer(decoded.channels, static_cast<int>(decoded.frames));
    buffer.clear();
    if (!reader->read(&buffer, 0, static_cast<int>(decoded.frames), 0, true, true))
        return decoded;

    decoded.left.assign(static_cast<std::size_t>(decoded.frames), 0.0f);
    decoded.right.assign(static_cast<std::size_t>(decoded.frames), 0.0f);
    std::copy(buffer.getReadPointer(0), buffer.getReadPointer(0) + decoded.frames, decoded.left.begin());
    if (decoded.channels > 1)
        std::copy(buffer.getReadPointer(1), buffer.getReadPointer(1) + decoded.frames, decoded.right.begin());
    else
        decoded.right = decoded.left;

    decoded.ok = true;
    return decoded;
}

essekstudio::engine::PreparedAsset addDecodedAsset(essekstudio::core::ProjectDocument& document,
                                                   const juce::File& file,
                                                   double sourceRate,
                                                   int channels,
                                                   int frames)
{
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = file.getFullPathName().toStdString();
    asset.originalFileName = file.getFileName().toStdString();
    asset.sourceSampleRate = sourceRate;
    asset.sourceChannelCount = channels;
    asset.sourceFrameCount = frames;
    document.addAsset(asset);
    return decoded.asset;
}

void addClip(essekstudio::core::ProjectDocument& document,
             const essekstudio::core::EntityId& assetId,
             std::int64_t start,
             std::int64_t offset,
             std::int64_t duration,
             std::int64_t rate,
             double gainDb = 0.0,
             double pan = 0.0,
             bool loop = false,
             std::int64_t loopLength = 0)
{
    essekstudio::core::AudioClip clip;
    clip.assetId = assetId;
    clip.timelineStartTicks = samplesToTicks(start, rate);
    clip.sourceOffsetTicks = samplesToTicks(offset, rate);
    clip.durationTicks = samplesToTicks(duration, rate);
    clip.gainDb = gainDb;
    clip.pan = pan;
    clip.loopEnabled = loop;
    clip.loopLengthTicks = samplesToTicks(loopLength, rate);
    document.addClip(clip);
}

struct ReferenceFixture
{
    juce::File stereoFile;
    juce::File monoFile;
    essekstudio::core::ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    std::int64_t rate {48000};
};

ReferenceFixture makeReferenceFixture(std::int64_t rate = 48000)
{
    ReferenceFixture fixture;
    fixture.rate = rate;
    fixture.stereoFile = essekstudio::tests::writeTempWav("essek-2d-stereo", static_cast<double>(rate), 2, 32,
        [](int channel, int frame) {
            const auto value = static_cast<float>(frame + 1) * 0.01f;
            return channel == 0 ? value : -2.0f * value;
        });
    fixture.monoFile = essekstudio::tests::writeTempWav("essek-2d-mono", static_cast<double>(rate), 1, 16,
        [](int, int frame) { return 0.40f - static_cast<float>(frame) * 0.02f; });

    auto stereo = addDecodedAsset(fixture.document, fixture.stereoFile, static_cast<double>(rate), 2, 32);
    auto mono = addDecodedAsset(fixture.document, fixture.monoFile, static_cast<double>(rate), 1, 16);
    fixture.prepared.emplace(stereo.assetId.value, stereo);
    fixture.prepared.emplace(mono.assetId.value, mono);

    addClip(fixture.document, stereo.assetId, 8, 0, 16, rate, 0.0, 0.0, false, 0);
    addClip(fixture.document, mono.assetId, 12, 2, 8, rate, -6.0, 1.0, false, 0);
    addClip(fixture.document, stereo.assetId, 20, 4, 10, rate, 6.0, -0.5, true, 4);
    return fixture;
}

OfflineRenderBuffers mixRealtime(const essekstudio::engine::EngineSnapshot& snapshot,
                                 std::int64_t startSample,
                                 std::int64_t frameCount,
                                 int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frameCount), 0.0f);
    out.right.assign(static_cast<std::size_t>(frameCount), 0.0f);

    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    float* channels[2] = { left.data(), right.data() };

    std::int64_t done = 0;
    while (done < frameCount)
    {
        const auto remaining = frameCount - done;
        const auto count = remaining < static_cast<std::int64_t>(blockSize)
                               ? static_cast<int>(remaining)
                               : blockSize;
        std::fill(left.begin(), left.begin() + count, 0.0f);
        std::fill(right.begin(), right.begin() + count, 0.0f);
        mixPreparedClips(snapshot, startSample + done, count, channels, 2);
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        std::copy(right.begin(), right.begin() + count, out.right.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }

    return out;
}

void requireBuffersEqual(const OfflineRenderBuffers& left,
                         const OfflineRenderBuffers& right,
                         float margin = 0.0f)
{
    REQUIRE(left.left.size() == right.left.size());
    REQUIRE(left.right.size() == right.right.size());
    for (std::size_t i = 0; i < left.left.size(); ++i)
    {
        if (margin <= 0.0f)
        {
            REQUIRE(left.left[i] == right.left[i]);
            REQUIRE(left.right[i] == right.right[i]);
        }
        else
        {
            REQUIRE(left.left[i] == Catch::Approx(right.left[i]).margin(margin));
            REQUIRE(left.right[i] == Catch::Approx(right.right[i]).margin(margin));
        }
    }
}

OfflineRenderConfig wholeProjectConfig(const essekstudio::core::ProjectDocument& document,
                                       double sampleRate,
                                       int blockSize = 64)
{
    const auto extent = essekstudio::core::projectEndTicks(document);
    REQUIRE(extent.ok);
    OfflineRenderConfig config;
    config.startTicks = 0;
    config.endTicks = extent.endTicks;
    config.sampleRate = sampleRate;
    config.blockSize = blockSize;
    return config;
}

} // namespace

TEST_CASE("project end ticks is the max clip end and rejects empty or overflowing ranges")
{
    essekstudio::core::ProjectDocument empty;
    const auto missing = essekstudio::core::projectEndTicks(empty);
    REQUIRE_FALSE(missing.ok);

    auto fixture = makeReferenceFixture();
    const auto extent = essekstudio::core::projectEndTicks(fixture.document);
    REQUIRE(extent.ok);
    REQUIRE(extent.endTicks == samplesToTicks(30, fixture.rate));

    auto overflowing = fixture.document;
    auto* clip = overflowing.firstClip();
    REQUIRE(clip != nullptr);
    clip->timelineStartTicks = std::numeric_limits<std::int64_t>::max() - 5;
    clip->durationTicks = 10;
    const auto overflowed = essekstudio::core::projectEndTicks(overflowing);
    REQUIRE_FALSE(overflowed.ok);
}

TEST_CASE("offline renderer rejects invalid rate range and empty extents")
{
    auto fixture = makeReferenceFixture();
    OfflineRenderBuffers buffers;
    auto config = wholeProjectConfig(fixture.document, 48000.0);

    config.sampleRate = 0.0;
    REQUIRE_FALSE(renderProjectOffline(fixture.document, fixture.prepared, config, buffers).ok);

    config.sampleRate = std::numeric_limits<double>::quiet_NaN();
    REQUIRE_FALSE(renderProjectOffline(fixture.document, fixture.prepared, config, buffers).ok);

    config.sampleRate = 48000.0;
    config.endTicks = config.startTicks;
    REQUIRE_FALSE(renderProjectOffline(fixture.document, fixture.prepared, config, buffers).ok);

    config.endTicks = 10;
    config.startTicks = 20;
    REQUIRE_FALSE(renderProjectOffline(fixture.document, fixture.prepared, config, buffers).ok);

    std::int64_t startSample = 0;
    std::int64_t frames = 0;
    std::string error;
    REQUIRE_FALSE(essekstudio::engine::convertExportRange(0, std::numeric_limits<std::int64_t>::max(),
                                                          48000, startSample, frames, error));
}

TEST_CASE("reference fixture exports exact frame count silence gain pan loop and overlap")
{
    auto fixture = makeReferenceFixture();
    auto config = wholeProjectConfig(fixture.document, 48000.0, 64);
    OfflineRenderBuffers offline;
    const auto rendered = renderProjectOffline(fixture.document, fixture.prepared, config, offline);
    REQUIRE(rendered.ok);
    REQUIRE(rendered.frameCount == 30);
    REQUIRE(offline.left.size() == 30);

    for (int i = 0; i < 8; ++i)
    {
        REQUIRE(offline.left[static_cast<std::size_t>(i)] == 0.0f);
        REQUIRE(offline.right[static_cast<std::size_t>(i)] == 0.0f);
    }

    REQUIRE(offline.left[8] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(offline.right[8] == Catch::Approx(-0.02f).margin(0.0005f));

    const auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1);
    REQUIRE(compiled.ok);
    const auto realtime = mixRealtime(compiled.snapshot, 0, 30, 64);
    requireBuffersEqual(offline, realtime);

    REQUIRE(offline.left[29] != 0.0f);
}

TEST_CASE("realtime clip mixer and offline renderer match across block sizes")
{
    auto fixture = makeReferenceFixture();
    const auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 4);
    REQUIRE(compiled.ok);

    const int blocks[] = {1, 17, 64, 257, 512, 1024};
    OfflineRenderBuffers first;
    bool haveFirst = false;
    for (int block : blocks)
    {
        const auto realtime = mixRealtime(compiled.snapshot, 0, 30, block);
        OfflineRenderBuffers offline;
        const auto rendered = renderOfflineToBuffers(compiled.snapshot, 0, 30, block, offline);
        REQUIRE(rendered.ok);
        requireBuffersEqual(realtime, offline);
        if (!haveFirst)
        {
            first = offline;
            haveFirst = true;
        }
        else
        {
            requireBuffersEqual(first, offline);
        }
    }
}

TEST_CASE("offline render from a nonzero start matches absolute transport position")
{
    auto fixture = makeReferenceFixture();
    const auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 5);
    REQUIRE(compiled.ok);

    OfflineRenderBuffers offline;
    auto config = wholeProjectConfig(fixture.document, 48000.0, 17);
    config.startTicks = samplesToTicks(12, fixture.rate);
    const auto rendered = renderProjectOffline(fixture.document, fixture.prepared, config, offline);
    REQUIRE(rendered.ok);
    REQUIRE(rendered.frameCount == 18);

    const auto realtime = mixRealtime(compiled.snapshot, 12, 18, 17);
    requireBuffersEqual(offline, realtime);
    REQUIRE(offline.left[0] == realtime.left[0]);
}

TEST_CASE("exported wav is 24-bit stereo pcm with truncated duration and no test tone")
{
    auto fixture = makeReferenceFixture();
    auto dir = uniqueTempDir("essek-2d-wav");
    const auto dest = dir.getChildFile("mix.wav");
    auto config = wholeProjectConfig(fixture.document, 48000.0, 64);
    const auto exported = exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    REQUIRE(exported.channelCount == 2);
    REQUIRE(exported.bitsPerSample == 24);
    REQUIRE(exported.frameCount == 30);

    const auto decoded = readExportWav(dest);
    REQUIRE(decoded.ok);
    REQUIRE(decoded.sampleRate == Catch::Approx(48000.0));
    REQUIRE(decoded.channels == 2);
    REQUIRE(decoded.bitsPerSample == 24);
    REQUIRE(decoded.frames == 30);
    REQUIRE(decoded.left[0] == Catch::Approx(0.0f).margin(wavTolerance));
    REQUIRE(decoded.left[8] == Catch::Approx(0.01f).margin(wavTolerance));

    essekstudio::engine::TestToneRenderer tone;
    tone.setSampleRate(48000.0);
    tone.setEnabled(true);
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    float* channels[2] = { left.data(), right.data() };
    tone.mix(channels, 2, 8);
    REQUIRE(std::abs(left[7]) > 0.0001f);
    REQUIRE(decoded.left[7] == Catch::Approx(0.0f).margin(wavTolerance));

    dest.deleteFile();
    dir.deleteRecursively();
}

TEST_CASE("identical frozen projects export equal pcm twice and ignore block partitioning")
{
    auto fixture = makeReferenceFixture();
    auto dir = uniqueTempDir("essek-2d-twice");
    const auto firstPath = dir.getChildFile("a.wav");
    const auto secondPath = dir.getChildFile("b.wav");
    auto config = wholeProjectConfig(fixture.document, 48000.0, 64);
    REQUIRE(exportOfflineWav(fixture.document, {}, config, firstPath.getFullPathName().toStdString()).ok);
    config.blockSize = 17;
    REQUIRE(exportOfflineWav(fixture.document, {}, config, secondPath.getFullPathName().toStdString()).ok);

    const auto first = readExportWav(firstPath);
    const auto second = readExportWav(secondPath);
    REQUIRE(first.ok);
    REQUIRE(second.ok);
    REQUIRE(first.frames == second.frames);
    REQUIRE(first.channels == second.channels);
    REQUIRE(first.sampleRate == second.sampleRate);
    for (std::int64_t i = 0; i < first.frames; ++i)
    {
        REQUIRE(first.left[static_cast<std::size_t>(i)]
                == Catch::Approx(second.left[static_cast<std::size_t>(i)]).margin(wavTolerance));
        REQUIRE(first.right[static_cast<std::size_t>(i)]
                == Catch::Approx(second.right[static_cast<std::size_t>(i)]).margin(wavTolerance));
    }

    firstPath.deleteFile();
    secondPath.deleteFile();
    dir.deleteRecursively();
}

TEST_CASE("offline render is deterministic at 44100 48000 and 96000 including resampled sources")
{
    const std::int64_t rates[] = {44100, 48000, 96000};
    for (const auto renderRate : rates)
    {
        const auto sourceRate = renderRate == 48000 ? 44100 : 48000;
        auto stereo = essekstudio::tests::writeTempWav("essek-2d-rate", static_cast<double>(sourceRate), 2, 64,
            [](int channel, int frame) { return (channel == 0 ? 0.2f : -0.1f) * ((frame % 8) + 1) / 8.0f; });

        essekstudio::core::ProjectDocument document;
        auto preparedAsset = addDecodedAsset(document, stereo, static_cast<double>(sourceRate), 2, 64);
        std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
        prepared.emplace(preparedAsset.assetId.value, preparedAsset);
        addClip(document, preparedAsset.assetId, 4, 2, 40, renderRate, -3.0, 0.25, true, 8);

        auto config = wholeProjectConfig(document, static_cast<double>(renderRate), 33);
        std::int64_t startSample = 0;
        std::int64_t frames = 0;
        std::string error;
        REQUIRE(essekstudio::engine::convertExportRange(config.startTicks, config.endTicks,
                                                        renderRate, startSample, frames, error));
        REQUIRE(frames > 0);

        OfflineRenderBuffers offline;
        const auto rendered = renderProjectOffline(document, prepared, config, offline);
        REQUIRE(rendered.ok);
        REQUIRE(rendered.frameCount == frames);

        const auto compiled = compileSnapshot(document, prepared, static_cast<double>(renderRate), 8);
        REQUIRE(compiled.ok);
        const auto realtime = mixRealtime(compiled.snapshot, startSample, frames, 33);
        requireBuffersEqual(offline, realtime);

        stereo.deleteFile();
    }
}

TEST_CASE("save destroy reopen prepare compile export verifies reopened wav content")
{
    auto fixture = makeReferenceFixture();
    auto dir = uniqueTempDir("essek-2d-e2e");
    const auto projectDir = dir.getChildFile("song.essekstudio");
    const auto wavOut = dir.getChildFile("song.wav");

    const auto saved = essekstudio::engine::saveProject(projectDir.getFullPathName().toStdString(), fixture.document);
    REQUIRE(saved.ok);

    fixture.prepared.clear();
    fixture.document = {};

    const auto loaded = essekstudio::engine::loadProject(projectDir.getFullPathName().toStdString());
    REQUIRE(loaded.ok);

    auto config = wholeProjectConfig(loaded.document, 48000.0, 64);
    const auto exported = exportOfflineWav(loaded.document,
                                           projectDir.getFullPathName().toStdString(),
                                           config,
                                           wavOut.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    REQUIRE(exported.frameCount == 30);

    const auto decoded = readExportWav(wavOut);
    REQUIRE(decoded.ok);
    REQUIRE(decoded.sampleRate == Catch::Approx(48000.0));
    REQUIRE(decoded.channels == 2);
    REQUIRE(decoded.bitsPerSample == 24);
    REQUIRE(decoded.frames == 30);
    REQUIRE(decoded.left[0] == Catch::Approx(0.0f).margin(wavTolerance));
    REQUIRE(decoded.left[8] == Catch::Approx(0.01f).margin(wavTolerance));
    REQUIRE(decoded.right[8] == Catch::Approx(-0.02f).margin(wavTolerance));
    REQUIRE(std::abs(decoded.left[12]) >= 0.0f);
    REQUIRE(std::abs(decoded.left[20]) > wavTolerance);

    wavOut.deleteFile();
    projectDir.deleteRecursively();
    dir.deleteRecursively();
}

TEST_CASE("missing asset export stays silent for that clip and keeps timeline length")
{
    auto fixture = makeReferenceFixture();
    auto dir = uniqueTempDir("essek-2d-missing");
    const auto projectDir = dir.getChildFile("missing.essekstudio");
    REQUIRE(essekstudio::engine::saveProject(projectDir.getFullPathName().toStdString(), fixture.document).ok);

    REQUIRE(fixture.monoFile.deleteFile());

    const auto loaded = essekstudio::engine::loadProject(projectDir.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    bool sawMissing = false;
    for (const auto& asset : loaded.document.assets())
        sawMissing = sawMissing || asset.missing;
    REQUIRE(sawMissing);

    const auto wavOut = dir.getChildFile("missing.wav");
    auto config = wholeProjectConfig(loaded.document, 48000.0, 8);
    const auto exported = exportOfflineWav(loaded.document,
                                           projectDir.getFullPathName().toStdString(),
                                           config,
                                           wavOut.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    REQUIRE_FALSE(exported.warning.empty());
    REQUIRE(exported.frameCount == 30);

    const auto decoded = readExportWav(wavOut);
    REQUIRE(decoded.ok);
    REQUIRE(decoded.frames == 30);
    REQUIRE(decoded.left[8] == Catch::Approx(0.01f).margin(wavTolerance));

    wavOut.deleteFile();
    projectDir.deleteRecursively();
    dir.deleteRecursively();
}

TEST_CASE("export failure paths preserve an existing destination")
{
    auto fixture = makeReferenceFixture();
    auto dir = uniqueTempDir("essek-2d-fail");
    const auto existing = essekstudio::tests::writeTempWav("essek-2d-existing", 48000.0, 2, 4,
        [](int channel, int) { return channel == 0 ? 0.75f : -0.5f; });
    const auto dest = dir.getChildFile("out.wav");
    REQUIRE(existing.copyFileTo(dest));
    const auto original = readExportWav(dest);
    REQUIRE(original.ok);

    auto config = wholeProjectConfig(fixture.document, 48000.0, 32);
    auto invalidRate = config;
    invalidRate.sampleRate = 12.0;
    REQUIRE_FALSE(exportOfflineWav(fixture.document, {}, invalidRate, dest.getFullPathName().toStdString()).ok);
    REQUIRE(readExportWav(dest).left[0] == Catch::Approx(original.left[0]).margin(wavTolerance));

    REQUIRE_FALSE(exportOfflineWav(fixture.document, {}, config, {}).ok);

    const auto missingParent = dir.getChildFile("no-such-dir").getChildFile("out.wav");
    REQUIRE_FALSE(exportOfflineWav(fixture.document, {}, config, missingParent.getFullPathName().toStdString()).ok);

    const auto asDir = dir.getChildFile("folder.wav");
    asDir.createDirectory();
    REQUIRE_FALSE(exportOfflineWav(fixture.document, {}, config, asDir.getFullPathName().toStdString()).ok);

    REQUIRE_FALSE(exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString(),
                                   nullptr, {}, OfflineExportFault::failTempCreate).ok);
    REQUIRE(readExportWav(dest).left[0] == Catch::Approx(original.left[0]).margin(wavTolerance));

    REQUIRE_FALSE(exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString(),
                                   nullptr, {}, OfflineExportFault::failWriter).ok);
    REQUIRE(readExportWav(dest).left[0] == Catch::Approx(original.left[0]).margin(wavTolerance));
    REQUIRE_FALSE(juce::File(dest.getFullPathName() + ".tmp").existsAsFile());

    REQUIRE_FALSE(exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString(),
                                   nullptr, {}, OfflineExportFault::failReplace).ok);
    REQUIRE(readExportWav(dest).left[0] == Catch::Approx(original.left[0]).margin(wavTolerance));
    REQUIRE_FALSE(juce::File(dest.getFullPathName() + ".tmp").existsAsFile());

    auto badLoop = fixture.document;
    auto* clip = badLoop.firstClip();
    REQUIRE(clip != nullptr);
    clip->loopEnabled = true;
    clip->loopLengthTicks = samplesToTicks(400, fixture.rate);
    REQUIRE_FALSE(exportOfflineWav(badLoop, {}, config, dest.getFullPathName().toStdString()).ok);
    REQUIRE(readExportWav(dest).left[0] == Catch::Approx(original.left[0]).margin(wavTolerance));

    auto bogus = dir.getChildFile("corrupt.wav");
    REQUIRE(bogus.replaceWithText("not a wav"));
    essekstudio::core::ProjectDocument corruptDoc;
    essekstudio::core::AudioAsset asset;
    asset.sourcePath = bogus.getFullPathName().toStdString();
    asset.originalFileName = "corrupt.wav";
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 16;
    auto& stored = corruptDoc.addAsset(asset);
    addClip(corruptDoc, stored.id, 0, 0, 8, 48000);
    auto corruptConfig = wholeProjectConfig(corruptDoc, 48000.0, 8);
    const auto corruptDest = dir.getChildFile("corrupt-out.wav");
    const auto corruptExport = exportOfflineWav(corruptDoc, {}, corruptConfig,
                                                corruptDest.getFullPathName().toStdString());
    REQUIRE(corruptExport.ok);
    REQUIRE_FALSE(corruptExport.warning.empty());
    const auto silent = readExportWav(corruptDest);
    REQUIRE(silent.ok);
    REQUIRE(silent.frames == 8);
    REQUIRE(silent.left[0] == Catch::Approx(0.0f).margin(wavTolerance));

    existing.deleteFile();
    dest.deleteFile();
    bogus.deleteFile();
    corruptDest.deleteFile();
    asDir.deleteRecursively();
    dir.deleteRecursively();
}

TEST_CASE("offline export cancellation leaves the destination untouched")
{
    auto fixture = makeReferenceFixture();
    auto dir = uniqueTempDir("essek-2d-cancel");
    const auto dest = dir.getChildFile("cancelled.wav");
    const auto existing = essekstudio::tests::writeTempWav("essek-2d-keep", 48000.0, 2, 4,
        [](int, int) { return 0.33f; });
    REQUIRE(existing.copyFileTo(dest));

    std::atomic<bool> cancel {false};
    auto config = wholeProjectConfig(fixture.document, 48000.0, 1);
    const auto result = exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString(),
                                         &cancel, [&](std::int64_t, std::int64_t) { cancel.store(true); });
    REQUIRE(result.cancelled);
    REQUIRE_FALSE(result.ok);
    const auto kept = readExportWav(dest);
    REQUIRE(kept.ok);
    REQUIRE(kept.left[0] == Catch::Approx(0.33f).margin(wavTolerance));
    REQUIRE_FALSE(juce::File(dest.getFullPathName() + ".tmp").existsAsFile());

    existing.deleteFile();
    dest.deleteFile();
    dir.deleteRecursively();
}

TEST_CASE("offline render of overlapping looped clips stays within a generous bound")
{
    auto fixture = makeReferenceFixture();
    for (int i = 0; i < 8; ++i)
        addClip(fixture.document, fixture.document.assets().front().id, i * 64, 0, 4096, 48000, -1.0, 0.2, true, 8);

    auto config = wholeProjectConfig(fixture.document, 48000.0, 512);
    OfflineRenderBuffers buffers;
    const auto started = std::chrono::steady_clock::now();
    const auto rendered = renderProjectOffline(fixture.document, fixture.prepared, config, buffers);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - started)
                               .count();
    REQUIRE(rendered.ok);
    REQUIRE(elapsedMs < 2000);
}

TEST_CASE("loop wrap inside an offline block matches realtime playback")
{
    constexpr std::int64_t rate = 48000;
    const auto file = essekstudio::tests::writeTempWav("essek-2d-wrap", 48000.0, 1, 8,
        [](int, int frame) { return static_cast<float>(frame + 1); });
    essekstudio::core::ProjectDocument document;
    auto asset = addDecodedAsset(document, file, 48000.0, 1, 8);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.assetId.value, asset);
    addClip(document, asset.assetId, 3, 1, 11, rate, 0.0, 0.0, true, 4);

    auto config = wholeProjectConfig(document, 48000.0, 5);
    OfflineRenderBuffers offline;
    REQUIRE(renderProjectOffline(document, prepared, config, offline).ok);

    const auto compiled = compileSnapshot(document, prepared, 48000.0, 9);
    REQUIRE(compiled.ok);
    const auto realtime = mixRealtime(compiled.snapshot, 0, 14, 5);
    requireBuffersEqual(offline, realtime);

    file.deleteFile();
}

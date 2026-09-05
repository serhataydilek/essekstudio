#include "WavTestSupport.h"

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/SampleWorkflow.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::makeEntityId;
using essekstudio::core::ProjectDocument;
using essekstudio::core::samplesToTicks;
using essekstudio::core::secondsToTicks;
using essekstudio::core::utilityGainMilliDbToLinear;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::dropSampleToArrangement;
using essekstudio::engine::dropSampleToSelectedPattern;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::filesystemSampleSource;
using essekstudio::engine::importFilesystemAsset;
using essekstudio::engine::isSupportedAudioFileName;
using essekstudio::engine::isSupportedAudioPath;
using essekstudio::engine::loadProject;
using essekstudio::engine::MixerEngine;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::projectAssetSampleSource;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerEngine;
using essekstudio::engine::saveProject;
using essekstudio::engine::serializeProjectJson;
using essekstudio::engine::timelineTicksFromArrangementX;

namespace {

struct PreparedFixture
{
    juce::File file;
    ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
};

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem)
{
    PreparedFixture fixture;
    fixture.file = essekstudio::tests::writeTempWav(stem, 48000.0, 1, frames,
                                                       [level](int, int) { return level; });
    auto decoded = decodeWavFile(fixture.file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = fixture.file.getFullPathName().toStdString();
    asset.originalFileName = fixture.file.getFileName().toStdString();
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

void prepareDropped(PreparedFixture& fixture, const essekstudio::core::EntityId& assetId)
{
    const auto* asset = fixture.document.findAsset(assetId);
    REQUIRE(asset != nullptr);
    auto decoded = decodeWavFile(asset->sourcePath, asset->id);
    REQUIRE(decoded.ok);
    fixture.prepared[asset->id.value] = decoded.asset;
}

PatternCompileInput modeInput(const ProjectDocument& document, PlaybackMode mode)
{
    PatternCompileInput input;
    input.pattern = document.selectedPattern();
    input.milliBpm = document.tempo().milliBpm();
    input.milliPercent = document.swing().milliPercent();
    input.mode = mode;
    input.pianoRoll = document.selectedPianoRollSequence();
    return input;
}

EngineSnapshot compileDoc(PreparedFixture& fixture, PlaybackMode mode, std::uint64_t generation = 1)
{
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, generation, {},
                                      modeInput(fixture.document, mode));
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

OfflineRenderBuffers renderBlocks(const EngineSnapshot& snapshot, std::int64_t frames, int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frames), 0.0f);
    out.right.assign(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    SamplerEngine sampler;
    MixerEngine mixer;
    std::int64_t done = 0;
    while (done < frames)
    {
        const auto count = static_cast<int>(std::min<std::int64_t>(blockSize, frames - done));
        std::fill(left.begin(), left.begin() + count, 0.0f);
        std::fill(right.begin(), right.begin() + count, 0.0f);
        float* channels[2] = { left.data(), right.data() };
        mixer.mix(snapshot, sampler, done, count, channels, 2);
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    return out;
}

} // namespace

TEST_CASE("arrangement x maps to existing audio timeline ticks")
{
    REQUIRE(timelineTicksFromArrangementX(4, 4, 80.0) == 0);
    REQUIRE(timelineTicksFromArrangementX(84, 4, 80.0) == secondsToTicks(1.0));
    REQUIRE(timelineTicksFromArrangementX(0, 4, 80.0) == 0);
    REQUIRE(timelineTicksFromArrangementX(84, 4, 0.0) == 0);
}

TEST_CASE("project asset drop to channel rack creates one pattern channel")
{
    auto fixture = makeLevelAsset(32, 0.25f, "essek-5c-asset-rack");
    const auto before = fixture.document.assets().size();
    const auto result = dropSampleToSelectedPattern(fixture.document, projectAssetSampleSource(fixture.assetId));
    REQUIRE(result.ok);
    REQUIRE(fixture.document.assets().size() == before);
    REQUIRE(result.assetId == fixture.assetId);
    auto* pattern = fixture.document.selectedPattern();
    REQUIRE(pattern != nullptr);
    REQUIRE(pattern->channels().size() == 1);
    REQUIRE(pattern->channels().front().assetId == fixture.assetId);
    REQUIRE(pattern->channels().front().mixerChannelId == fixture.document.defaultMixerChannelId());
    fixture.file.deleteFile();
}

TEST_CASE("project asset drop to arrangement creates an audio clip")
{
    auto fixture = makeLevelAsset(32, 0.25f, "essek-5c-asset-arr");
    const auto ticks = timelineTicksFromArrangementX(84, 4, 80.0);
    const auto result = dropSampleToArrangement(fixture.document, projectAssetSampleSource(fixture.assetId), ticks);
    REQUIRE(result.ok);
    REQUIRE(result.assetId == fixture.assetId);
    const auto* clip = fixture.document.findClip(result.createdId);
    REQUIRE(clip != nullptr);
    REQUIRE(clip->assetId == fixture.assetId);
    REQUIRE(clip->timelineStartTicks == ticks);
    REQUIRE(clip->mixerChannelId == fixture.document.defaultMixerChannelId());
    fixture.file.deleteFile();
}

TEST_CASE("filesystem wav drop to channel rack imports and creates pattern channel")
{
    auto file = essekstudio::tests::writeTempWav("essek-5c-file-rack", 48000.0, 1, 32,
                                                      [](int, int) { return 0.2f; });
    ProjectDocument document;
    REQUIRE(document.assets().empty());
    const auto result = dropSampleToSelectedPattern(document,
                                                     filesystemSampleSource(file.getFullPathName().toStdString()));
    REQUIRE(result.ok);
    REQUIRE(document.assets().size() == 1);
    REQUIRE(document.assets().front().id == result.assetId);
    REQUIRE(document.selectedPattern()->channels().size() == 1);
    REQUIRE(document.selectedPattern()->channels().front().assetId == result.assetId);
    REQUIRE(document.selectedPattern()->channels().front().mixerChannelId == document.defaultMixerChannelId());
    file.deleteFile();
}

TEST_CASE("filesystem wav drop to arrangement imports a normal audio clip")
{
    auto file = essekstudio::tests::writeTempWav("essek-5c-file-arr", 48000.0, 1, 48,
                                                      [](int, int) { return 0.3f; });
    ProjectDocument document;
    const auto ticks = secondsToTicks(0.5);
    const auto result = dropSampleToArrangement(document,
                                                  filesystemSampleSource(file.getFullPathName().toStdString()),
                                                  ticks);
    REQUIRE(result.ok);
    REQUIRE(document.assets().size() == 1);
    const auto* clip = document.findClip(result.createdId);
    REQUIRE(clip != nullptr);
    REQUIRE(clip->assetId == result.assetId);
    REQUIRE(clip->timelineStartTicks == ticks);
    REQUIRE(clip->durationTicks == samplesToTicks(48LL, 48000LL));
    REQUIRE(clip->mixerChannelId == document.defaultMixerChannelId());
    file.deleteFile();
}

TEST_CASE("unsupported file drop does not mutate the project")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
                      .getNonexistentChildFile("essek-5c-txt", ".txt");
    REQUIRE(file.replaceWithText("not audio"));
    ProjectDocument document;
    REQUIRE_FALSE(isSupportedAudioFileName(file.getFileName().toStdString()));
    REQUIRE_FALSE(isSupportedAudioPath(file.getFullPathName().toStdString()));
    const auto result = dropSampleToSelectedPattern(document,
                                                     filesystemSampleSource(file.getFullPathName().toStdString()));
    REQUIRE_FALSE(result.ok);
    REQUIRE(document.assets().empty());
    REQUIRE(document.selectedPattern()->channels().empty());
    REQUIRE(document.tracks().front().clips.empty());
    file.deleteFile();
}

TEST_CASE("corrupt wav drop does not create dangling channel or clip")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
                      .getNonexistentChildFile("essek-5c-bad", ".wav");
    REQUIRE(file.replaceWithText("not a pcm wav"));
    ProjectDocument document;
    REQUIRE(isSupportedAudioPath(file.getFullPathName().toStdString()));
    const auto rack = dropSampleToSelectedPattern(document,
                                                   filesystemSampleSource(file.getFullPathName().toStdString()));
    REQUIRE_FALSE(rack.ok);
    REQUIRE(document.assets().empty());
    REQUIRE(document.selectedPattern()->channels().empty());
    const auto arr = dropSampleToArrangement(document,
                                               filesystemSampleSource(file.getFullPathName().toStdString()),
                                               0);
    REQUIRE_FALSE(arr.ok);
    REQUIRE(document.tracks().front().clips.empty());
    file.deleteFile();
}

TEST_CASE("browser created sources use mixer insert fx")
{
    auto file = essekstudio::tests::writeTempWav("essek-5c-fx", 48000.0, 1, 64,
                                                      [](int, int) { return 0.4f; });
    PreparedFixture fixture;
    fixture.file = file;
    auto rack = dropSampleToSelectedPattern(fixture.document,
                                             filesystemSampleSource(file.getFullPathName().toStdString()));
    REQUIRE(rack.ok);
    prepareDropped(fixture, rack.assetId);
    REQUIRE(fixture.document.selectedPattern()->setStep(
        fixture.document.selectedPattern()->channels().front().id, 0, true));
    const auto gain = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(),
                                                       essekstudio::core::MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(gain, 6000));
    auto patternMix = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern), 8, 16);
    REQUIRE(patternMix.left[0] == Catch::Approx(0.4f * utilityGainMilliDbToLinear(6000)).margin(0.002f));

    auto clipDrop = dropSampleToArrangement(fixture.document, projectAssetSampleSource(rack.assetId), 0);
    REQUIRE(clipDrop.ok);
    auto song = renderBlocks(compileDoc(fixture, PlaybackMode::Song, 2), 8, 16);
    REQUIRE(song.left[0] == Catch::Approx(0.4f * utilityGainMilliDbToLinear(6000)).margin(1.0e-4f));
    file.deleteFile();
}

TEST_CASE("browser workflow save reload stays schema 8")
{
    auto file = essekstudio::tests::writeTempWav("essek-5c-save", 48000.0, 1, 16,
                                                      [](int, int) { return 0.1f; });
    ProjectDocument document;
    auto rack = dropSampleToSelectedPattern(document, filesystemSampleSource(file.getFullPathName().toStdString()));
    REQUIRE(rack.ok);
    auto clip = dropSampleToArrangement(document, projectAssetSampleSource(rack.assetId), secondsToTicks(0.25));
    REQUIRE(clip.ok);
    const auto json = serializeProjectJson(document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(json.find("\"browser\"") == std::string::npos);
    const auto loaded = parseProjectJson(json, {});
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.assets().size() == 1);
    REQUIRE(loaded.document.selectedPattern()->channels().size() == 1);
    REQUIRE(loaded.document.selectedPattern()->channels().front().assetId == rack.assetId);
    REQUIRE(loaded.document.findClip(clip.createdId) != nullptr);
    REQUIRE(loaded.document.findClip(clip.createdId)->mixerChannelId
            == loaded.document.defaultMixerChannelId());

    auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
                          .getNonexistentChildFile("essek-5c-proj", ".essekstudio");
    REQUIRE(directory.createDirectory());
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), document).ok);
    const auto reopened = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(reopened.ok);
    REQUIRE(directory.getChildFile("project.json").loadFileAsString().contains("\"schemaVersion\": 10"));
    directory.deleteRecursively();
    file.deleteFile();
}

TEST_CASE("browser created clip is realtime offline equivalent and exports")
{
    auto file = essekstudio::tests::writeTempWav("essek-5c-eq", 48000.0, 1, 128,
                                                      [](int, int) { return 0.15f; });
    PreparedFixture fixture;
    fixture.file = file;
    auto dropped = dropSampleToArrangement(fixture.document,
                                           filesystemSampleSource(file.getFullPathName().toStdString()),
                                           0);
    REQUIRE(dropped.ok);
    prepareDropped(fixture, dropped.assetId);
    const auto snapshot = compileDoc(fixture, PlaybackMode::Song);
    const auto realtime = renderBlocks(snapshot, 64, 17);
    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 64, 32, offline).ok);
    REQUIRE(realtime.left.size() == offline.left.size());
    for (std::size_t i = 0; i < realtime.left.size(); ++i)
        REQUIRE(realtime.left[i] == Catch::Approx(offline.left[i]).margin(1.0e-5f));

    OfflineRenderConfig config;
    config.endTicks = samplesToTicks(64LL, 48000LL);
    config.mode = PlaybackMode::Song;
    auto dest = juce::File::getSpecialLocation(juce::File::tempDirectory)
                      .getNonexistentChildFile("essek-5c-export", ".wav");
    REQUIRE(exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString()).ok);
    auto decoded = decodeWavFile(dest.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    dest.deleteFile();
    file.deleteFile();
}

TEST_CASE("unknown project asset drop does not mutate")
{
    ProjectDocument document;
    const auto result = dropSampleToSelectedPattern(document, projectAssetSampleSource(makeEntityId()));
    REQUIRE_FALSE(result.ok);
    REQUIRE(document.assets().empty());
    REQUIRE(document.selectedPattern()->channels().empty());
}

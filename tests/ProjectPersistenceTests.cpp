#include "WavTestSupport.h"

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/AudioEngine.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::makeEntityId;
using essekstudio::core::projectFileName;
using essekstudio::core::projectTempFileName;
using essekstudio::core::samplesToTicks;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::loadProject;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::saveProject;
using essekstudio::engine::serializeProjectJson;

namespace {

juce::File makeProjectDirectory(const juce::String& stem)
{
    auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile(stem, ".essekstudio");
    directory.createDirectory();
    return directory;
}

void cleanupDirectory(const juce::File& directory)
{
    directory.deleteRecursively();
}

essekstudio::core::ProjectDocument makeClipDocument(const juce::File& wav,
                                                    std::int64_t startTicks,
                                                    std::int64_t offsetTicks,
                                                    std::int64_t durationTicks)
{
    essekstudio::core::ProjectDocument document;
    document.setName("Persist Mix");

    essekstudio::core::AudioAsset asset;
    asset.sourcePath = wav.getFullPathName().toStdString();
    asset.originalFileName = wav.getFileName().toStdString();
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 32;
    auto& storedAsset = document.addAsset(std::move(asset));

    essekstudio::core::AudioClip clip;
    clip.assetId = storedAsset.id;
    clip.timelineStartTicks = startTicks;
    clip.sourceOffsetTicks = offsetTicks;
    clip.durationTicks = durationTicks;
    document.addClip(clip);
    return document;
}

std::vector<float> renderFirstChannel(const essekstudio::engine::EngineSnapshot& snapshot, int count)
{
    std::vector<float> left(static_cast<std::size_t>(count), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(count), 0.0f);
    float* channels[2] = { left.data(), right.data() };
    mixPreparedClips(snapshot, 0, count, channels, 2);
    return left;
}

} // namespace

TEST_CASE("empty project json round-trips identity")
{
    essekstudio::core::ProjectDocument document;
    document.setName("Untitled");
    const auto json = serializeProjectJson(document);
    const auto parsed = parseProjectJson(json, {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.id() == document.id());
    REQUIRE(parsed.document.name() == document.name());
    REQUIRE(parsed.document.tracks().size() == 1);
    REQUIRE(parsed.document.tracks().front().id == document.tracks().front().id);
    REQUIRE(parsed.document.assets().empty());
    REQUIRE(parsed.document.firstClip() == nullptr);
}

TEST_CASE("full project json preserves ids and tick strings")
{
    constexpr std::int64_t largeTicks = 9007199254740993LL; // 2^53 + 1, not exact in IEEE-754 double
    essekstudio::core::ProjectDocument document;
    document.setName("Tick Exact");
    essekstudio::core::AudioAsset asset;
    asset.sourcePath = "C:/sounds/click.wav";
    asset.originalFileName = "click.wav";
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 48000;
    auto& storedAsset = document.addAsset(asset);
    essekstudio::core::AudioClip clip;
    clip.assetId = storedAsset.id;
    clip.timelineStartTicks = largeTicks;
    clip.sourceOffsetTicks = 0;
    clip.durationTicks = essekstudio::core::ticksPerSecond;
    auto& storedClip = document.addClip(clip);

    const auto json = serializeProjectJson(document);
    REQUIRE(json.find("\"9007199254740993\"") != std::string::npos);
    REQUIRE(json.find("\"missing\"") == std::string::npos);

    const auto parsed = parseProjectJson(json, {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.id() == document.id());
    REQUIRE(parsed.document.findAsset(storedAsset.id) != nullptr);
    REQUIRE(parsed.document.findClip(storedClip.id) != nullptr);
    REQUIRE(parsed.document.findClip(storedClip.id)->timelineStartTicks == largeTicks);
    REQUIRE(parsed.document.findClip(storedClip.id)->durationTicks == essekstudio::core::ticksPerSecond);
    REQUIRE(parsed.document.findAsset(storedAsset.id)->missing);
}

TEST_CASE("parser accepts exact integer ticks and rejects invalid documents")
{
    essekstudio::core::ProjectDocument document;
    auto& asset = document.addAsset({});
    essekstudio::core::AudioClip clip;
    clip.assetId = asset.id;
    document.addClip(clip);
    const auto& storedClip = *document.firstClip();

    const auto numericTicks = std::string("{\n")
        + "  \"schemaVersion\": 1,\n"
        + "  \"id\": \"" + document.id().value + "\",\n"
        + "  \"name\": \"Numeric\",\n"
        + "  \"assets\": [{ \"id\": \"" + asset.id.value
        + "\", \"sourcePath\": \"\", \"originalFileName\": \"\", \"sourceSampleRate\": 0, "
        + "\"sourceChannelCount\": 0, \"sourceFrameCount\": 0 }],\n"
        + "  \"tracks\": [{ \"id\": \"" + document.tracks().front().id.value
        + "\", \"name\": \"Audio 1\", \"clips\": [{"
        + "\"id\": \"" + storedClip.id.value + "\", \"assetId\": \"" + storedClip.assetId.value
        + "\", \"trackId\": \"" + storedClip.trackId.value
        + "\", \"timelineStartTicks\": 0, \"sourceOffsetTicks\": 0, \"durationTicks\": 28224000 }]}]\n"
        + "}";
    const auto parsed = parseProjectJson(numericTicks, {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.firstClip()->durationTicks == 28224000);

    REQUIRE_FALSE(parseProjectJson("{]", {}).ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": 1, \"id\": \"abc\"", {}).ok);
    REQUIRE_FALSE(parseProjectJson("{ \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": 10, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": 0, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": true, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": 1, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);

    const auto secondAsset = std::string("{ \"id\": \"") + asset.id.value
                             + "\", \"sourcePath\": \"\", \"originalFileName\": \"\" }";
    REQUIRE_FALSE(parseProjectJson(
        "{ \"schemaVersion\": 1, \"id\": \"" + document.id().value
            + "\", \"assets\": [" + secondAsset + ", " + secondAsset
            + "], \"tracks\": [{ \"id\": \"" + document.tracks().front().id.value
            + "\", \"name\": \"Audio 1\", \"clips\": [] }] }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        "{ \"schemaVersion\": 1, \"id\": \"" + document.id().value
            + "\", \"assets\": [], \"tracks\": [{ \"id\": \"" + document.tracks().front().id.value
            + "\", \"name\": \"Audio 1\", \"type\": \"midi\", \"clips\": [] }] }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        "{ \"schemaVersion\": 1, \"id\": \"" + document.id().value
            + "\", \"assets\": [{ \"id\": \"" + asset.id.value + "\" }], \"tracks\": [{ \"id\": \""
            + document.tracks().front().id.value + "\", \"clips\": [{ \"id\": \"" + storedClip.id.value
            + "\", \"assetId\": \"" + makeEntityId().value + "\", \"trackId\": \"" + storedClip.trackId.value
            + "\", \"timelineStartTicks\": \"0\", \"sourceOffsetTicks\": \"0\", \"durationTicks\": \"1\" }] }] }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        "{ \"schemaVersion\": 1, \"id\": \"" + document.id().value
            + "\", \"assets\": [{ \"id\": \"" + asset.id.value + "\" }], \"tracks\": [{ \"id\": \""
            + document.tracks().front().id.value + "\", \"clips\": [{ \"id\": \"" + storedClip.id.value
            + "\", \"assetId\": \"" + storedClip.assetId.value + "\", \"trackId\": \"" + makeEntityId().value
            + "\", \"timelineStartTicks\": \"0\", \"sourceOffsetTicks\": \"0\", \"durationTicks\": \"1\" }] }] }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        "{ \"schemaVersion\": 1, \"id\": \"" + document.id().value
            + "\", \"assets\": [{ \"id\": \"" + asset.id.value + "\" }], \"tracks\": [{ \"id\": \""
            + document.tracks().front().id.value + "\", \"clips\": [{ \"id\": \"" + storedClip.id.value
            + "\", \"assetId\": \"" + storedClip.assetId.value + "\", \"trackId\": \"" + storedClip.trackId.value
            + "\", \"timelineStartTicks\": \"-1\", \"sourceOffsetTicks\": \"0\", \"durationTicks\": \"1\" }] }] }",
        {}).ok);
}

TEST_CASE("save uses temp replace and failed temp write preserves the previous file")
{
    auto directory = makeProjectDirectory("essek-save-replace");
    essekstudio::core::ProjectDocument document;
    document.setName("First");
    const auto first = saveProject(directory.getFullPathName().toStdString(), document);
    REQUIRE(first.ok);
    const auto manifest = directory.getChildFile(projectFileName);
    REQUIRE(manifest.existsAsFile());
    REQUIRE_FALSE(directory.getChildFile(projectTempFileName).exists());
    const auto firstText = manifest.loadFileAsString();
    REQUIRE(firstText.contains("First"));

    document.setName("Second");
    const auto second = saveProject(directory.getFullPathName().toStdString(), document);
    REQUIRE(second.ok);
    REQUIRE(manifest.loadFileAsString().contains("Second"));
    REQUIRE_FALSE(directory.getChildFile(projectTempFileName).existsAsFile());

    const auto tempAsDirectory = directory.getChildFile(projectTempFileName);
    REQUIRE(tempAsDirectory.createDirectory());
    document.setName("Third");
    const auto failedTemp = saveProject(directory.getFullPathName().toStdString(), document);
    REQUIRE_FALSE(failedTemp.ok);
    REQUIRE(manifest.loadFileAsString().contains("Second"));
    REQUIRE_FALSE(manifest.loadFileAsString().contains("Third"));

    tempAsDirectory.deleteRecursively();
    manifest.deleteFile();
    REQUIRE(manifest.createDirectory());
    document.setName("Fourth");
    const auto failedReplace = saveProject(directory.getFullPathName().toStdString(), document);
    REQUIRE_FALSE(failedReplace.ok);
    REQUIRE(manifest.isDirectory());

    cleanupDirectory(directory);
}

TEST_CASE("unicode and spaces in project paths round-trip")
{
    const auto parent = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile(juce::String::fromUTF8("essek persist café"));
    parent.createDirectory();
    auto directory = parent.getChildFile("Song Name.essekstudio");
    directory.createDirectory();

    const auto wav = essekstudio::tests::writeTempWav("essek-unicode-clip", 48000.0, 1, 16,
        [](int, int frame) { return frame == 0 ? 0.25f : 0.0f; });
    auto moved = directory.getChildFile("clip.wav");
    REQUIRE(wav.moveFileTo(moved));

    auto document = makeClipDocument(moved, 0, 0, samplesToTicks(16, 48000LL));
    const auto saved = saveProject(directory.getFullPathName().toStdString(), document);
    REQUIRE(saved.ok);
    const auto json = directory.getChildFile(projectFileName).loadFileAsString();
    REQUIRE(json.contains("clip.wav"));
    REQUIRE_FALSE(json.containsIgnoreCase("missing"));

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.id() == document.id());
    REQUIRE(loaded.document.firstClip()->id == document.firstClip()->id);
    REQUIRE_FALSE(loaded.document.findAsset(document.assets().front().id)->missing);

    cleanupDirectory(directory);
    parent.deleteRecursively();
}

TEST_CASE("missing wav still loads with the same clip identity and compiles to silence")
{
    auto directory = makeProjectDirectory("essek-missing-wav");
    const auto wav = essekstudio::tests::writeTempWav("essek-will-delete", 48000.0, 1, 16,
        [](int, int frame) { return frame == 0 ? 1.0f : 0.0f; });
    auto document = makeClipDocument(wav, 0, 0, samplesToTicks(16, 48000LL));
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), document).ok);
    REQUIRE(wav.deleteFile());

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.firstClip()->id == document.firstClip()->id);
    REQUIRE(loaded.document.findAsset(document.assets().front().id)->missing);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    const auto compiled = compileSnapshot(loaded.document, prepared, 48000.0, 40);
    REQUIRE(compiled.ok);
    REQUIRE_FALSE(compiled.warning.empty());
    REQUIRE(compiled.snapshot.clips.empty());
    const auto silent = renderFirstChannel(compiled.snapshot, 8);
    REQUIRE(silent[0] == Catch::Approx(0.0f));

    cleanupDirectory(directory);
}

TEST_CASE("failed load does not replace a valid open engine document")
{
    essekstudio::core::ProjectDocument valid;
    valid.setName("Keep Me");
    essekstudio::engine::AudioEngine engine;
    engine.setProject(valid);
    const auto originalId = engine.project().id();
    const auto originalGeneration = engine.currentSnapshot()->generation;

    auto missingDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                          .getNonexistentChildFile("essek-missing-project", ".essekstudio");
    const auto failed = loadProject(missingDir.getFullPathName().toStdString());
    REQUIRE_FALSE(failed.ok);
    REQUIRE(engine.project().id() == originalId);
    REQUIRE(engine.project().name() == "Keep Me");
    REQUIRE(engine.currentSnapshot()->generation == originalGeneration);
}

TEST_CASE("openProject clears previous prepared assets and publishes a new snapshot")
{
    essekstudio::engine::AudioEngine engine;
    essekstudio::core::ProjectDocument first;
    first.setName("One");
    engine.setProject(first);
    const auto firstId = engine.project().id();
    const auto firstGeneration = engine.currentSnapshot()->generation;

    essekstudio::core::ProjectDocument second;
    second.setName("Two");
    engine.openProject(second, {});
    REQUIRE(engine.project().id() == second.id());
    REQUIRE(engine.project().id() != firstId);
    REQUIRE(engine.currentSnapshot()->generation != firstGeneration);
    REQUIRE(engine.preparedAsset(first.tracks().front().id) == nullptr);
}

TEST_CASE("save destroy load prepare compile mix matches the original")
{
    constexpr std::int64_t rate = 48000;
    const auto wav = essekstudio::tests::writeTempWav("essek-roundtrip-mix", 48000.0, 1, 32,
        [](int, int frame) { return static_cast<float>(frame + 1) / 100.0f; });
    auto document = makeClipDocument(wav,
                                     samplesToTicks(3, rate),
                                     samplesToTicks(2, rate),
                                     samplesToTicks(8, rate));

    auto decoded = decodeWavFile(wav.getFullPathName().toStdString(), document.assets().front().id);
    REQUIRE(decoded.ok);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(decoded.asset.assetId.value, decoded.asset);
    const auto original = compileSnapshot(document, prepared, 48000.0, 41);
    REQUIRE(original.ok);
    const auto originalMix = renderFirstChannel(original.snapshot, 16);

    auto directory = makeProjectDirectory("essek-mix-roundtrip");
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), document).ok);

    document = essekstudio::core::ProjectDocument();
    REQUIRE(document.name() == "Untitled");

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.firstClip()->timelineStartTicks == samplesToTicks(3, rate));
    REQUIRE(loaded.document.firstClip()->sourceOffsetTicks == samplesToTicks(2, rate));
    REQUIRE(loaded.document.firstClip()->durationTicks == samplesToTicks(8, rate));

    auto redecoded = decodeWavFile(
        essekstudio::engine::resolveAssetPath(directory.getFullPathName().toStdString(),
                                              loaded.document.assets().front().sourcePath),
        loaded.document.assets().front().id);
    REQUIRE(redecoded.ok);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> reloaded;
    reloaded.emplace(redecoded.asset.assetId.value, redecoded.asset);
    const auto restored = compileSnapshot(loaded.document, reloaded, 48000.0, 42);
    REQUIRE(restored.ok);
    const auto restoredMix = renderFirstChannel(restored.snapshot, 16);
    REQUIRE(restoredMix.size() == originalMix.size());
    for (std::size_t i = 0; i < originalMix.size(); ++i)
        REQUIRE(restoredMix[i] == Catch::Approx(originalMix[i]).margin(1.0e-6f));

    wav.deleteFile();
    cleanupDirectory(directory);
}

#include "WavTestSupport.h"

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#ifdef _MSC_VER
#include <malloc.h>
#endif

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::defaultMilliBpm;
using essekstudio::core::defaultMilliPercent;
using essekstudio::core::makeEntityId;
using essekstudio::core::ProjectDocument;
using essekstudio::core::sampleForPatternStep;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::loadProject;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerEngine;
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

struct PreparedFixture
{
    juce::File file;
    ProjectDocument document;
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
    asset.sourcePath = fixture.file.getFullPathName().toStdString();
    asset.originalFileName = fixture.file.getFileName().toStdString();
    asset.sourceSampleRate = sampleRate;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

PatternCompileInput songInput(const ProjectDocument& document)
{
    PatternCompileInput input;
    input.milliBpm = document.tempo().milliBpm();
    input.milliPercent = document.swing().milliPercent();
    input.mode = PlaybackMode::Song;
    return input;
}

PatternCompileInput patternInput(const ProjectDocument& document)
{
    PatternCompileInput input;
    input.pattern = document.selectedPattern();
    input.milliBpm = document.tempo().milliBpm();
    input.milliPercent = document.swing().milliPercent();
    input.mode = PlaybackMode::Pattern;
    return input;
}

EngineSnapshot compileSong(PreparedFixture& fixture)
{
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1, {}, songInput(fixture.document));
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

EngineSnapshot compileSongAt(PreparedFixture& fixture, double sampleRate, std::uint64_t generation = 1)
{
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, sampleRate, generation, {}, songInput(fixture.document));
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

std::string schema3Minimal(const std::string& id, const std::string& trackId, const std::string& patternId)
{
    return std::string("{\n")
        + "  \"schemaVersion\": 3,\n"
        + "  \"id\": \"" + id + "\",\n"
        + "  \"name\": \"Legacy3\",\n"
        + "  \"assets\": [],\n"
        + "  \"tracks\": [{ \"id\": \"" + trackId + "\", \"name\": \"Audio 1\", \"clips\": [] }],\n"
        + "  \"sequencer\": {\n"
        + "    \"tempoMilliBpm\": 123456,\n"
        + "    \"swingMilliPercent\": 66667,\n"
        + "    \"selectedPatternId\": \"" + patternId + "\",\n"
        + "    \"patterns\": [{ \"id\": \"" + patternId + "\", \"name\": \"Groove\", \"stepCount\": 16, \"channels\": [] }]\n"
        + "  }\n"
        + "}";
}

} // namespace

TEST_CASE("pattern clip add move resize remove and duplicate placements")
{
    ProjectDocument document;
    const auto patternId = document.selectedPatternId();
    REQUIRE(document.addPatternClip(makeEntityId(), 0, 16).empty());
    REQUIRE(document.patternClips().empty());

    const auto clipId = document.addPatternClip(patternId, 16, 32);
    REQUIRE_FALSE(clipId.empty());
    REQUIRE(document.patternClips().size() == 1);
    REQUIRE(document.patternClips().front().patternId == patternId);
    REQUIRE(document.patternClips().front().startStep == 16);
    REQUIRE(document.patternClips().front().lengthSteps == 32);

    REQUIRE(document.movePatternClip(clipId, 48));
    REQUIRE(document.findPatternClip(clipId)->startStep == 48);
    REQUIRE(document.findPatternClip(clipId)->lengthSteps == 32);
    REQUIRE(document.findPatternClip(clipId)->patternId == patternId);
    REQUIRE_FALSE(document.movePatternClip(clipId, -1));
    REQUIRE(document.findPatternClip(clipId)->startStep == 48);

    REQUIRE(document.resizePatternClip(clipId, 8));
    REQUIRE(document.findPatternClip(clipId)->lengthSteps == 8);
    REQUIRE(document.findPatternClip(clipId)->startStep == 48);
    REQUIRE_FALSE(document.resizePatternClip(clipId, 0));
    REQUIRE(document.findPatternClip(clipId)->lengthSteps == 8);

    const auto second = document.addPatternClip(patternId, 0, 16);
    REQUIRE_FALSE(second.empty());
    REQUIRE(second != clipId);
    REQUIRE(document.patternClips().size() == 2);
    REQUIRE(document.removePatternClip(clipId));
    REQUIRE(document.patternClips().size() == 1);
    REQUIRE(document.findPattern(patternId) != nullptr);
    REQUIRE(document.patternClips().front().id == second);
}

TEST_CASE("pattern clips follow PatternId references and block deletion")
{
    ProjectDocument document;
    const auto original = document.selectedPatternId();
    REQUIRE(document.renamePattern(original, "Kick"));
    const auto clipId = document.addPatternClip(original, 0, 16);
    REQUIRE_FALSE(clipId.empty());
    REQUIRE(document.renamePattern(original, "Kick Lane"));
    REQUIRE(document.findPatternClip(clipId)->patternId == original);
    REQUIRE(document.findPattern(document.findPatternClip(clipId)->patternId)->name() == "Kick Lane");

    auto* pattern = document.selectedPattern();
    const auto channel = pattern->addChannel(makeEntityId());
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE(document.patternHasPlaylistClips(original));
    REQUIRE_FALSE(document.removePattern(original));
    REQUIRE(document.patterns().size() == 1);

    const auto copyId = document.duplicatePattern(original);
    REQUIRE(document.patternClips().size() == 1);
    REQUIRE(document.patternClips().front().patternId == original);
    REQUIRE(document.patternClips().front().patternId != copyId);

    REQUIRE(document.removePatternClip(clipId));
    REQUIRE_FALSE(document.patternHasPlaylistClips(original));
    REQUIRE(document.removePattern(original));
    REQUIRE(document.selectedPatternId() == copyId);
}

TEST_CASE("schema 4 round-trips playlist clip identity order and placement")
{
    ProjectDocument document;
    const auto firstPattern = document.selectedPatternId();
    const auto secondPattern = document.createPattern();
    const auto a = document.addPatternClip(firstPattern, 0, 16);
    const auto b = document.addPatternClip(secondPattern, 8, 24);
    const auto c = document.addPatternClip(firstPattern, 32, 48);
    REQUIRE(document.selectPattern(secondPattern));
    REQUIRE(document.setMilliBpm(123456));
    REQUIRE(document.setMilliPercent(66667));

    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.patternClips().size() == 3);
    REQUIRE(parsed.document.patternClips()[0].id == a);
    REQUIRE(parsed.document.patternClips()[1].id == b);
    REQUIRE(parsed.document.patternClips()[2].id == c);
    REQUIRE(parsed.document.patternClips()[0].patternId == firstPattern);
    REQUIRE(parsed.document.patternClips()[1].patternId == secondPattern);
    REQUIRE(parsed.document.patternClips()[1].startStep == 8);
    REQUIRE(parsed.document.patternClips()[2].lengthSteps == 48);
    REQUIRE(parsed.document.selectedPatternId() == secondPattern);
    REQUIRE(parsed.document.tempo().milliBpm() == 123456);
}

TEST_CASE("schema 3 loads empty playlist without rewriting the file")
{
    ProjectDocument seed;
    const auto json = schema3Minimal(seed.id().value, seed.tracks().front().id.value, seed.patterns().front().id().value);
    auto directory = makeProjectDirectory("essek-schema3-norewrite");
    REQUIRE(directory.getChildFile("project.json").replaceWithText(json));
    const auto original = directory.getChildFile("project.json").loadFileAsString();

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.name() == "Legacy3");
    REQUIRE(loaded.document.patterns().front().name() == "Groove");
    REQUIRE(loaded.document.tempo().milliBpm() == 123456);
    REQUIRE(loaded.document.swing().milliPercent() == 66667);
    REQUIRE(loaded.document.patternClips().empty());
    REQUIRE(loaded.document.pianoRollSequences().size() == 1);
    REQUIRE(loaded.document.pianoRollSequences().front().name() == "Piano Roll 1");
    REQUIRE(directory.getChildFile("project.json").loadFileAsString() == original);

    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    const auto saved = directory.getChildFile("project.json").loadFileAsString();
    REQUIRE(saved.contains("\"schemaVersion\": 10"));
    REQUIRE(saved.contains("\"playlist\""));
    REQUIRE(saved.contains("\"pianoRoll\""));
    const auto reloaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(reloaded.ok);
    REQUIRE(reloaded.document.patternClips().empty());
    REQUIRE(reloaded.document.tempo().milliBpm() == 123456);
    directory.deleteRecursively();
}

TEST_CASE("malformed schema 4 playlist data is rejected")
{
    ProjectDocument document;
    const auto trackId = document.tracks().front().id.value;
    const auto projectId = document.id().value;
    const auto patternId = document.patterns().front().id().value;
    const auto header = std::string("{ \"schemaVersion\": 4, \"id\": \"") + projectId
                        + "\", \"assets\": [], \"tracks\": [{ \"id\": \"" + trackId
                        + "\", \"name\": \"Audio 1\", \"clips\": [] }], \"sequencer\": { \"tempoMilliBpm\": 120000, "
                          "\"swingMilliPercent\": 50000, \"selectedPatternId\": \""
                        + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
                        + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, ";

    REQUIRE_FALSE(parseProjectJson(header + "\"name\": \"X\" }", {}).ok);

    const auto clipId = makeEntityId().value;
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"" + clipId
            + "\", \"patternId\": \"ffffffffffffffffffffffffffffffff\", \"startStep\": 0, \"lengthSteps\": 16 }] } }",
        {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"" + clipId
            + "\", \"patternId\": \"" + patternId + "\", \"startStep\": -1, \"lengthSteps\": 16 }] } }",
        {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"" + clipId
            + "\", \"patternId\": \"" + patternId + "\", \"startStep\": 0, \"lengthSteps\": 0 }] } }",
        {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"\", \"patternId\": \"" + patternId
            + "\", \"startStep\": 0, \"lengthSteps\": 16 }] } }",
        {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"" + clipId
            + "\", \"patternId\": \"" + patternId + "\", \"startStep\": 0, \"lengthSteps\": 16 }, { \"id\": \""
            + clipId + "\", \"patternId\": \"" + patternId + "\", \"startStep\": 16, \"lengthSteps\": 16 }] } }",
        {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"" + clipId
            + "\", \"patternId\": \"" + patternId + "\", \"startStep\": true, \"lengthSteps\": 16 }] } }",
        {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"" + clipId
            + "\", \"patternId\": \"" + patternId + "\", \"startStep\": 0, \"lengthSteps\": -4 }] } }",
        {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"playlist\": { \"patternClips\": [{ \"id\": \"" + clipId
            + "\", \"patternId\": \"" + patternId
            + "\", \"startStep\": 9223372036854775807, \"lengthSteps\": 1 }] } }",
        {}).ok);

    std::string tooMany = header + "\"playlist\": { \"patternClips\": [";
    for (int i = 0; i <= essekstudio::core::maxPatternClips; ++i)
    {
        if (i > 0)
            tooMany += ",";
        tooMany += "{ \"id\": \"" + makeEntityId().value + "\", \"patternId\": \"" + patternId
                   + "\", \"startStep\": 0, \"lengthSteps\": 16 }";
    }
    tooMany += "] } }";
    REQUIRE_FALSE(parseProjectJson(tooMany, {}).ok);
}

TEST_CASE("song arrangement hits absolute song steps and excludes clip end")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-basic");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 16, 32).empty());

    const auto snapshot = compileSong(fixture);
    REQUIRE(snapshot.preparedPattern.stepCount == 0);
    REQUIRE(snapshot.arrangement.clips.size() == 1);
    const auto first = sampleForPatternStep(16, 48000, defaultMilliBpm);
    const auto second = sampleForPatternStep(32, 48000, defaultMilliBpm);
    const auto excluded = sampleForPatternStep(48, 48000, defaultMilliBpm);
    auto mixed = renderRealtime(snapshot, 0, excluded + 4, 64);
    REQUIRE(mixed.left[static_cast<std::size_t>(first)] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(mixed.left[static_cast<std::size_t>(second)] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(mixed.left[static_cast<std::size_t>(excluded)] == Catch::Approx(0.0f).margin(0.001f));
    fixture.file.deleteFile();
}

TEST_CASE("partial pattern repeats stop at clip end")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-partial");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE(pattern->setStep(channel, 4, true));
    REQUIRE(pattern->setStep(channel, 8, true));
    REQUIRE(pattern->setStep(channel, 12, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 20).empty());

    const auto snapshot = compileSong(fixture);
    auto mixed = renderRealtime(snapshot, 0, sampleForPatternStep(24, 48000, defaultMilliBpm), 64);
    for (int step : { 0, 4, 8, 12, 16 })
    {
        const auto sample = sampleForPatternStep(step, 48000, defaultMilliBpm);
        REQUIRE(mixed.left[static_cast<std::size_t>(sample)] == Catch::Approx(0.1f).margin(0.002f));
    }
    const auto excluded = sampleForPatternStep(20, 48000, defaultMilliBpm);
    REQUIRE(mixed.left[static_cast<std::size_t>(excluded)] == Catch::Approx(0.0f).margin(0.001f));
    fixture.file.deleteFile();
}

TEST_CASE("arrangement swing uses global song ordinal not clip-local phase")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-swing");
    REQUIRE(fixture.document.setMilliPercent(60000));
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 15, 1).empty());
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 16, 1).empty());

    const auto snapshot = compileSong(fixture);
    const auto odd = sampleForPatternStep(15, 48000, defaultMilliBpm, 60000);
    const auto even = sampleForPatternStep(16, 48000, defaultMilliBpm, 60000);
    REQUIRE(odd != sampleForPatternStep(15, 48000, defaultMilliBpm));
    REQUIRE(even == sampleForPatternStep(16, 48000, defaultMilliBpm));
    auto mixed = renderRealtime(snapshot, 0, even + 4, 17);
    REQUIRE(mixed.left[static_cast<std::size_t>(odd)] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(mixed.left[static_cast<std::size_t>(even)] == Catch::Approx(0.1f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("odd-length patterns repeat content while swing follows global ordinals")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-odd");
    REQUIRE(fixture.document.setMilliPercent(60000));
    auto* pattern = fixture.document.selectedPattern();
    REQUIRE(pattern->setStepCount(15));
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 45).empty());

    const auto snapshot = compileSong(fixture);
    auto mixed = renderRealtime(snapshot, 0, sampleForPatternStep(46, 48000, defaultMilliBpm, 60000) + 4, 64);
    for (int cycle = 0; cycle < 3; ++cycle)
    {
        const auto songStep = static_cast<std::int64_t>(cycle) * 15;
        const auto sample = sampleForPatternStep(songStep, 48000, defaultMilliBpm, 60000);
        REQUIRE(mixed.left[static_cast<std::size_t>(sample)] == Catch::Approx(0.1f).margin(0.002f));
    }
    fixture.file.deleteFile();
}

TEST_CASE("overlapping clips sum and are not deduplicated")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-overlap");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE(pattern->setStepVelocity(channel, 0, 64));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());

    const auto snapshot = compileSong(fixture);
    REQUIRE(snapshot.arrangement.clips.size() == 2);
    REQUIRE(snapshot.arrangement.patterns.size() == 1);
    auto mixed = renderRealtime(snapshot, 0, 8, 1);
    const auto expected = 0.1f * (64.0f / 127.0f) * 2.0f;
    REQUIRE(mixed.left[0] == Catch::Approx(expected).margin(0.004f));
    fixture.file.deleteFile();
}

TEST_CASE("clip end keeps sounding tails and stops future triggers")
{
    auto fixture = makeLevelAsset(20000, 0.1f, "essek-3f-tail");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 1).empty());

    const auto snapshot = compileSong(fixture);
    SamplerEngine sampler;
    std::vector<float> left(16, 0.0f);
    std::vector<float> right(16, 0.0f);
    mixGraph(snapshot, sampler, 0, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(sampler.activeVoiceCount() == 1);

    const auto afterClip = sampleForPatternStep(1, 48000, defaultMilliBpm);
    mixGraph(snapshot, sampler, 16, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    mixGraph(snapshot, sampler, afterClip, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(sampler.activeVoiceCount() == 1);
    fixture.file.deleteFile();
}

TEST_CASE("pattern mode loops the selected pattern and ignores playlist clips")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-mode");
    auto* patternA = fixture.document.selectedPattern();
    const auto patternAId = patternA->id();
    const auto chA = patternA->addChannel(fixture.assetId);
    REQUIRE(patternA->setStep(chA, 0, true));
    const auto patternB = fixture.document.createPattern();
    auto* b = fixture.document.findPattern(patternB);
    const auto chB = b->addChannel(fixture.assetId);
    REQUIRE(b->setStep(chB, 1, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(patternB, 0, 32).empty());
    REQUIRE(fixture.document.selectPattern(patternAId));

    auto patternSnap = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1, {}, patternInput(fixture.document));
    REQUIRE(patternSnap.ok);
    REQUIRE(patternSnap.snapshot.arrangement.clips.empty());
    auto patternMix = renderRealtime(patternSnap.snapshot, 0, 8000, 64);
    REQUIRE(patternMix.left[0] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(patternMix.left[6000] == Catch::Approx(0.0f).margin(0.001f));

    auto songSnap = compileSong(fixture);
    REQUIRE(songSnap.preparedPattern.stepCount == 0);
    auto songMix = renderRealtime(songSnap, 0, 8000, 64);
    REQUIRE(songMix.left[0] == Catch::Approx(0.0f).margin(0.001f));
    REQUIRE(songMix.left[6000] == Catch::Approx(0.1f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("live arrangement add does not reconstruct past events")
{
    auto fixture = makeLevelAsset(12000, 0.1f, "essek-3f-live-add");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    auto empty = compileSong(fixture);
    SamplerEngine sampler;
    std::vector<float> left(4000, 0.0f);
    std::vector<float> right(4000, 0.0f);
    mixGraph(empty, sampler, 0, 4000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(0.001f));

    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    auto added = compileSongAt(fixture, 48000.0, 2);
    mixGraph(added, sampler, 4000, 4000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(0.001f));
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("live arrangement remove keeps sounding voices and stops future triggers")
{
    auto fixture = makeLevelAsset(20000, 0.1f, "essek-3f-live-del");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE(pattern->setStep(channel, 1, true));
    const auto clipId = fixture.document.addPatternClip(pattern->id(), 0, 32);
    auto original = compileSongAt(fixture, 48000.0, 1);
    SamplerEngine sampler;
    std::vector<float> left(16, 0.0f);
    std::vector<float> right(16, 0.0f);
    mixGraph(original, sampler, 0, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));

    REQUIRE(fixture.document.removePatternClip(clipId));
    auto removed = compileSongAt(fixture, 48000.0, 2);
    mixGraph(removed, sampler, 16, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    mixGraph(removed, sampler, 6000, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(0.001f));
    fixture.file.deleteFile();
}

TEST_CASE("seek reconstructs arrangement tails and live edits do not")
{
    auto fixture = makeLevelAsset(8000, 0.1f, "essek-3f-seek");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    auto snapshot = compileSongAt(fixture, 48000.0, 1);

    SamplerEngine seeker;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(snapshot, seeker, 100, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));

    SamplerEngine live;
    mixGraph(snapshot, live, 0, 64, left.data(), right.data());
    auto editedDoc = fixture.document;
    REQUIRE(editedDoc.selectedPattern()->setStepVelocity(channel, 0, 40));
    fixture.document = editedDoc;
    auto edited = compileSongAt(fixture, 48000.0, 2);
    mixGraph(edited, live, 64, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("save and reload reproduce song arrangement audio")
{
    auto kick = makeLevelAsset(8, 0.1f, "essek-3f-round-a");
    auto snare = makeLevelAsset(8, 0.1f, "essek-3f-round-b");
    kick.document.addAsset(*snare.document.findAsset(snare.assetId));
    kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);
    auto* first = kick.document.selectedPattern();
    const auto firstId = first->id();
    const auto ch0 = first->addChannel(kick.assetId);
    REQUIRE(first->setStep(ch0, 0, true));
    const auto secondId = kick.document.createPattern();
    auto* second = kick.document.selectedPattern();
    const auto ch1 = second->addChannel(snare.assetId);
    REQUIRE(second->setStep(ch1, 1, true));
    REQUIRE(second->setStepVelocity(ch1, 1, 80));
    REQUIRE_FALSE(kick.document.addPatternClip(firstId, 0, 16).empty());
    REQUIRE_FALSE(kick.document.addPatternClip(secondId, 8, 24).empty());
    REQUIRE(kick.document.setMilliBpm(123456));
    REQUIRE(kick.document.setMilliPercent(66667));

    const auto before = compileSongAt(kick, 48000.0);
    const auto frames = sampleForPatternStep(40, 48000, 123456, 66667) + 16;
    const auto originalMix = renderRealtime(before, 0, frames, 64);

    auto directory = makeProjectDirectory("essek-3f-audio-round");
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), kick.document).ok);
    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    kick.document = loaded.document;
    const auto restored = compileSongAt(kick, 48000.0);
    const auto restoredMix = renderRealtime(restored, 0, frames, 64);
    requireEqual(originalMix.left, restoredMix.left, 0.002f);
    directory.deleteRecursively();
    kick.file.deleteFile();
    snare.file.deleteFile();
}

TEST_CASE("song arrangement is block-size invariant and matches offline rendering")
{
    const double rates[] = { 48000.0, 44100.0 };
    for (double rate : rates)
    {
        auto kick = makeLevelAsset(12, 0.1f, "essek-3f-eq-a", rate);
        auto snare = makeLevelAsset(8, 0.1f, "essek-3f-eq-b", rate);
        kick.document.addAsset(*snare.document.findAsset(snare.assetId));
        kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);
        auto* first = kick.document.selectedPattern();
        const auto firstId = first->id();
        const auto ch0 = first->addChannel(kick.assetId);
        REQUIRE(first->setStep(ch0, 0, true));
        REQUIRE(first->setStep(ch0, 1, true));
        REQUIRE(first->setStepVelocity(ch0, 1, 64));
        const auto secondId = kick.document.createPattern();
        auto* second = kick.document.selectedPattern();
        REQUIRE(second->setStepCount(15));
        const auto ch1 = second->addChannel(snare.assetId);
        REQUIRE(second->setStep(ch1, 0, true));
        REQUIRE_FALSE(kick.document.addPatternClip(firstId, 0, 20).empty());
        REQUIRE_FALSE(kick.document.addPatternClip(secondId, 8, 32).empty());
        REQUIRE(kick.document.setMilliBpm(123456));
        REQUIRE(kick.document.setMilliPercent(66667));

        auto compiled = compileSongAt(kick, rate);
        const auto frames = sampleForPatternStep(40, static_cast<std::int64_t>(rate), 123456, 66667) + 16;
        const int blocks[] = { 1, 17, 33, 64, 128, 256, 512 };
        OfflineRenderBuffers firstMix;
        bool haveFirst = false;
        for (int block : blocks)
        {
            const auto realtime = renderRealtime(compiled, 0, frames, block);
            OfflineRenderBuffers offline;
            REQUIRE(renderOfflineToBuffers(compiled, 0, frames, block, offline).ok);
            requireEqual(realtime.left, offline.left);
            if (!haveFirst)
            {
                firstMix = realtime;
                haveFirst = true;
            }
            else
            {
                requireEqual(firstMix.left, realtime.left);
            }
        }
        kick.file.deleteFile();
        snare.file.deleteFile();
    }
}

TEST_CASE("live arrangement move and resize do not fire past events")
{
    auto fixture = makeLevelAsset(12000, 0.1f, "essek-3f-live-move");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE(pattern->setStep(channel, 1, true));
    const auto clipId = fixture.document.addPatternClip(pattern->id(), 16, 16);
    auto original = compileSongAt(fixture, 48000.0, 1);
    SamplerEngine sampler;
    std::vector<float> left(4000, 0.0f);
    std::vector<float> right(4000, 0.0f);
    mixGraph(original, sampler, 0, 4000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(0.001f));

    REQUIRE(fixture.document.movePatternClip(clipId, 0));
    auto moved = compileSongAt(fixture, 48000.0, 2);
    mixGraph(moved, sampler, 4000, 4000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(0.001f));
    REQUIRE(left[2000] == Catch::Approx(0.1f).margin(0.002f));

    REQUIRE(fixture.document.resizePatternClip(clipId, 1));
    auto resized = compileSongAt(fixture, 48000.0, 3);
    mixGraph(resized, sampler, 8000, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    mixGraph(resized, sampler, 8008, 3993, left.data(), right.data());
    REQUIRE(left[3992] == Catch::Approx(0.1f).margin(0.004f));
    fixture.file.deleteFile();
}

TEST_CASE("pattern edits apply to every referencing clip after republication")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-edit");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 16, 16).empty());
    auto before = compileSong(fixture);
    auto mixed = renderRealtime(before, 0, 8, 8);
    REQUIRE(mixed.left[0] == Catch::Approx(0.1f).margin(0.002f));

    REQUIRE(pattern->setStep(channel, 0, false));
    REQUIRE(pattern->setStep(channel, 1, true));
    auto after = compileSongAt(fixture, 48000.0, 2);
    const auto secondHit = sampleForPatternStep(17, 48000, defaultMilliBpm);
    mixed = renderRealtime(after, 0, secondHit + 4, 64);
    REQUIRE(mixed.left[0] == Catch::Approx(0.0f).margin(0.001f));
    REQUIRE(mixed.left[6000] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(mixed.left[static_cast<std::size_t>(secondHit)] == Catch::Approx(0.1f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("song-mode offline wav export renders arranged pattern clips")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3f-wav");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());

    auto directory = makeProjectDirectory("essek-3f-export");
    const auto dest = directory.getChildFile("song.wav");
    essekstudio::engine::OfflineRenderConfig config;
    config.startTicks = 0;
    config.endTicks = essekstudio::core::arrangementEndTicks(fixture.document);
    config.sampleRate = 48000.0;
    config.milliBpm = fixture.document.tempo().milliBpm();
    config.milliPercent = fixture.document.swing().milliPercent();
    config.mode = PlaybackMode::Song;
    REQUIRE(config.endTicks > 0);
    const auto exported = exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    REQUIRE(exported.frameCount > 0);
    directory.deleteRecursively();
    fixture.file.deleteFile();
}

TEST_CASE("song arrangement mix path does not grow the CRT heap")
{
    auto fixture = makeLevelAsset(8, 0.1f, "essek-3f-heap");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE(pattern->setStep(channel, 1, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 64).empty());
    const auto snapshot = compileSong(fixture);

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

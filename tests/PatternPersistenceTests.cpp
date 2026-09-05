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

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::defaultMilliBpm;
using essekstudio::core::defaultMilliPercent;
using essekstudio::core::makeEntityId;
using essekstudio::core::Pattern;
using essekstudio::core::ProjectDocument;
using essekstudio::core::sampleForPatternStep;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::loadProject;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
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

EngineSnapshot compileSelected(PreparedFixture& fixture)
{
    PatternCompileInput input;
    input.pattern = fixture.document.selectedPattern();
    input.milliBpm = fixture.document.tempo().milliBpm();
    input.milliPercent = fixture.document.swing().milliPercent();
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1, {}, input);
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

std::string schema2Minimal(const std::string& id, const std::string& trackId)
{
    return std::string("{\n")
        + "  \"schemaVersion\": 2,\n"
        + "  \"id\": \"" + id + "\",\n"
        + "  \"name\": \"Legacy2\",\n"
        + "  \"assets\": [],\n"
        + "  \"tracks\": [{ \"id\": \"" + trackId + "\", \"name\": \"Audio 1\", \"type\": \"audio\", \"clips\": [] }]\n"
        + "}";
}

} // namespace

TEST_CASE("new project has schema 8 default sequencer playlist piano roll and mixer")
{
    ProjectDocument document;
    REQUIRE(document.patterns().size() == 1);
    REQUIRE(document.patterns().front().name() == "Pattern 1");
    REQUIRE(document.patterns().front().stepCount() == 16);
    REQUIRE(document.patterns().front().channels().empty());
    REQUIRE(document.tempo().milliBpm() == defaultMilliBpm);
    REQUIRE(document.swing().milliPercent() == defaultMilliPercent);
    REQUIRE(document.selectedPatternId() == document.patterns().front().id());
    REQUIRE(document.pianoRollSequences().size() == 1);
    REQUIRE(document.pianoRollSequences().front().name() == "Piano Roll 1");
    REQUIRE(document.pianoRollSequences().front().rootPitch() == 60);
    REQUIRE(document.pianoRollSequences().front().notes().empty());
    REQUIRE(document.selectedPianoRollSequenceId() == document.pianoRollSequences().front().id());
    const auto json = serializeProjectJson(document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(json.find("\"sequencer\"") != std::string::npos);
    REQUIRE(json.find("\"playlist\"") != std::string::npos);
    REQUIRE(json.find("\"pianoRoll\"") != std::string::npos);
    REQUIRE(json.find("\"pianoRollClips\"") != std::string::npos);
    REQUIRE(json.find("\"mixer\"") != std::string::npos);
    REQUIRE(document.patternClips().empty());
    REQUIRE(document.pianoRollClips().empty());
}

TEST_CASE("schema 3 round-trips pattern identity name steps channels and velocities")
{
    ProjectDocument document;
    REQUIRE(document.renamePattern(document.selectedPatternId(), "Groove"));
    auto* pattern = document.selectedPattern();
    REQUIRE(pattern != nullptr);
    REQUIRE(pattern->setStepCount(32));
    const auto assetId = makeEntityId();
    essekstudio::core::AudioAsset asset;
    asset.id = assetId;
    document.addAsset(asset);
    const auto channelId = pattern->addChannel(assetId);
    REQUIRE(pattern->setStep(channelId, 0, true));
    REQUIRE(pattern->setStep(channelId, 7, true));
    REQUIRE(pattern->setStepVelocity(channelId, 7, 64));
    const auto patternId = pattern->id();

    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.selectedPatternId() == patternId);
    const auto* loaded = parsed.document.findPattern(patternId);
    REQUIRE(loaded != nullptr);
    REQUIRE(loaded->name() == "Groove");
    REQUIRE(loaded->stepCount() == 32);
    REQUIRE(loaded->channels().size() == 1);
    REQUIRE(loaded->channels().front().id == channelId);
    REQUIRE(loaded->channels().front().assetId == assetId);
    REQUIRE(loaded->isStepActive(channelId, 0));
    REQUIRE(loaded->isStepActive(channelId, 7));
    REQUIRE(loaded->stepVelocity(channelId, 7) == 64);
    REQUIRE(loaded->stepVelocity(channelId, 1) == 127);
}

TEST_CASE("multiple patterns persist order selection tempo and swing")
{
    ProjectDocument document;
    const auto first = document.selectedPatternId();
    const auto second = document.createPattern();
    const auto third = document.createPattern();
    REQUIRE(document.patterns().size() == 3);
    REQUIRE(document.patterns()[0].id() == first);
    REQUIRE(document.patterns()[1].id() == second);
    REQUIRE(document.patterns()[2].id() == third);
    REQUIRE(document.selectPattern(second));
    REQUIRE(document.setMilliBpm(123456));
    REQUIRE(document.setMilliPercent(66667));

    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.patterns().size() == 3);
    REQUIRE(parsed.document.patterns()[0].id() == first);
    REQUIRE(parsed.document.patterns()[1].id() == second);
    REQUIRE(parsed.document.patterns()[2].id() == third);
    REQUIRE(parsed.document.selectedPatternId() == second);
    REQUIRE(parsed.document.tempo().milliBpm() == 123456);
    REQUIRE(parsed.document.swing().milliPercent() == 66667);
}

TEST_CASE("schema 2 loads default sequencer without rewriting the file")
{
    ProjectDocument seed;
    const auto json = schema2Minimal(seed.id().value, seed.tracks().front().id.value);
    auto directory = makeProjectDirectory("essek-schema2-norewrite");
    REQUIRE(directory.getChildFile("project.json").replaceWithText(json));
    const auto original = directory.getChildFile("project.json").loadFileAsString();

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.name() == "Legacy2");
    REQUIRE(loaded.document.patterns().size() == 1);
    REQUIRE(loaded.document.patterns().front().name() == "Pattern 1");
    REQUIRE(loaded.document.patterns().front().stepCount() == 16);
    REQUIRE(loaded.document.patterns().front().channels().empty());
    REQUIRE(loaded.document.tempo().milliBpm() == defaultMilliBpm);
    REQUIRE(loaded.document.swing().milliPercent() == defaultMilliPercent);
    REQUIRE_FALSE(loaded.document.selectedPatternId().empty());
    REQUIRE(loaded.document.patternClips().empty());
    REQUIRE(loaded.document.pianoRollSequences().size() == 1);
    REQUIRE(loaded.document.pianoRollSequences().front().name() == "Piano Roll 1");
    REQUIRE(loaded.document.pianoRollSequences().front().rootPitch() == 60);
    REQUIRE(loaded.document.pianoRollSequences().front().notes().empty());
    REQUIRE_FALSE(loaded.document.selectedPianoRollSequenceId().empty());
    REQUIRE(directory.getChildFile("project.json").loadFileAsString() == original);

    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    const auto saved = directory.getChildFile("project.json").loadFileAsString();
    REQUIRE(saved.contains("\"schemaVersion\": 10"));
    REQUIRE(saved.contains("\"sequencer\""));
    REQUIRE(saved.contains("\"playlist\""));
    REQUIRE(saved.contains("\"pianoRoll\""));
    const auto reloaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(reloaded.ok);
    REQUIRE(reloaded.document.patterns().size() == 1);
    REQUIRE(reloaded.document.selectedPatternId() == loaded.document.selectedPatternId());
    directory.deleteRecursively();
}

TEST_CASE("pattern create rename duplicate and delete follow documented policies")
{
    ProjectDocument document;
    const auto first = document.selectedPatternId();
    REQUIRE(document.renamePattern(first, "Kick"));
    const auto second = document.createPattern();
    REQUIRE_FALSE(second.empty());
    REQUIRE(document.patterns().back().name() == "Pattern 1");
    REQUIRE(document.selectedPatternId() == second);
    REQUIRE_FALSE(document.renamePattern(second, "   "));
    REQUIRE(document.patterns().back().name() == "Pattern 1");
    REQUIRE(document.renamePattern(second, "Snare"));
    REQUIRE(document.findPattern(second)->name() == "Snare");
    REQUIRE(second == document.findPattern(second)->id());

    REQUIRE(document.selectPattern(first));
    auto* kick = document.selectedPattern();
    const auto assetId = makeEntityId();
    const auto channelId = kick->addChannel(assetId);
    REQUIRE(kick->setStep(channelId, 0, true));
    REQUIRE(kick->setStepVelocity(channelId, 0, 40));
    const auto copyId = document.duplicatePattern(first);
    REQUIRE_FALSE(copyId.empty());
    REQUIRE(copyId != first);
    auto* copy = document.findPattern(copyId);
    const auto* original = document.findPattern(first);
    REQUIRE(copy != nullptr);
    REQUIRE(original != nullptr);
    REQUIRE(copy->name() == "Kick Copy");
    REQUIRE(copy->stepCount() == original->stepCount());
    REQUIRE(copy->channels().size() == 1);
    REQUIRE(copy->channels().front().id != channelId);
    REQUIRE(copy->channels().front().assetId == assetId);
    REQUIRE(copy->isStepActive(copy->channels().front().id, 0));
    REQUIRE(copy->stepVelocity(copy->channels().front().id, 0) == 40);
    REQUIRE(copy->setStepVelocity(copy->channels().front().id, 0, 90));
    REQUIRE(document.findPattern(first)->stepVelocity(channelId, 0) == 40);

    const auto third = document.createPattern();
    REQUIRE(document.selectPattern(copyId));
    REQUIRE(document.removePattern(third));
    REQUIRE(document.selectedPatternId() == copyId);
    REQUIRE(document.selectPattern(copyId));
    const auto copyIndex = document.indexOfPattern(copyId);
    REQUIRE(copyIndex == static_cast<int>(document.patterns().size()) - 1);
    REQUIRE(document.removePattern(copyId));
    REQUIRE(document.selectedPatternId() == document.patterns().back().id());
    REQUIRE(document.patterns().size() == 2);
    const auto lastId = document.patterns().back().id();
    REQUIRE(document.selectPattern(document.patterns().front().id()));
    REQUIRE(document.removePattern(document.patterns().front().id()));
    REQUIRE(document.selectedPatternId() == lastId);
    REQUIRE_FALSE(document.removePattern(document.selectedPatternId()));
    REQUIRE(document.patterns().size() == 1);
}

TEST_CASE("malformed schema 3 sequencer data is rejected")
{
    ProjectDocument document;
    const auto trackId = document.tracks().front().id.value;
    const auto projectId = document.id().value;
    const auto patternId = document.patterns().front().id().value;
    const auto header = std::string("{ \"schemaVersion\": 3, \"id\": \"") + projectId
                        + "\", \"assets\": [], \"tracks\": [{ \"id\": \"" + trackId
                        + "\", \"name\": \"Audio 1\", \"clips\": [] }], ";

    REQUIRE_FALSE(parseProjectJson(header + "\"name\": \"X\" }", {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }, { \"id\": \""
            + patternId + "\", \"name\": \"Pattern 2\", \"stepCount\": 16, \"channels\": [] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \"ffffffffffffffffffffffffffffffff\", \"patterns\": [{ \"id\": \""
            + patternId + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 1, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 80000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 0, \"channels\": [] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 65, \"channels\": [] }] } }",
        {}).ok);

    const auto channelId = makeEntityId().value;
    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 1, \"channels\": [{ \"id\": \"" + channelId
            + "\", \"assetId\": \"" + makeEntityId().value
            + "\", \"steps\": [{ \"active\": false, \"velocity\": 0 }] }] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 1, \"channels\": [{ \"id\": \"" + channelId
            + "\", \"assetId\": \"" + makeEntityId().value
            + "\", \"steps\": [{ \"active\": false, \"velocity\": 128 }] }] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 2, \"channels\": [{ \"id\": \"" + channelId
            + "\", \"assetId\": \"" + makeEntityId().value
            + "\", \"steps\": [{ \"active\": false, \"velocity\": 127 }] }] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 1, \"channels\": [{ \"id\": \"" + channelId
            + "\", \"assetId\": \"" + makeEntityId().value
            + "\", \"steps\": [{ \"active\": false, \"velocity\": 127 }] }, { \"id\": \"" + channelId
            + "\", \"assetId\": \"" + makeEntityId().value
            + "\", \"steps\": [{ \"active\": false, \"velocity\": 127 }] }] }] } }",
        {}).ok);

    REQUIRE_FALSE(parseProjectJson(
        header + "\"sequencer\": { \"tempoMilliBpm\": true, \"swingMilliPercent\": 50000, "
                 "\"selectedPatternId\": \""
            + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
            + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] } }",
        {}).ok);
}

TEST_CASE("missing pattern asset identity survives save and load without rebinding")
{
    ProjectDocument document;
    const auto missingAsset = makeEntityId();
    auto* pattern = document.selectedPattern();
    const auto channelId = pattern->addChannel(missingAsset);
    REQUIRE(channelId.empty() == false);
    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    const auto* loaded = parsed.document.selectedPattern();
    REQUIRE(loaded != nullptr);
    REQUIRE(loaded->channels().front().id == channelId);
    REQUIRE(loaded->channels().front().assetId == missingAsset);
    REQUIRE(essekstudio::core::channelAssetMissing(loaded->channels().front(), parsed.document));
}

TEST_CASE("only the selected pattern plays and switching does not mix or reconstruct past events")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3e-select");
    auto* first = fixture.document.selectedPattern();
    const auto firstId = first->id();
    const auto chA = first->addChannel(fixture.assetId);
    REQUIRE(first->setStep(chA, 0, true));
    const auto secondId = fixture.document.createPattern();
    auto* second = fixture.document.selectedPattern();
    REQUIRE(second->id() == secondId);
    const auto chB = second->addChannel(fixture.assetId);
    REQUIRE(second->setStep(chB, 1, true));

    REQUIRE(fixture.document.selectPattern(firstId));
    auto snapA = compileSelected(fixture);
    REQUIRE(fixture.document.selectPattern(secondId));
    auto snapB = compileSelected(fixture);
    REQUIRE(snapA.preparedPattern.events.size() == 1);
    REQUIRE(snapA.preparedPattern.events.front().stepIndex == 0);
    REQUIRE(snapB.preparedPattern.events.size() == 1);
    REQUIRE(snapB.preparedPattern.events.front().stepIndex == 1);

    SamplerEngine sampler;
    std::vector<float> left(4000, 0.0f);
    std::vector<float> right(4000, 0.0f);
    mixGraph(snapA, sampler, 0, 4000, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);

    std::vector<float> next(4000, 0.0f);
    std::vector<float> nextRight(4000, 0.0f);
    mixGraph(snapB, sampler, 4000, 4000, next.data(), nextRight.data());
    REQUIRE(next[0] == Catch::Approx(0.0f).margin(0.001f));
    REQUIRE(next[1999] == Catch::Approx(0.0f).margin(0.001f));
    REQUIRE(next[2000] == Catch::Approx(0.1f).margin(0.002f));
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("duplicate pattern audio matches until one copy is edited")
{
    auto fixture = makeLevelAsset(4, 0.1f, "essek-3e-dup");
    auto* source = fixture.document.selectedPattern();
    const auto ch = source->addChannel(fixture.assetId);
    REQUIRE(source->setStep(ch, 0, true));
    REQUIRE(source->setStep(ch, 1, true));
    REQUIRE(source->setStepVelocity(ch, 1, 64));
    REQUIRE(fixture.document.setMilliPercent(60000));
    const auto sourceId = source->id();
    const auto copyId = fixture.document.duplicatePattern(sourceId);
    REQUIRE(fixture.document.selectPattern(sourceId));
    const auto original = compileSelected(fixture);
    REQUIRE(fixture.document.selectPattern(copyId));
    const auto copied = compileSelected(fixture);
    auto a = renderRealtime(original, 0, 8000, 64);
    auto b = renderRealtime(copied, 0, 8000, 64);
    requireEqual(a.left, b.left, 0.002f);

    auto* copy = fixture.document.selectedPattern();
    REQUIRE(copy->setStepVelocity(copy->channels().front().id, 1, 127));
    const auto edited = compileSelected(fixture);
    REQUIRE(fixture.document.selectPattern(sourceId));
    const auto originalAgain = compileSelected(fixture);
    auto editedMix = renderRealtime(edited, 0, 8000, 64);
    auto originalMix = renderRealtime(originalAgain, 0, 8000, 64);
    REQUIRE(std::abs(editedMix.left[7200] - originalMix.left[7200]) > 0.01f);
    fixture.file.deleteFile();
}

TEST_CASE("save and reload reproduce selected pattern audio")
{
    auto fixture = makeLevelAsset(8, 0.1f, "essek-3e-round");
    auto snare = makeLevelAsset(8, 0.1f, "essek-3e-round-b");
    fixture.document.addAsset(*snare.document.findAsset(snare.assetId));
    fixture.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);

    fixture.document.createPattern();
    auto* pattern = fixture.document.selectedPattern();
    REQUIRE(pattern != nullptr);
    const auto kick = pattern->addChannel(fixture.assetId);
    const auto hat = pattern->addChannel(snare.assetId);
    REQUIRE(pattern->setStep(kick, 0, true));
    REQUIRE(pattern->setStep(hat, 1, true));
    REQUIRE(pattern->setStepVelocity(hat, 1, 80));
    REQUIRE(fixture.document.setMilliBpm(123456));
    REQUIRE(fixture.document.setMilliPercent(66667));
    const auto before = compileSelected(fixture);
    const auto frames = sampleForPatternStep(32, 48000, 123456) + 16;
    const auto originalMix = renderRealtime(before, 0, frames, 64);

    auto directory = makeProjectDirectory("essek-3e-audio-round");
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), fixture.document).ok);
    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    fixture.document = loaded.document;
    const auto restored = compileSelected(fixture);
    const auto restoredMix = renderRealtime(restored, 0, frames, 64);
    requireEqual(originalMix.left, restoredMix.left, 0.002f);
    directory.deleteRecursively();
    fixture.file.deleteFile();
    snare.file.deleteFile();
}

TEST_CASE("persisted multi-pattern projects stay block-size invariant for the selected pattern")
{
    auto kick = makeLevelAsset(12, 0.1f, "essek-3e-blk-a", 44100.0);
    auto snare = makeLevelAsset(8, 0.1f, "essek-3e-blk-b", 44100.0);
    kick.document.addAsset(*snare.document.findAsset(snare.assetId));
    kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);
    kick.document.createPattern();
    auto* pattern = kick.document.selectedPattern();
    const auto ch0 = pattern->addChannel(kick.assetId);
    const auto ch1 = pattern->addChannel(snare.assetId);
    REQUIRE(pattern->setStep(ch0, 0, true));
    REQUIRE(pattern->setStep(ch0, 1, true));
    REQUIRE(pattern->setStep(ch1, 3, true));
    REQUIRE(pattern->setStepVelocity(ch0, 1, 64));
    REQUIRE(kick.document.setMilliPercent(60000));

    PatternCompileInput input;
    input.pattern = kick.document.selectedPattern();
    input.milliBpm = kick.document.tempo().milliBpm();
    input.milliPercent = kick.document.swing().milliPercent();
    auto compiled = compileSnapshot(kick.document, kick.prepared, 44100.0, 1, {}, input);
    REQUIRE(compiled.ok);
    const auto frames = sampleForPatternStep(32, 44100, defaultMilliBpm) + 16;
    const int blocks[] = {1, 17, 33, 64, 128, 256, 512};
    OfflineRenderBuffers first;
    bool haveFirst = false;
    for (int block : blocks)
    {
        const auto realtime = renderRealtime(compiled.snapshot, 0, frames, block);
        OfflineRenderBuffers offline;
        REQUIRE(renderOfflineToBuffers(compiled.snapshot, 0, frames, block, offline).ok);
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

TEST_CASE("realtime-style and offline rendering match for persisted selected pattern state")
{
    const double rates[] = {48000.0, 44100.0};
    for (double rate : rates)
    {
        auto kick = makeLevelAsset(12, 0.1f, "essek-3e-eq-a", rate);
        auto snare = makeLevelAsset(8, 0.1f, "essek-3e-eq-b", rate);
        kick.document.addAsset(*snare.document.findAsset(snare.assetId));
        kick.prepared.emplace(snare.assetId.value, snare.prepared.begin()->second);
        kick.document.createPattern();
        auto* pattern = kick.document.selectedPattern();
        const auto ch0 = pattern->addChannel(kick.assetId);
        const auto ch1 = pattern->addChannel(snare.assetId);
        REQUIRE(pattern->setStep(ch0, 0, true));
        REQUIRE(pattern->setStep(ch1, 1, true));
        REQUIRE(pattern->setStepVelocity(ch1, 1, 80));
        REQUIRE(kick.document.setMilliBpm(123456));
        REQUIRE(kick.document.setMilliPercent(66667));

        PatternCompileInput input;
        input.pattern = kick.document.selectedPattern();
        input.milliBpm = kick.document.tempo().milliBpm();
        input.milliPercent = kick.document.swing().milliPercent();
        auto compiled = compileSnapshot(kick.document, kick.prepared, rate, 1, {}, input);
        REQUIRE(compiled.ok);
        const auto frames = sampleForPatternStep(32, static_cast<std::int64_t>(rate), 123456) + 16;
        const auto realtime = renderRealtime(compiled.snapshot, 0, frames, 17);
        OfflineRenderBuffers offline;
        REQUIRE(renderOfflineToBuffers(compiled.snapshot, 0, frames, 64, offline).ok);
        requireEqual(realtime.left, offline.left);
        requireEqual(realtime.right, offline.right);
        kick.file.deleteFile();
        snare.file.deleteFile();
    }
}

#include "WavTestSupport.h"

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/PianoRollPlayback.h>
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
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::defaultMilliBpm;
using essekstudio::core::makeEntityId;
using essekstudio::core::maxMusicalTick;
using essekstudio::core::maxPianoRollClips;
using essekstudio::core::musicalTickToTimelineTicks;
using essekstudio::core::ProjectDocument;
using essekstudio::core::sampleForMusicalTick;
using essekstudio::core::samplesToTicks;
using essekstudio::core::ticksPerBarFourFour;
using essekstudio::core::ticksPerSixteenth;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::loadProject;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::renderProjectOffline;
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

EngineSnapshot compileSong(PreparedFixture& fixture, double sampleRate = 48000.0, std::uint64_t generation = 1)
{
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, sampleRate, generation, {},
                                      songInput(fixture.document));
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

EngineSnapshot compileMode(PreparedFixture& fixture, PlaybackMode mode, std::uint64_t generation = 1)
{
    PatternCompileInput input;
    input.pattern = fixture.document.selectedPattern();
    input.milliBpm = fixture.document.tempo().milliBpm();
    input.milliPercent = fixture.document.swing().milliPercent();
    input.mode = mode;
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, generation, {}, input);
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

void mixGraph(const EngineSnapshot& snapshot, SamplerEngine& sampler, std::int64_t start, int count,
              float* left, float* right)
{
    std::fill(left, left + count, 0.0f);
    std::fill(right, right + count, 0.0f);
    float* channels[2] = { left, right };
    mixPreparedClips(snapshot, start, count, channels, 2);
    sampler.mix(snapshot, start, count, channels, 2);
}

OfflineRenderBuffers renderBlocks(const EngineSnapshot& snapshot, std::int64_t start, std::int64_t frames, int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frames), 0.0f);
    out.right.assign(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    SamplerEngine sampler;
    std::int64_t done = 0;
    while (done < frames)
    {
        const auto count = static_cast<int>(std::min<std::int64_t>(blockSize, frames - done));
        mixGraph(snapshot, sampler, start + done, count, left.data(), right.data());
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
            used += static_cast<std::size_t>(info._size);
    }
    if (status != _HEAPEND)
        return static_cast<std::size_t>(-1);
    return used;
}
#endif

std::string schema5Minimal(const ProjectDocument& document)
{
    const auto patternId = document.patterns().front().id().value;
    const auto sequenceId = document.pianoRollSequences().front().id().value;
    return std::string("{ \"schemaVersion\": 5, \"id\": \"") + document.id().value
           + "\", \"name\": \"Legacy5\", \"assets\": [], \"tracks\": [{ \"id\": \""
           + document.tracks().front().id.value
           + "\", \"name\": \"Audio 1\", \"clips\": [] }], \"sequencer\": { \"tempoMilliBpm\": 120000, "
             "\"swingMilliPercent\": 50000, \"selectedPatternId\": \""
           + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
           + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, "
             "\"playlist\": { \"patternClips\": [] }, \"pianoRoll\": { \"selectedSequenceId\": \""
           + sequenceId + "\", \"sequences\": [{ \"id\": \"" + sequenceId
           + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, \"notes\": [] }] } }";
}

} // namespace

TEST_CASE("schema 5 loads empty piano roll playlist without rewriting the file")
{
    ProjectDocument seed;
    const auto json = schema5Minimal(seed);
    auto directory = makeProjectDirectory("essek-schema5-prclips");
    REQUIRE(directory.getChildFile("project.json").replaceWithText(json));
    const auto original = directory.getChildFile("project.json").loadFileAsString();

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.name() == "Legacy5");
    REQUIRE(loaded.document.pianoRollSequences().front().name() == "Piano Roll 1");
    REQUIRE(loaded.document.pianoRollClips().empty());
    REQUIRE(directory.getChildFile("project.json").loadFileAsString() == original);

    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    const auto saved = directory.getChildFile("project.json").loadFileAsString();
    REQUIRE(saved.contains("\"schemaVersion\": 10"));
    REQUIRE(saved.contains("\"pianoRollClips\""));
    const auto reloaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(reloaded.ok);
    REQUIRE(reloaded.document.pianoRollClips().empty());
    REQUIRE(reloaded.document.pianoRollSequences().front().id() == loaded.document.pianoRollSequences().front().id());
    directory.deleteRecursively();
}

TEST_CASE("schema 6 round-trips piano roll clip identity order and placement")
{
    ProjectDocument document;
    auto* sequenceA = document.selectedPianoRollSequence();
    REQUIRE(sequenceA->setName("Lead"));
    const auto aId = sequenceA->id();
    REQUIRE_FALSE(sequenceA->addNote(240, 480, 64, 100).empty());
    const auto bId = document.createPianoRollSequence();
    REQUIRE(document.renamePianoRollSequence(bId, "Pad"));

    const auto clipA = document.addPianoRollClip(aId, 0, 1920);
    const auto clipB = document.addPianoRollClip(aId, 3840, 960);
    const auto clipC = document.addPianoRollClip(bId, 240, 480);
    REQUIRE_FALSE(clipA.empty());
    REQUIRE(document.pianoRollClips().size() == 3);

    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.pianoRollClips().size() == 3);
    REQUIRE(parsed.document.pianoRollClips()[0].id == clipA);
    REQUIRE(parsed.document.pianoRollClips()[1].id == clipB);
    REQUIRE(parsed.document.pianoRollClips()[2].id == clipC);
    REQUIRE(parsed.document.pianoRollClips()[0].sequenceId == aId);
    REQUIRE(parsed.document.pianoRollClips()[1].sequenceId == aId);
    REQUIRE(parsed.document.pianoRollClips()[2].sequenceId == bId);
    REQUIRE(parsed.document.pianoRollClips()[0].startTick == 0);
    REQUIRE(parsed.document.pianoRollClips()[1].startTick == 3840);
    REQUIRE(parsed.document.pianoRollClips()[2].startTick == 240);
    REQUIRE(parsed.document.pianoRollClips()[0].lengthTicks == 1920);
    REQUIRE(parsed.document.pianoRollClips()[1].lengthTicks == 960);
    REQUIRE(parsed.document.pianoRollClips()[2].lengthTicks == 480);
    REQUIRE(parsed.document.findPianoRollSequence(aId)->notes().size() == 1);
}

TEST_CASE("piano roll clip add move resize remove and referential integrity")
{
    ProjectDocument document;
    const auto sequenceId = document.selectedPianoRollSequenceId();
    REQUIRE(document.addPianoRollClip(makeEntityId(), 0, 240).empty());
    REQUIRE(document.pianoRollClips().empty());

    const auto clipId = document.addPianoRollClip(sequenceId, 3840, 960);
    REQUIRE_FALSE(clipId.empty());
    REQUIRE(document.pianoRollClips().front().sequenceId == sequenceId);
    REQUIRE(document.pianoRollClips().front().startTick == 3840);
    REQUIRE(document.pianoRollClips().front().lengthTicks == 960);

    REQUIRE(document.movePianoRollClip(clipId, 1920));
    REQUIRE(document.findPianoRollClip(clipId)->startTick == 1920);
    REQUIRE(document.findPianoRollClip(clipId)->lengthTicks == 960);
    REQUIRE_FALSE(document.movePianoRollClip(clipId, -1));
    REQUIRE(document.findPianoRollClip(clipId)->startTick == 1920);

    REQUIRE(document.resizePianoRollClip(clipId, 480));
    REQUIRE(document.findPianoRollClip(clipId)->lengthTicks == 480);
    REQUIRE(document.findPianoRollClip(clipId)->startTick == 1920);
    REQUIRE_FALSE(document.resizePianoRollClip(clipId, 0));

    REQUIRE_FALSE(document.removePianoRollSequence(sequenceId));
    const auto copyId = document.duplicatePianoRollSequence(sequenceId);
    REQUIRE_FALSE(copyId.empty());
    REQUIRE(document.pianoRollClips().size() == 1);
    REQUIRE(document.pianoRollClips().front().sequenceId == sequenceId);

    REQUIRE(document.removePianoRollClip(clipId));
    REQUIRE(document.pianoRollClips().empty());
    REQUIRE(document.findPianoRollSequence(sequenceId) != nullptr);
    REQUIRE(document.removePianoRollSequence(sequenceId));
}

TEST_CASE("malformed schema 6 piano roll clip data is rejected")
{
    ProjectDocument document;
    const auto trackId = document.tracks().front().id.value;
    const auto projectId = document.id().value;
    const auto patternId = document.patterns().front().id().value;
    const auto sequenceId = document.pianoRollSequences().front().id().value;
    const auto header = std::string("{ \"schemaVersion\": 6, \"id\": \"") + projectId
                         + "\", \"assets\": [], \"tracks\": [{ \"id\": \"" + trackId
                         + "\", \"name\": \"Audio 1\", \"clips\": [] }], \"sequencer\": { \"tempoMilliBpm\": 120000, "
                           "\"swingMilliPercent\": 50000, \"selectedPatternId\": \""
                         + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
                         + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, "
                           "\"pianoRoll\": { \"selectedSequenceId\": \""
                         + sequenceId + "\", \"sequences\": [{ \"id\": \"" + sequenceId
                         + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, \"notes\": [] }] }, ";

    const auto clipId = makeEntityId().value;
    REQUIRE_FALSE(parseProjectJson(header + "\"playlist\": { \"patternClips\": [] } }", {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [1] } }", {}).ok);
    REQUIRE_FALSE(parseProjectJson(header
                                        + "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [{ \"id\": \""
                                        + clipId + "\", \"sequenceId\": \"" + clipId
                                        + "\", \"startTick\": 0, \"lengthTicks\": 240 }] } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header
                                        + "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [{ \"id\": \""
                                        + clipId + "\", \"sequenceId\": \"" + sequenceId
                                        + "\", \"startTick\": -1, \"lengthTicks\": 240 }] } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header
                                        + "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [{ \"id\": \""
                                        + clipId + "\", \"sequenceId\": \"" + sequenceId
                                        + "\", \"startTick\": 0, \"lengthTicks\": 0 }] } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header
                                        + "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [{ \"id\": \""
                                        + clipId + "\", \"sequenceId\": \"" + sequenceId
                                        + "\", \"startTick\": "
                                        + std::to_string(maxMusicalTick) + ", \"lengthTicks\": 2 }] } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header
                                        + "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [{ \"id\": \""
                                        + clipId + "\", \"sequenceId\": \"" + sequenceId
                                        + "\", \"startTick\": 0, \"lengthTicks\": 240 }, { \"id\": \""
                                        + clipId + "\", \"sequenceId\": \"" + sequenceId
                                        + "\", \"startTick\": 240, \"lengthTicks\": 240 }] } }",
                                    {})
                      .ok);
}

TEST_CASE("arranged piano roll note uses absolute global tick samples")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-place");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(240, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 3840, 960).empty());

    const auto on = sampleForMusicalTick(4080, 48000, defaultMilliBpm);
    const auto off = sampleForMusicalTick(4320, 48000, defaultMilliBpm);
    REQUIRE(on == 102000);
    REQUIRE(off == 108000);

    auto snapshot = compileSong(fixture);
    REQUIRE(snapshot.pianoRollArrangement.clips.size() == 1);
    REQUIRE(snapshot.pianoRoll.notes.empty());
    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(snapshot, sampler, on, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));
    mixGraph(snapshot, sampler, off, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("piano roll clips do not automatically repeat their sequence")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-norepeat");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, ticksPerBarFourFour).empty());
    auto snapshot = compileSong(fixture);
    const auto firstOff = sampleForMusicalTick(240, 48000, defaultMilliBpm);
    const auto mix = renderBlocks(snapshot, 0, 60000, 64);
    REQUIRE(mix.left[0] == Catch::Approx(1.0f).margin(1.0e-4f));
    REQUIRE(mix.left[static_cast<std::size_t>(firstOff)] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(mix.left[static_cast<std::size_t>(sampleForMusicalTick(960, 48000, defaultMilliBpm))]
            == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(mix.left[static_cast<std::size_t>(sampleForMusicalTick(1920, 48000, defaultMilliBpm))]
            == Catch::Approx(0.0f).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("piano roll clip truncates note gate at clip end")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-trunc");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 3840, 480).empty());
    const auto on = sampleForMusicalTick(3840, 48000, defaultMilliBpm);
    const auto off = sampleForMusicalTick(4320, 48000, defaultMilliBpm);
    auto snapshot = compileSong(fixture);
    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(snapshot, sampler, on, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));
    mixGraph(snapshot, sampler, off, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("notes starting outside piano roll clip length do not start")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-outside");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(960, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 480).empty());
    auto snapshot = compileSong(fixture);
    const auto mix = renderBlocks(snapshot, 0, 30000, 64);
    for (auto sample : mix.left)
        REQUIRE(sample == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("multiple piano roll placements of the same sequence are independent")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-multi");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 960).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 3840, 960).empty());
    auto first = compileSong(fixture, 48000.0, 1);
    const auto onA = sampleForMusicalTick(0, 48000, defaultMilliBpm);
    const auto onB = sampleForMusicalTick(3840, 48000, defaultMilliBpm);
    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(first, sampler, onA, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));
    mixGraph(first, sampler, onB, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));

    REQUIRE(sequence->setNoteVelocity(sequence->notes().front().id, 64));
    auto edited = compileSong(fixture, 48000.0, 2);
    SamplerEngine again;
    mixGraph(edited, again, onA, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(64.0f / 127.0f).margin(1.0e-4f));
    mixGraph(edited, again, onB, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(64.0f / 127.0f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("overlapping piano roll clips sum independent voices")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-overlap");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 960, 60, 64).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 1920).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 1920).empty());
    auto snapshot = compileSong(fixture);
    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(snapshot, sampler, 0, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(2.0f * (64.0f / 127.0f)).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("song mode combines pattern piano roll and audio clips")
{
    auto fixture = makeLevelAsset(40000, 0.1f, "essek-4d-cross");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 16, 16).empty());

    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 3840, 960).empty());

    essekstudio::core::AudioClip audio;
    audio.assetId = fixture.assetId;
    audio.timelineStartTicks = 0;
    audio.durationTicks = samplesToTicks(8, 48000LL);
    fixture.document.addClip(audio);

    auto song = compileSong(fixture);
    REQUIRE(song.clips.size() == 1);
    REQUIRE_FALSE(song.arrangement.clips.empty());
    REQUIRE_FALSE(song.pianoRollArrangement.clips.empty());
    REQUIRE(song.preparedPattern.events.empty());
    REQUIRE(song.pianoRoll.notes.empty());

    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(song, sampler, 0, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.1f).margin(0.002f));

    const auto pianoOn = sampleForMusicalTick(3840, 48000, defaultMilliBpm);
    mixGraph(song, sampler, pianoOn, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.2f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("pattern events fire before piano roll notes at the same sample")
{
    auto fixture = makeLevelAsset(40000, 0.1f, "essek-4d-order");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 960).empty());

    auto snapshot = compileSong(fixture);
    const auto mixA = renderBlocks(snapshot, 0, 64, 1);
    const auto mixB = renderBlocks(snapshot, 0, 64, 17);
    const auto mixC = renderBlocks(snapshot, 0, 64, 64);
    requireEqual(mixA.left, mixB.left, 1.0e-6f);
    requireEqual(mixA.left, mixC.left, 1.0e-6f);
    REQUIRE(mixA.left[0] == Catch::Approx(0.2f).margin(0.002f));

    OfflineRenderConfig config;
    config.startTicks = 0;
    config.endTicks = musicalTickToTimelineTicks(240, defaultMilliBpm);
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::Song;
    OfflineRenderBuffers offline;
    REQUIRE(renderProjectOffline(fixture.document, fixture.prepared, config, offline).ok);
    REQUIRE(offline.left[0] == Catch::Approx(mixA.left[0]).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("playback modes isolate piano roll playlist clips")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-modes");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 3840, 960).empty());
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 1, true));

    auto patternSnap = compileMode(fixture, PlaybackMode::Pattern);
    REQUIRE(patternSnap.pianoRollArrangement.clips.empty());
    const auto patternMix = renderBlocks(patternSnap, 0, 8000, 64);
    REQUIRE(patternMix.left[0] == Catch::Approx(0.0f).margin(1.0e-6f));

    auto pianoSnap = compileMode(fixture, PlaybackMode::PianoRoll);
    REQUIRE(pianoSnap.pianoRollArrangement.clips.empty());
    REQUIRE_FALSE(pianoSnap.pianoRoll.notes.empty());
    const auto pianoMix = renderBlocks(pianoSnap, 0, 64, 64);
    REQUIRE(pianoMix.left[0] == Catch::Approx(1.0f).margin(1.0e-4f));

    auto songSnap = compileSong(fixture);
    REQUIRE(songSnap.pianoRoll.notes.empty());
    SamplerEngine sampler;
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(songSnap, sampler, 0, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("selected sequence without a placement is silent in song mode")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-nplacement");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    auto snapshot = compileSong(fixture);
    REQUIRE(snapshot.pianoRollArrangement.clips.empty());
    const auto mix = renderBlocks(snapshot, 0, 8000, 64);
    for (auto sample : mix.left)
        REQUIRE(sample == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("live piano roll clip add move resize and remove keep captured voices")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-live");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 1920, 60, 127).empty());
    REQUIRE_FALSE(sequence->addNote(240, 240, 72, 127).empty());

    auto empty = compileSong(fixture, 48000.0, 1);
    SamplerEngine sampler;
    std::vector<float> left(100, 0.0f);
    std::vector<float> right(100, 0.0f);
    mixGraph(empty, sampler, 0, 100, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-7f));

    const auto clipId = fixture.document.addPianoRollClip(sequence->id(), 0, 1920);
    auto added = compileSong(fixture, 48000.0, 2);
    mixGraph(added, sampler, 100, 100, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-7f));

    std::vector<float> rest(5816, 0.0f);
    std::vector<float> restRight(5816, 0.0f);
    mixGraph(added, sampler, 200, 5816, rest.data(), restRight.data());
    REQUIRE(rest[5800] == Catch::Approx(1.0f).margin(1.0e-4f));

    REQUIRE(fixture.document.movePianoRollClip(clipId, 3840));
    auto moved = compileSong(fixture, 48000.0, 3);
    mixGraph(moved, sampler, 6016, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));

    REQUIRE(fixture.document.resizePianoRollClip(clipId, 240));
    auto resized = compileSong(fixture, 48000.0, 4);
    mixGraph(resized, sampler, 6024, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));

    REQUIRE(fixture.document.removePianoRollClip(clipId));
    auto removed = compileSong(fixture, 48000.0, 5);
    mixGraph(removed, sampler, 6032, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("live sequence edit in song keeps captured voices")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-seqedit");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 1920, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 3840).empty());
    auto first = compileSong(fixture, 48000.0, 1);
    SamplerEngine sampler;
    std::vector<float> left(100, 0.0f);
    std::vector<float> right(100, 0.0f);
    mixGraph(first, sampler, 0, 100, left.data(), right.data());
    const auto peak = left[0];
    REQUIRE(peak == Catch::Approx(1.0f).margin(1.0e-4f));

    REQUIRE(sequence->setRootPitch(48));
    REQUIRE(sequence->setNoteVelocity(sequence->notes().front().id, 1));
    auto edited = compileSong(fixture, 48000.0, 2);
    mixGraph(edited, sampler, 100, 100, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(peak).margin(1.0e-5f));
    fixture.file.deleteFile();
}

TEST_CASE("seek reconstructs arranged piano roll notes and respects clip end")
{
    auto fixture = makeLevelAsset(40000, 1.0f, "essek-4d-seek");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 1920, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 480).empty());
    auto snapshot = compileSong(fixture);
    const auto on = sampleForMusicalTick(0, 48000, defaultMilliBpm);
    const auto clipOff = sampleForMusicalTick(480, 48000, defaultMilliBpm);
    SamplerEngine seeker;
    std::vector<float> left(16, 0.0f);
    std::vector<float> right(16, 0.0f);
    mixGraph(snapshot, seeker, 100, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(1.0f).margin(1.0e-4f));

    SamplerEngine afterClip;
    mixGraph(snapshot, afterClip, clipOff, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-7f));
    REQUIRE(on == 0);
    fixture.file.deleteFile();
}

TEST_CASE("seek after naturally exhausted arranged source reconstructs nothing")
{
    auto fixture = makeLevelAsset(8, 1.0f, "essek-4d-exhaust");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE(sequence->setRootPitch(48));
    REQUIRE_FALSE(sequence->addNote(0, 1920, 72, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 3840).empty());
    auto snapshot = compileSong(fixture);
    SamplerEngine seeker;
    std::vector<float> left(16, 0.0f);
    std::vector<float> right(16, 0.0f);
    mixGraph(snapshot, seeker, 5000, 16, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("arranged piano roll clips stay block-size invariant and match offline")
{
    auto fixture = makeLevelAsset(8000, 0.5f, "essek-4d-blocks");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE(pattern->setStepVelocity(channel, 0, 64));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE(sequence->setRootPitch(57));
    REQUIRE_FALSE(sequence->addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(sequence->addNote(0, 480, 60, 80).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 240, 480).empty());
    REQUIRE(fixture.document.setMilliBpm(123456));
    auto snapshot = compileSong(fixture);
    const auto reference = renderBlocks(snapshot, 0, 30000, 64);
    for (int block : { 1, 17, 33, 64, 128, 256, 512 })
        requireEqual(reference.left, renderBlocks(snapshot, 0, 30000, block).left, 1.0e-6f);

    auto fixture44 = makeLevelAsset(8000, 0.5f, "essek-4d-blocks-44", 44100.0);
    auto* pattern44 = fixture44.document.selectedPattern();
    const auto ch44 = pattern44->addChannel(fixture44.assetId);
    REQUIRE(pattern44->setStep(ch44, 0, true));
    REQUIRE_FALSE(fixture44.document.addPatternClip(pattern44->id(), 0, 16).empty());
    auto* sequence44 = fixture44.document.selectedPianoRollSequence();
    sequence44->setAssetId(fixture44.assetId);
    REQUIRE_FALSE(sequence44->addNote(0, 960, 64, 100).empty());
    REQUIRE_FALSE(fixture44.document.addPianoRollClip(sequence44->id(), 0, 1920).empty());
    auto snap44 = compileSong(fixture44, 44100.0);
    const auto realtime44 = renderBlocks(snap44, 0, 20000, 64);
    OfflineRenderConfig config;
    config.startTicks = 0;
    config.endTicks = musicalTickToTimelineTicks(1920, fixture44.document.tempo().milliBpm());
    config.sampleRate = 44100.0;
    config.mode = PlaybackMode::Song;
    OfflineRenderBuffers offline44;
    REQUIRE(renderProjectOffline(fixture44.document, fixture44.prepared, config, offline44).ok);
    REQUIRE(offline44.left.size() >= 16);
    REQUIRE(offline44.left[0] == Catch::Approx(realtime44.left[0]).margin(1.0e-6f));
    fixture.file.deleteFile();
    fixture44.file.deleteFile();
}

TEST_CASE("save reload reproduces song piano roll arrangement audio")
{
    auto fixture = makeLevelAsset(12000, 0.2f, "essek-4d-reload");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE(sequence->setRootPitch(57));
    REQUIRE_FALSE(sequence->addNote(0, 480, 64, 100).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 3840, 960).empty());
    auto before = compileSong(fixture, 48000.0, 1);
    const auto mixBefore = renderBlocks(before, 0, 40000, 64);

    auto directory = makeProjectDirectory("essek-4d-audio-rt");
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), fixture.document).ok);
    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.pianoRollClips().size() == 1);
    PreparedFixture restored;
    restored.document = std::move(loaded.document);
    restored.prepared = fixture.prepared;
    auto after = compileSong(restored, 48000.0, 2);
    const auto mixAfter = renderBlocks(after, 0, 40000, 64);
    requireEqual(mixBefore.left, mixAfter.left, 1.0e-6f);
    directory.deleteRecursively();
    fixture.file.deleteFile();
}

TEST_CASE("song-mode wav export includes piano roll clips")
{
    auto fixture = makeLevelAsset(40000, 0.1f, "essek-4d-wav");
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 960).empty());
    auto directory = makeProjectDirectory("essek-4d-export");
    const auto dest = directory.getChildFile("song.wav");
    OfflineRenderConfig config;
    config.startTicks = 0;
    config.endTicks = essekstudio::core::arrangementEndTicks(fixture.document);
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::Song;
    REQUIRE(config.endTicks > 0);
    const auto exported = exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    REQUIRE(exported.frameCount > 0);
    directory.deleteRecursively();
    fixture.file.deleteFile();
}

TEST_CASE("song piano roll mix path does not grow the CRT heap")
{
    auto fixture = makeLevelAsset(8000, 0.1f, "essek-4d-heap");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 64).empty());
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 3840).empty());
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
    fixture.file.deleteFile();
}

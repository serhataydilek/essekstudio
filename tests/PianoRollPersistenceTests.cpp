#include "WavTestSupport.h"

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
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
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::defaultMilliBpm;
using essekstudio::core::makeEntityId;
using essekstudio::core::maxNotesPerSequence;
using essekstudio::core::maxProjectPianoRollSequences;
using essekstudio::core::PianoRollSequence;
using essekstudio::core::ProjectDocument;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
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

std::string schema4Minimal(const std::string& id, const std::string& trackId, const std::string& patternId)
{
    return std::string("{ \"schemaVersion\": 4, \"id\": \"") + id
           + "\", \"name\": \"Legacy4\", \"assets\": [], \"tracks\": [{ \"id\": \"" + trackId
           + "\", \"name\": \"Audio 1\", \"type\": \"audio\", \"clips\": [] }], \"sequencer\": {"
             "\"tempoMilliBpm\": 120000, \"swingMilliPercent\": 50000, \"selectedPatternId\": \""
           + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
           + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, "
             "\"playlist\": { \"patternClips\": [] } }";
}

std::string schema5Header(const ProjectDocument& document)
{
    const auto patternId = document.patterns().front().id().value;
    return std::string("{ \"schemaVersion\": 5, \"id\": \"") + document.id().value
           + "\", \"assets\": [], \"tracks\": [{ \"id\": \"" + document.tracks().front().id.value
           + "\", \"name\": \"Audio 1\", \"clips\": [] }], \"sequencer\": { \"tempoMilliBpm\": 120000, "
             "\"swingMilliPercent\": 50000, \"selectedPatternId\": \""
           + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
           + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, "
             "\"playlist\": { \"patternClips\": [] }, ";
}

EngineSnapshot compileSelectedPiano(const ProjectDocument& document,
                                    const std::unordered_map<std::string, essekstudio::engine::PreparedAsset>& prepared,
                                    double sampleRate = 48000.0,
                                    std::uint64_t generation = 1)
{
    PatternCompileInput input;
    input.mode = PlaybackMode::PianoRoll;
    input.milliBpm = document.tempo().milliBpm();
    auto compiled = compileSnapshot(document, prepared, sampleRate, generation, {}, input);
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
            used += info._size;
    }
    return status == _HEAPEND ? used : static_cast<std::size_t>(-1);
}
#endif

} // namespace

TEST_CASE("schema 4 loads default piano roll without rewriting the file")
{
    ProjectDocument seed;
    const auto json = schema4Minimal(seed.id().value, seed.tracks().front().id.value, seed.patterns().front().id().value);
    auto directory = makeProjectDirectory("essek-schema4-pianoroll");
    REQUIRE(directory.getChildFile("project.json").replaceWithText(json));
    const auto original = directory.getChildFile("project.json").loadFileAsString();

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.name() == "Legacy4");
    REQUIRE(loaded.document.patterns().front().name() == "Pattern 1");
    REQUIRE(loaded.document.patternClips().empty());
    REQUIRE(loaded.document.pianoRollSequences().size() == 1);
    REQUIRE(loaded.document.pianoRollSequences().front().name() == "Piano Roll 1");
    REQUIRE(loaded.document.pianoRollSequences().front().rootPitch() == 60);
    REQUIRE(loaded.document.pianoRollSequences().front().notes().empty());
    REQUIRE(loaded.document.pianoRollSequences().front().assetId().empty());
    REQUIRE_FALSE(loaded.document.selectedPianoRollSequenceId().empty());
    REQUIRE(directory.getChildFile("project.json").loadFileAsString() == original);

    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    const auto saved = directory.getChildFile("project.json").loadFileAsString();
    REQUIRE(saved.contains("\"schemaVersion\": 10"));
    REQUIRE(saved.contains("\"pianoRoll\""));
    REQUIRE(saved.contains("Piano Roll 1"));
    const auto reloaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(reloaded.ok);
    REQUIRE(reloaded.document.pianoRollSequences().size() == 1);
    REQUIRE(reloaded.document.selectedPianoRollSequenceId() == loaded.document.selectedPianoRollSequenceId());
    directory.deleteRecursively();
}

TEST_CASE("schema 5 round-trips sequence identity notes root source and selection")
{
    ProjectDocument document;
    auto* sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence != nullptr);
    const auto sequenceId = sequence->id();
    const auto assetId = makeEntityId();
    essekstudio::core::AudioAsset asset;
    asset.id = assetId;
    document.addAsset(asset);
    sequence->setAssetId(assetId);
    REQUIRE(sequence->setRootPitch(57));
    const auto a = sequence->addNote(0, 960, 60, 127);
    const auto b = sequence->addNote(240, 120, 64, 64);
    const auto c = sequence->addNote(0, 960, 60, 127);
    REQUIRE_FALSE(a.empty());
    REQUIRE_FALSE(b.empty());
    REQUIRE_FALSE(c.empty());
    REQUIRE(a != c);

    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    const auto* loaded = parsed.document.findPianoRollSequence(sequenceId);
    REQUIRE(loaded != nullptr);
    REQUIRE(parsed.document.selectedPianoRollSequenceId() == sequenceId);
    REQUIRE(loaded->name() == "Piano Roll 1");
    REQUIRE(loaded->assetId() == assetId);
    REQUIRE(loaded->rootPitch() == 57);
    REQUIRE(loaded->notes().size() == 3);
    REQUIRE(loaded->notes()[0].id == a);
    REQUIRE(loaded->notes()[1].id == b);
    REQUIRE(loaded->notes()[2].id == c);
    REQUIRE(loaded->notes()[0].startTick == 0);
    REQUIRE(loaded->notes()[0].lengthTicks == 960);
    REQUIRE(loaded->notes()[0].pitch == 60);
    REQUIRE(loaded->notes()[0].velocity == 127);
    REQUIRE(loaded->notes()[1].startTick == 240);
    REQUIRE(loaded->notes()[1].lengthTicks == 120);
    REQUIRE(loaded->notes()[1].pitch == 64);
    REQUIRE(loaded->notes()[1].velocity == 64);
    const auto ordered = loaded->notesInMusicalOrder();
    REQUIRE(ordered.size() == 3);
    REQUIRE(ordered[0].id == a);
    REQUIRE(ordered[1].id == c);
    REQUIRE(ordered[2].id == b);
}

TEST_CASE("piano roll collection order and selected id survive save load")
{
    ProjectDocument document;
    const auto first = document.selectedPianoRollSequenceId();
    const auto second = document.createPianoRollSequence();
    const auto third = document.createPianoRollSequence();
    REQUIRE(document.pianoRollSequences().size() == 3);
    REQUIRE(document.pianoRollSequences()[0].id() == first);
    REQUIRE(document.pianoRollSequences()[1].id() == second);
    REQUIRE(document.pianoRollSequences()[2].id() == third);
    REQUIRE(document.selectPianoRollSequence(second));

    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.pianoRollSequences().size() == 3);
    REQUIRE(parsed.document.pianoRollSequences()[0].id() == first);
    REQUIRE(parsed.document.pianoRollSequences()[1].id() == second);
    REQUIRE(parsed.document.pianoRollSequences()[2].id() == third);
    REQUIRE(parsed.document.selectedPianoRollSequenceId() == second);
}

TEST_CASE("piano roll create rename duplicate and delete follow documented policies")
{
    ProjectDocument document;
    const auto first = document.selectedPianoRollSequenceId();
    REQUIRE(document.renamePianoRollSequence(first, "Lead"));
    const auto second = document.createPianoRollSequence();
    REQUIRE_FALSE(second.empty());
    REQUIRE(document.pianoRollSequences().back().name() == "Piano Roll 1");
    REQUIRE(document.selectedPianoRollSequenceId() == second);
    REQUIRE_FALSE(document.renamePianoRollSequence(second, "   "));
    REQUIRE(document.pianoRollSequences().back().name() == "Piano Roll 1");
    REQUIRE_FALSE(document.renamePianoRollSequence(second, std::string(65, 'x')));
    REQUIRE(document.renamePianoRollSequence(second, "  Pad  "));
    REQUIRE(document.findPianoRollSequence(second)->name() == "Pad");
    REQUIRE(second == document.findPianoRollSequence(second)->id());

    REQUIRE(document.selectPianoRollSequence(first));
    auto* lead = document.selectedPianoRollSequence();
    const auto assetId = makeEntityId();
    lead->setAssetId(assetId);
    REQUIRE(lead->setRootPitch(48));
    const auto noteId = lead->addNote(480, 240, 72, 40);
    const auto copyId = document.duplicatePianoRollSequence(first);
    REQUIRE_FALSE(copyId.empty());
    REQUIRE(copyId != first);
    auto* copy = document.findPianoRollSequence(copyId);
    const auto* original = document.findPianoRollSequence(first);
    REQUIRE(copy != nullptr);
    REQUIRE(original != nullptr);
    REQUIRE(copy->name() == "Lead Copy");
    REQUIRE(copy->assetId() == assetId);
    REQUIRE(copy->rootPitch() == 48);
    REQUIRE(copy->notes().size() == 1);
    REQUIRE(copy->notes().front().id != noteId);
    REQUIRE(copy->notes().front().startTick == 480);
    REQUIRE(copy->notes().front().pitch == 72);
    REQUIRE(copy->notes().front().velocity == 40);
    REQUIRE(copy->setNoteVelocity(copy->notes().front().id, 90));
    REQUIRE(document.findPianoRollSequence(first)->notes().front().velocity == 40);

    const auto third = document.createPianoRollSequence();
    REQUIRE(document.selectPianoRollSequence(copyId));
    REQUIRE(document.removePianoRollSequence(third));
    REQUIRE(document.selectedPianoRollSequenceId() == copyId);
    REQUIRE(document.removePianoRollSequence(first));
    REQUIRE(document.selectedPianoRollSequenceId() == copyId);
    REQUIRE(document.removePianoRollSequence(second));
    REQUIRE_FALSE(document.removePianoRollSequence(copyId));
    REQUIRE(document.pianoRollSequences().size() == 1);

    const auto a = document.createPianoRollSequence();
    const auto b = document.createPianoRollSequence();
    REQUIRE(document.selectPianoRollSequence(a));
    REQUIRE(document.removePianoRollSequence(a));
    REQUIRE(document.selectedPianoRollSequenceId() == b);
}

TEST_CASE("malformed schema 5 piano roll data is rejected")
{
    ProjectDocument document;
    const auto header = schema5Header(document);
    const auto seqId = makeEntityId().value;
    const auto noteId = makeEntityId().value;

    REQUIRE_FALSE(parseProjectJson(header + "\"name\": \"X\" }", {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"ffffffffffffffffffffffffffffffff\", "
                                      "\"sequences\": [{ \"id\": \""
                                      + seqId + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                                "\"notes\": [] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"\", \"assetId\": \"\", \"rootPitch\": 60, \"notes\": [] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 128, "
                                        "\"notes\": [] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": -1, "
                                        "\"notes\": [] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": -1, \"lengthTicks\": 240, \"pitch\": 60, "
                                                 "\"velocity\": 127 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": 0, \"lengthTicks\": 0, \"pitch\": 60, "
                                                 "\"velocity\": 127 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": 0, \"lengthTicks\": 240, \"pitch\": -1, "
                                                 "\"velocity\": 127 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": 0, \"lengthTicks\": 240, \"pitch\": 128, "
                                                 "\"velocity\": 127 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": 0, \"lengthTicks\": 240, \"pitch\": 60, "
                                                 "\"velocity\": 0 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": 0, \"lengthTicks\": 240, \"pitch\": 60, "
                                                 "\"velocity\": 128 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": 0, \"lengthTicks\": 240, \"pitch\": 60, "
                                                 "\"velocity\": 127 }, { \"id\": \""
                                      + noteId + "\", \"startTick\": 240, \"lengthTicks\": 240, \"pitch\": 62, "
                                                 "\"velocity\": 64 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                                      + "\", \"sequences\": [{ \"id\": \"" + seqId
                                      + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                        "\"notes\": [{ \"id\": \""
                                      + noteId + "\", \"startTick\": true, \"lengthTicks\": 240, \"pitch\": 60, "
                                                 "\"velocity\": 127 }] }] } }",
                                  {}).ok);
    REQUIRE_FALSE(parseProjectJson(
        header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId + "\", \"sequences\": [{ \"id\": \"" + seqId
            + "\", \"name\": \"A\", \"assetId\": \"\", \"rootPitch\": 60, \"notes\": [] }, { \"id\": \"" + seqId
            + "\", \"name\": \"B\", \"assetId\": \"\", \"rootPitch\": 60, \"notes\": [] }] } }",
        {}).ok);

    std::string tooMany = header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId + "\", \"sequences\": [";
    for (int i = 0; i <= maxProjectPianoRollSequences; ++i)
    {
        if (i > 0)
            tooMany += ",";
        const auto id = i == 0 ? seqId : makeEntityId().value;
        tooMany += "{ \"id\": \"" + id + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, "
                                         "\"notes\": [] }";
    }
    tooMany += "] } }";
    REQUIRE_FALSE(parseProjectJson(tooMany, {}).ok);

    std::string tooManyNotes = header + "\"pianoRoll\": { \"selectedSequenceId\": \"" + seqId
                               + "\", \"sequences\": [{ \"id\": \"" + seqId
                               + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, \"notes\": [";
    for (int i = 0; i <= maxNotesPerSequence; ++i)
    {
        if (i > 0)
            tooManyNotes += ",";
        tooManyNotes += "{ \"id\": \"" + makeEntityId().value
                        + "\", \"startTick\": 0, \"lengthTicks\": 240, \"pitch\": 60, \"velocity\": 127 }";
    }
    tooManyNotes += "] }] } }";
    REQUIRE_FALSE(parseProjectJson(tooManyNotes, {}).ok);
}

TEST_CASE("missing piano roll asset id survives load and stays silent")
{
    ProjectDocument document;
    auto* sequence = document.selectedPianoRollSequence();
    const auto missing = makeEntityId();
    sequence->setAssetId(missing);
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    const auto parsed = parseProjectJson(serializeProjectJson(document), {});
    REQUIRE(parsed.ok);
    REQUIRE(parsed.document.selectedPianoRollSequence()->assetId() == missing);
    REQUIRE(parsed.document.selectedPianoRollSequence()->notes().size() == 1);

    PatternCompileInput input;
    input.mode = PlaybackMode::PianoRoll;
    auto compiled = compileSnapshot(parsed.document, {}, 48000.0, 1, {}, input);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.pianoRoll.notes.empty());
}

TEST_CASE("piano roll mode plays only the selected persistent sequence")
{
    auto file = essekstudio::tests::writeTempWav("essek-4c-select", 48000.0, 1, 8000,
                                                 [](int, int) { return 0.5f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 8000;
    document.addAsset(asset);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);

    auto* sequenceA = document.selectedPianoRollSequence();
    const auto aId = sequenceA->id();
    sequenceA->setAssetId(asset.id);
    REQUIRE_FALSE(sequenceA->addNote(0, 240, 60, 127).empty());
    const auto bId = document.createPianoRollSequence();
    auto* sequenceB = document.findPianoRollSequence(bId);
    sequenceB->setAssetId(asset.id);
    REQUIRE_FALSE(sequenceB->addNote(240, 240, 72, 127).empty());
    REQUIRE(document.selectPianoRollSequence(aId));

    auto snapA = compileSelectedPiano(document, prepared, 48000.0, 1);
    REQUIRE(snapA.pianoRoll.notes.size() == 1);
    REQUIRE(snapA.pianoRoll.notes.front().noteOnSample == 0);

    REQUIRE(document.selectPianoRollSequence(bId));
    auto snapB = compileSelectedPiano(document, prepared, 48000.0, 2);
    REQUIRE(snapB.pianoRoll.notes.size() == 1);
    REQUIRE(snapB.pianoRoll.notes.front().noteOnSample == 6000);
    file.deleteFile();
}

TEST_CASE("duplicate piano roll sequences render equivalently then independently")
{
    auto file = essekstudio::tests::writeTempWav("essek-4c-dup", 48000.0, 1, 8000,
                                                 [](int, int frame) { return static_cast<float>(frame) / 8000.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 8000;
    document.addAsset(asset);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);

    auto* source = document.selectedPianoRollSequence();
    source->setAssetId(asset.id);
    REQUIRE(source->setRootPitch(60));
    REQUIRE_FALSE(source->addNote(0, 480, 60, 127).empty());
    REQUIRE_FALSE(source->addNote(240, 240, 67, 80).empty());
    const auto sourceId = source->id();
    const auto copyId = document.duplicatePianoRollSequence(sourceId);
    REQUIRE(document.selectPianoRollSequence(sourceId));
    auto snapA = compileSelectedPiano(document, prepared, 48000.0, 1);
    REQUIRE(document.selectPianoRollSequence(copyId));
    auto snapB = compileSelectedPiano(document, prepared, 48000.0, 2);
    const auto mixA = renderBlocks(snapA, 0, 12000, 64);
    const auto mixB = renderBlocks(snapB, 0, 12000, 64);
    requireEqual(mixA.left, mixB.left, 1.0e-6f);

    auto* copy = document.findPianoRollSequence(copyId);
    REQUIRE(copy->setRootPitch(48));
    REQUIRE(document.selectPianoRollSequence(copyId));
    auto snapEdited = compileSelectedPiano(document, prepared, 48000.0, 3);
    REQUIRE(document.selectPianoRollSequence(sourceId));
    auto snapOriginal = compileSelectedPiano(document, prepared, 48000.0, 4);
    const auto mixOriginal = renderBlocks(snapOriginal, 0, 12000, 64);
    const auto mixEdited = renderBlocks(snapEdited, 0, 12000, 64);
    requireEqual(mixA.left, mixOriginal.left, 1.0e-6f);
    REQUIRE(mixEdited.left[100] != Catch::Approx(mixOriginal.left[100]).margin(1.0e-4f));
    file.deleteFile();
}

TEST_CASE("save reload reproduces pitched piano roll audio")
{
    auto file = essekstudio::tests::writeTempWav("essek-4c-reload", 48000.0, 1, 12000,
                                                 [](int, int frame) { return static_cast<float>(frame) / 12000.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = file.getFullPathName().toStdString();
    asset.originalFileName = "reload.wav";
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 12000;
    document.addAsset(asset);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);

    auto* sequence = document.selectedPianoRollSequence();
    sequence->setAssetId(asset.id);
    REQUIRE(sequence->setRootPitch(57));
    REQUIRE_FALSE(sequence->addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(sequence->addNote(240, 480, 64, 64).empty());
    REQUIRE_FALSE(sequence->addNote(0, 480, 67, 100).empty());
    REQUIRE_FALSE(sequence->addNote(480, 1440, 60, 80).empty());

    auto before = compileSelectedPiano(document, prepared, 48000.0, 1);
    const auto mixBefore = renderBlocks(before, 0, 40000, 64);

    auto directory = makeProjectDirectory("essek-4c-audio-rt");
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), document).ok);
    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.selectedPianoRollSequence()->rootPitch() == 57);
    REQUIRE(loaded.document.selectedPianoRollSequence()->notes().size() == 4);
    auto after = compileSelectedPiano(loaded.document, prepared, 48000.0, 2);
    const auto mixAfter = renderBlocks(after, 0, 40000, 64);
    requireEqual(mixBefore.left, mixAfter.left, 1.0e-6f);

    OfflineRenderConfig config;
    config.startTicks = 0;
    config.endTicks = essekstudio::core::musicalTickToTimelineTicks(1920, defaultMilliBpm);
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::PianoRoll;
    OfflineRenderBuffers offline;
    REQUIRE(renderProjectOffline(loaded.document, prepared, config, offline).ok);
    directory.deleteRecursively();
    file.deleteFile();
}

TEST_CASE("live sequence switch keeps captured voices and does not retro-fire")
{
    auto file = essekstudio::tests::writeTempWav("essek-4c-switch", 48000.0, 1, 40000, [](int, int) { return 1.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 40000;
    document.addAsset(asset);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);

    auto* sequenceA = document.selectedPianoRollSequence();
    sequenceA->setAssetId(asset.id);
    REQUIRE_FALSE(sequenceA->addNote(0, 1920, 60, 127).empty());
    auto first = compileSelectedPiano(document, prepared, 48000.0, 1);
    SamplerEngine sampler;
    std::vector<float> left(100, 0.0f);
    std::vector<float> right(100, 0.0f);
    mixGraph(first, sampler, 0, 100, left.data(), right.data());
    const auto peak = left[0];
    REQUIRE(peak == Catch::Approx(1.0f).margin(1.0e-4f));

    const auto bId = document.createPianoRollSequence();
    auto* sequenceB = document.findPianoRollSequence(bId);
    sequenceB->setAssetId(asset.id);
    REQUIRE_FALSE(sequenceB->addNote(0, 240, 72, 127).empty());
    REQUIRE_FALSE(sequenceB->addNote(240, 240, 60, 127).empty());
    REQUIRE(document.selectPianoRollSequence(bId));
    auto switched = compileSelectedPiano(document, prepared, 48000.0, 2);
    mixGraph(switched, sampler, 100, 100, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(peak).margin(1.0e-5f));

    std::vector<float> rest(5816, 0.0f);
    std::vector<float> restRight(5816, 0.0f);
    mixGraph(switched, sampler, 200, 5816, rest.data(), restRight.data());
    REQUIRE(rest[0] == Catch::Approx(peak).margin(1.0e-5f));
    REQUIRE(rest[5799] == Catch::Approx(peak).margin(1.0e-4f));
    REQUIRE(rest[5800] == Catch::Approx(peak * 2.0f).margin(1.0e-4f));
    file.deleteFile();
}

TEST_CASE("persistent piano roll block size and realtime offline remain equivalent")
{
    auto file = essekstudio::tests::writeTempWav("essek-4c-blocks", 48000.0, 1, 8000,
                                                 [](int, int frame) { return static_cast<float>(frame) / 8000.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 8000;
    document.addAsset(asset);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    auto* sequence = document.selectedPianoRollSequence();
    sequence->setAssetId(asset.id);
    REQUIRE(sequence->setRootPitch(57));
    REQUIRE_FALSE(sequence->addNote(0, 960, 60, 127).empty());
    REQUIRE_FALSE(sequence->addNote(240, 480, 64, 64).empty());
    REQUIRE_FALSE(sequence->addNote(0, 1440, 60, 80).empty());
    auto snapshot = compileSelectedPiano(document, prepared);
    const auto reference = renderBlocks(snapshot, 0, 30000, 64);
    for (int block : { 1, 17, 33, 64, 128, 256, 512 })
        requireEqual(reference.left, renderBlocks(snapshot, 0, 30000, block).left, 1.0e-5f);

    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 30000, 128, offline).ok);
    requireEqual(reference.left, offline.left, 1.0e-5f);

    auto file44 = essekstudio::tests::writeTempWav("essek-4c-blocks-44", 44100.0, 1, 4000,
                                                   [](int, int frame) { return static_cast<float>(frame) / 4000.0f; });
    auto decoded44 = decodeWavFile(file44.getFullPathName().toStdString(), makeEntityId());
    ProjectDocument document44;
    essekstudio::core::AudioAsset asset44;
    asset44.id = decoded44.asset.assetId;
    asset44.sourceSampleRate = 44100.0;
    asset44.sourceChannelCount = 1;
    asset44.sourceFrameCount = 4000;
    document44.addAsset(asset44);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared44;
    prepared44.emplace(asset44.id.value, decoded44.asset);
    document44.selectedPianoRollSequence()->setAssetId(asset44.id);
    REQUIRE_FALSE(document44.selectedPianoRollSequence()->addNote(0, 960, 61, 90).empty());
    auto snap44 = compileSelectedPiano(document44, prepared44, 44100.0);
    const auto realtime44 = renderBlocks(snap44, 0, 20000, 33);
    OfflineRenderBuffers offline44;
    REQUIRE(renderOfflineToBuffers(snap44, 0, 20000, 128, offline44).ok);
    requireEqual(realtime44.left, offline44.left, 1.0e-5f);
    file.deleteFile();
    file44.deleteFile();
}

TEST_CASE("persistent piano roll mix path does not grow the CRT heap")
{
#ifdef _MSC_VER
    auto file = essekstudio::tests::writeTempWav("essek-4c-heap", 48000.0, 1, 4000, [](int, int) { return 0.2f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 4000;
    document.addAsset(asset);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    document.selectedPianoRollSequence()->setAssetId(asset.id);
    REQUIRE_FALSE(document.selectedPianoRollSequence()->addNote(0, 1920, 60, 127).empty());
    auto snapshot = compileSelectedPiano(document, prepared);
    SamplerEngine sampler;
    std::vector<float> left(256, 0.0f);
    std::vector<float> right(256, 0.0f);
    mixGraph(snapshot, sampler, 0, 256, left.data(), right.data());
    const auto before = crtHeapUsedBytes();
    REQUIRE(before != static_cast<std::size_t>(-1));
    for (int i = 1; i < 40; ++i)
        mixGraph(snapshot, sampler, static_cast<std::int64_t>(i) * 256, 256, left.data(), right.data());
    const auto after = crtHeapUsedBytes();
    REQUIRE(after == before);
    file.deleteFile();
#else
    SUCCEED("CRT heap watermark is MSVC-only");
#endif
}

TEST_CASE("pattern and song modes ignore persistent piano roll sequences")
{
    auto file = essekstudio::tests::writeTempWav("essek-4c-modes", 48000.0, 1, 8000, [](int, int) { return 0.4f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 8000;
    document.addAsset(asset);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    auto* pattern = document.selectedPattern();
    const auto channel = pattern->addChannel(asset.id);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(document.addPatternClip(pattern->id(), 0, 16).empty());
    document.selectedPianoRollSequence()->setAssetId(asset.id);
    REQUIRE_FALSE(document.selectedPianoRollSequence()->addNote(0, 240, 60, 127).empty());

    PatternCompileInput patternInput;
    patternInput.pattern = pattern;
    patternInput.mode = PlaybackMode::Pattern;
    auto patternSnap = compileSnapshot(document, prepared, 48000.0, 1, {}, patternInput);
    REQUIRE(patternSnap.ok);
    REQUIRE(patternSnap.snapshot.pianoRoll.notes.empty());

    PatternCompileInput songInput;
    songInput.mode = PlaybackMode::Song;
    auto songSnap = compileSnapshot(document, prepared, 48000.0, 2, {}, songInput);
    REQUIRE(songSnap.ok);
    REQUIRE(songSnap.snapshot.pianoRoll.notes.empty());
    file.deleteFile();
}

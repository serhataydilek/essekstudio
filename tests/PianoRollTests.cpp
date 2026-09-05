#include "WavTestSupport.h"

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::defaultNoteLengthTicks;
using essekstudio::core::defaultNoteVelocity;
using essekstudio::core::isValidNoteSpan;
using essekstudio::core::makeEntityId;
using essekstudio::core::maxMusicalTick;
using essekstudio::core::midiPitchName;
using essekstudio::core::PianoRollEditor;
using essekstudio::core::PianoRollSequence;
using essekstudio::core::ProjectDocument;
using essekstudio::core::sampleForMusicalTick;
using essekstudio::core::sampleForPatternStep;
using essekstudio::core::snapDivisionTicks;
using essekstudio::core::snapMusicalTick;
using essekstudio::core::tickForSongStep;
using essekstudio::core::ticksPerBarFourFour;
using essekstudio::core::ticksPerEighth;
using essekstudio::core::ticksPerQuarter;
using essekstudio::core::ticksPerSixteenth;
using essekstudio::core::ticksPerThirtySecond;
using essekstudio::core::MusicalTick;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerEngine;
using essekstudio::engine::serializeProjectJson;

TEST_CASE("musical tick constants match 960 PPQ")
{
    REQUIRE(ticksPerQuarter == 960);
    REQUIRE(ticksPerEighth == 480);
    REQUIRE(ticksPerSixteenth == 240);
    REQUIRE(ticksPerThirtySecond == 120);
    REQUIRE(essekstudio::core::ticksPerSixtyFourth == 60);
    REQUIRE(ticksPerBarFourFour == 3840);
    REQUIRE(snapDivisionTicks(4) == 960);
    REQUIRE(snapDivisionTicks(8) == 480);
    REQUIRE(snapDivisionTicks(16) == 240);
    REQUIRE(snapDivisionTicks(32) == 120);
    REQUIRE(snapDivisionTicks(7) == 0);
}

TEST_CASE("song steps convert to musical ticks")
{
    MusicalTick ticks = -1;
    REQUIRE(tickForSongStep(0, ticks));
    REQUIRE(ticks == 0);
    REQUIRE(tickForSongStep(1, ticks));
    REQUIRE(ticks == 240);
    REQUIRE(tickForSongStep(4, ticks));
    REQUIRE(ticks == 960);
    REQUIRE(tickForSongStep(16, ticks));
    REQUIRE(ticks == 3840);
    REQUIRE_FALSE(tickForSongStep(-1, ticks));
    REQUIRE_FALSE(tickForSongStep(std::numeric_limits<std::int64_t>::max(), ticks));
}

TEST_CASE("musical ticks map to engine samples without swing")
{
    REQUIRE(sampleForMusicalTick(0, 48000, 120000) == 0);
    REQUIRE(sampleForMusicalTick(240, 48000, 120000) == 6000);
    REQUIRE(sampleForMusicalTick(480, 48000, 120000) == 12000);
    REQUIRE(sampleForMusicalTick(960, 48000, 120000) == 24000);
    REQUIRE(sampleForMusicalTick(240, 48000, 120000) == sampleForPatternStep(1, 48000, 120000));
    REQUIRE(sampleForMusicalTick(960, 48000, 120000) == sampleForPatternStep(4, 48000, 120000));
}

TEST_CASE("note span validation rejects overflow and invalid values")
{
    REQUIRE(isValidNoteSpan(0, 1));
    REQUIRE_FALSE(isValidNoteSpan(-1, 240));
    REQUIRE_FALSE(isValidNoteSpan(0, 0));
    REQUIRE_FALSE(isValidNoteSpan(0, -1));
    REQUIRE_FALSE(isValidNoteSpan(maxMusicalTick, 2));
    REQUIRE_FALSE(isValidNoteSpan(std::numeric_limits<MusicalTick>::max(), 1));
}

TEST_CASE("empty piano roll sequence has stable identity and no notes")
{
    PianoRollSequence sequence;
    REQUIRE_FALSE(sequence.id().empty());
    REQUIRE(sequence.name() == "Piano Roll");
    REQUIRE(sequence.assetId().empty());
    REQUIRE(sequence.rootPitch() == 60);
    REQUIRE(sequence.notes().empty());
    PianoRollSequence other;
    REQUIRE(sequence.id() != other.id());
}

TEST_CASE("add note stores exact musical state and unique identities")
{
    PianoRollSequence sequence;
    const auto a = sequence.addNote(0, 240, 60, 127);
    REQUIRE_FALSE(a.empty());
    REQUIRE(sequence.notes().size() == 1);
    REQUIRE(sequence.notes().front().id == a);
    REQUIRE(sequence.notes().front().startTick == 0);
    REQUIRE(sequence.notes().front().lengthTicks == 240);
    REQUIRE(sequence.notes().front().pitch == 60);
    REQUIRE(sequence.notes().front().velocity == 127);
    const auto b = sequence.addNote(0, 240, 60, 127);
    REQUIRE_FALSE(b.empty());
    REQUIRE(a != b);
    REQUIRE(sequence.notes().size() == 2);
}

TEST_CASE("invalid notes are rejected without mutating the sequence")
{
    PianoRollSequence sequence;
    const auto kept = sequence.addNote(0, 240, 60, 127);
    REQUIRE(sequence.addNote(-1, 240, 60, 127).empty());
    REQUIRE(sequence.addNote(0, 0, 60, 127).empty());
    REQUIRE(sequence.addNote(0, 240, -1, 127).empty());
    REQUIRE(sequence.addNote(0, 240, 128, 127).empty());
    REQUIRE(sequence.addNote(0, 240, 60, 0).empty());
    REQUIRE(sequence.addNote(0, 240, 60, 128).empty());
    REQUIRE(sequence.addNote(std::numeric_limits<MusicalTick>::max(), 1, 60, 127).empty());
    REQUIRE(sequence.notes().size() == 1);
    REQUIRE(sequence.notes().front().id == kept);
}

TEST_CASE("move resize and velocity preserve identity")
{
    PianoRollSequence sequence;
    const auto id = sequence.addNote(0, 240, 60, 127);
    REQUIRE(sequence.moveNote(id, 480, 64));
    REQUIRE(sequence.findNote(id)->id == id);
    REQUIRE(sequence.findNote(id)->startTick == 480);
    REQUIRE(sequence.findNote(id)->pitch == 64);
    REQUIRE(sequence.findNote(id)->lengthTicks == 240);
    REQUIRE(sequence.findNote(id)->velocity == 127);
    REQUIRE_FALSE(sequence.moveNote(id, -1, 64));
    REQUIRE_FALSE(sequence.moveNote(id, 480, 128));
    REQUIRE(sequence.findNote(id)->startTick == 480);
    REQUIRE(sequence.findNote(id)->pitch == 64);

    REQUIRE(sequence.resizeNote(id, 960));
    REQUIRE(sequence.findNote(id)->lengthTicks == 960);
    REQUIRE(sequence.findNote(id)->startTick == 480);
    REQUIRE_FALSE(sequence.resizeNote(id, 0));
    REQUIRE(sequence.findNote(id)->lengthTicks == 960);

    REQUIRE(sequence.setNoteVelocity(id, 64));
    REQUIRE(sequence.findNote(id)->velocity == 64);
    REQUIRE_FALSE(sequence.setNoteVelocity(id, 0));
    REQUIRE_FALSE(sequence.setNoteVelocity(id, 128));
    REQUIRE(sequence.findNote(id)->velocity == 64);
}

TEST_CASE("overlapping identical musical notes remain distinct")
{
    PianoRollSequence sequence;
    const auto a = sequence.addNote(0, 960, 60, 100);
    const auto b = sequence.addNote(480, 960, 60, 80);
    const auto c = sequence.addNote(0, 960, 64, 127);
    REQUIRE(sequence.notes().size() == 3);
    REQUIRE(a != b);
    REQUIRE(sequence.findNote(a) != nullptr);
    REQUIRE(sequence.findNote(b) != nullptr);
    REQUIRE(sequence.findNote(c) != nullptr);
}

TEST_CASE("note enumeration is deterministic by start pitch and insertion")
{
    PianoRollSequence sequence;
    const auto late = sequence.addNote(960, 240, 60, 127);
    const auto first = sequence.addNote(0, 240, 64, 127);
    const auto sameA = sequence.addNote(0, 240, 60, 40);
    const auto sameB = sequence.addNote(0, 240, 60, 80);
    const auto ordered = sequence.notesInMusicalOrder();
    REQUIRE(ordered.size() == 4);
    REQUIRE(ordered[0].id == sameA);
    REQUIRE(ordered[1].id == sameB);
    REQUIRE(ordered[2].id == first);
    REQUIRE(ordered[3].id == late);
}

TEST_CASE("midi pitch display uses C4 equals 60")
{
    REQUIRE(midiPitchName(60) == "C4");
    REQUIRE(midiPitchName(61) == "C#4");
    REQUIRE(midiPitchName(69) == "A4");
    REQUIRE(midiPitchName(0) == "C-1");
    REQUIRE(midiPitchName(127) == "G9");
    REQUIRE(midiPitchName(-1).empty());
}

TEST_CASE("editor add select move resize delete and source keep domain authority")
{
    PianoRollEditor editor;
    REQUIRE(editor.snapTicks() == ticksPerSixteenth);
    editor.setSnapTicks(ticksPerQuarter);
    REQUIRE(editor.snapTicks() == ticksPerQuarter);
    const auto id = editor.addNoteAt(100, 60);
    REQUIRE_FALSE(id.empty());
    REQUIRE(editor.selectedNoteId() == id);
    REQUIRE(editor.selectedNote()->startTick == 0);
    REQUIRE(editor.selectedNote()->lengthTicks == ticksPerQuarter);
    REQUIRE(editor.moveSelected(960, 62));
    REQUIRE(editor.selectedNote()->id == id);
    REQUIRE(editor.resizeSelected(480));
    REQUIRE(editor.selectedNote()->lengthTicks == 480);
    REQUIRE(editor.setSelectedVelocity(40));
    const auto asset = makeEntityId();
    editor.setAssetId(asset);
    REQUIRE(editor.sequence().assetId() == asset);
    REQUIRE(editor.removeSelected());
    REQUIRE(editor.sequence().notes().empty());
    REQUIRE(editor.selectedNoteId().empty());
}

TEST_CASE("editor refresh reset clears selection not project notes")
{
    ProjectDocument document;
    const auto assetId = makeEntityId();
    essekstudio::core::AudioAsset asset;
    asset.id = assetId;
    document.addAsset(asset);
    PianoRollEditor editor;
    editor.bind(document);
    editor.setAssetId(assetId);
    REQUIRE_FALSE(editor.addNoteAt(0, 60).empty());
    REQUIRE(editor.sequence().rootPitch() == 60);
    REQUIRE_FALSE(editor.setRootPitch(-1));
    REQUIRE(editor.setRootPitch(48));
    REQUIRE(editor.sequence().rootPitch() == 48);
    REQUIRE(document.selectedPianoRollSequence()->notes().size() == 1);
    editor.resetEditorState();
    REQUIRE(editor.selectedNoteId().empty());
    REQUIRE(document.findAsset(assetId) != nullptr);
    REQUIRE(document.selectedPianoRollSequence()->notes().size() == 1);
    REQUIRE(document.selectedPianoRollSequence()->rootPitch() == 48);
}

TEST_CASE("new project serializes schema 8 piano roll defaults")
{
    ProjectDocument document;
    REQUIRE(document.pianoRollSequences().size() == 1);
    REQUIRE(document.pianoRollSequences().front().name() == "Piano Roll 1");
    REQUIRE(document.pianoRollSequences().front().rootPitch() == 60);
    REQUIRE(document.pianoRollSequences().front().notes().empty());
    REQUIRE(document.pianoRollSequences().front().assetId().empty());
    REQUIRE(document.selectedPianoRollSequenceId() == document.pianoRollSequences().front().id());
    const auto json = serializeProjectJson(document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(json.find("\"pianoRoll\"") != std::string::npos);
    REQUIRE(json.find("\"rootPitch\"") != std::string::npos);
    REQUIRE(json.find("PlaybackMode") == std::string::npos);
}

TEST_CASE("piano roll notes do not affect pattern or song rendering")
{
    auto file = essekstudio::tests::writeTempWav("essek-4a-silent-notes", 48000.0, 1, 8,
                                                 [](int, int) { return 0.1f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 8;
    document.addAsset(asset);
    auto* pattern = document.selectedPattern();
    const auto channel = pattern->addChannel(asset.id);
    REQUIRE(pattern->setStep(channel, 0, true));

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    PatternCompileInput patternInput;
    patternInput.pattern = pattern;
    auto withoutNotes = compileSnapshot(document, prepared, 48000.0, 1, {}, patternInput);
    REQUIRE(withoutNotes.ok);

    PianoRollEditor editor;
    editor.setAssetId(asset.id);
    REQUIRE_FALSE(editor.addNoteAt(0, 60).empty());
    REQUIRE_FALSE(editor.addNoteAt(240, 64).empty());
    auto withNotes = compileSnapshot(document, prepared, 48000.0, 2, {}, patternInput);
    REQUIRE(withNotes.ok);
    REQUIRE(withNotes.snapshot.preparedPattern.events.size() == withoutNotes.snapshot.preparedPattern.events.size());
    REQUIRE(withNotes.snapshot.arrangement.clips.empty());
    REQUIRE(withNotes.snapshot.pianoRoll.notes.empty());

    PatternCompileInput songInput;
    songInput.mode = PlaybackMode::Song;
    auto song = compileSnapshot(document, prepared, 48000.0, 3, {}, songInput);
    REQUIRE(song.ok);
    REQUIRE(song.snapshot.preparedPattern.stepCount == 0);
    REQUIRE(song.snapshot.arrangement.clips.empty());

    std::vector<float> leftA(16, 0.0f);
    std::vector<float> rightA(16, 0.0f);
    std::vector<float> leftB(16, 0.0f);
    std::vector<float> rightB(16, 0.0f);
    float* channelsA[2] = { leftA.data(), rightA.data() };
    float* channelsB[2] = { leftB.data(), rightB.data() };
    SamplerEngine samplerA;
    SamplerEngine samplerB;
    mixPreparedClips(withoutNotes.snapshot, 0, 16, channelsA, 2);
    samplerA.mix(withoutNotes.snapshot, 0, 16, channelsA, 2);
    mixPreparedClips(withNotes.snapshot, 0, 16, channelsB, 2);
    samplerB.mix(withNotes.snapshot, 0, 16, channelsB, 2);
    for (int i = 0; i < 16; ++i)
        REQUIRE(leftA[i] == Catch::Approx(leftB[i]).margin(1.0e-6f));

    OfflineRenderBuffers offlineA;
    OfflineRenderBuffers offlineB;
    REQUIRE(renderOfflineToBuffers(withoutNotes.snapshot, 0, 16, 8, offlineA).ok);
    REQUIRE(renderOfflineToBuffers(withNotes.snapshot, 0, 16, 8, offlineB).ok);
    REQUIRE(offlineA.left == offlineB.left);
    file.deleteFile();
}

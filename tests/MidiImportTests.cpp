#include "WavTestSupport.h"

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/MidiImport.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/SampleWorkflow.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::convertMidiTickToInternal;
using essekstudio::core::defaultMilliBpm;
using essekstudio::core::defaultRootPitch;
using essekstudio::core::makeEntityId;
using essekstudio::core::maxNotesPerSequence;
using essekstudio::core::maxProjectPianoRollSequences;
using essekstudio::core::maxSequenceNameBytes;
using essekstudio::core::MusicalTick;
using essekstudio::core::ProjectDocument;
using essekstudio::core::ProjectHistory;
using essekstudio::core::ticksPerQuarter;
using essekstudio::core::ticksPerSixteenth;
using essekstudio::core::utilityGainMilliDbToLinear;
using essekstudio::engine::applyMidiImport;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::dropSampleToArrangement;
using essekstudio::engine::dropSampleToSelectedPattern;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::filesystemSampleSource;
using essekstudio::engine::importMidiToArrangement;
using essekstudio::engine::importMidiToPianoRoll;
using essekstudio::engine::isSupportedMidiFileName;
using essekstudio::engine::isSupportedMidiPath;
using essekstudio::engine::loadProject;
using essekstudio::engine::MidiImportApplyResult;
using essekstudio::engine::MidiImportDestination;
using essekstudio::engine::MidiImportedNote;
using essekstudio::engine::MidiImportedTrack;
using essekstudio::engine::MidiImportResult;
using essekstudio::engine::MixerEngine;
using essekstudio::engine::musicalTicksFromArrangementX;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::parseMidiFile;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::playlistLaneOriginX;
using essekstudio::engine::rejectMidiToArrangementAudio;
using essekstudio::engine::rejectMidiToChannelRack;
using essekstudio::engine::rejectMidiToMixer;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::saveProject;
using essekstudio::engine::serializeProjectJson;
using essekstudio::engine::SamplerEngine;

namespace {

struct MidiNoteSpec
{
    double on {0};
    double off {1};
    int pitch {60};
    juce::uint8 velocity {100};
    int channel {1};
};

struct MidiTrackSpec
{
    juce::String name;
    std::vector<MidiNoteSpec> notes;
    bool unmatchedOn {false};
    bool orphanOff {false};
    bool velocityZeroOff {false};
};

juce::File writeTempMidi(const std::string& stem,
                         int ppq,
                         const std::vector<MidiTrackSpec>& tracks,
                         int midiType = 1,
                         bool smpte = false)
{
    juce::MidiFile midi;
    if (smpte)
        midi.setSmpteTimeFormat(25, 40);
    else
        midi.setTicksPerQuarterNote(ppq);

    for (const auto& track : tracks)
    {
        juce::MidiMessageSequence sequence;
        if (track.name.isNotEmpty())
            sequence.addEvent(juce::MidiMessage::textMetaEvent(3, track.name), 0);
        for (const auto& note : track.notes)
        {
            sequence.addEvent(juce::MidiMessage::noteOn(note.channel, note.pitch, note.velocity), note.on);
            if (track.velocityZeroOff)
                sequence.addEvent(juce::MidiMessage::noteOn(note.channel, note.pitch, juce::uint8(0)), note.off);
            else
                sequence.addEvent(juce::MidiMessage::noteOff(note.channel, note.pitch), note.off);
        }
        if (track.unmatchedOn)
            sequence.addEvent(juce::MidiMessage::noteOn(1, 64, juce::uint8(90)), 480);
        if (track.orphanOff)
            sequence.addEvent(juce::MidiMessage::noteOff(1, 70), 10);
        midi.addTrack(sequence);
    }

    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
                    .getNonexistentChildFile(stem, ".mid");
    auto stream = file.createOutputStream();
    REQUIRE(stream != nullptr);
    REQUIRE(midi.writeTo(*stream, midiType));
    stream.reset();
    return file;
}

[[nodiscard]] MusicalTick independentConvert(MusicalTick fileTick, std::int64_t filePpq)
{
    const double value = static_cast<double>(fileTick) * 960.0 / static_cast<double>(filePpq);
    return static_cast<MusicalTick>(std::floor(value + 0.5));
}

struct PreparedFixture
{
    juce::File wav;
    ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
};

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem)
{
    PreparedFixture fixture;
    fixture.wav = essekstudio::tests::writeTempWav(stem, 48000.0, 1, frames,
                                                   [level](int, int) { return level; });
    auto decoded = decodeWavFile(fixture.wav.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = fixture.wav.getFullPathName().toStdString();
    asset.originalFileName = fixture.wav.getFileName().toStdString();
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

void prepareDocumentAssets(PreparedFixture& fixture)
{
    for (const auto& asset : fixture.document.assets())
    {
        if (asset.sourcePath.empty() || fixture.prepared.count(asset.id.value) > 0)
            continue;
        auto decoded = decodeWavFile(asset.sourcePath, asset.id);
        REQUIRE(decoded.ok);
        fixture.prepared[asset.id.value] = decoded.asset;
    }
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
        float* channels[2] = {left.data(), right.data()};
        mixer.mix(snapshot, sampler, done, count, channels, 2);
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    return out;
}

[[nodiscard]] const essekstudio::core::PianoRollSequence* firstImported(const ProjectDocument& document)
{
    for (const auto& sequence : document.pianoRollSequences())
    {
        if (!sequence.notes().empty())
            return &sequence;
    }
    return nullptr;
}

} // namespace

TEST_CASE("midi tick conversion uses independent round-half-up")
{
    const std::int64_t ppqs[] = {96, 100, 192, 384, 480, 960, 1920};
    const MusicalTick ticks[] = {0, 1, 2, 48, 96, 100, 120, 192, 240, 384, 480, 960, 1920, 10000, 96000, 960000};

    MusicalTick out = -1;
    REQUIRE(convertMidiTickToInternal(0, 480, out));
    REQUIRE(out == 0);
    REQUIRE(convertMidiTickToInternal(120, 480, out));
    REQUIRE(out == 240);
    REQUIRE(convertMidiTickToInternal(240, 480, out));
    REQUIRE(out == 480);
    REQUIRE(convertMidiTickToInternal(480, 480, out));
    REQUIRE(out == 960);
    REQUIRE(convertMidiTickToInternal(1920, 480, out));
    REQUIRE(out == 3840);
    REQUIRE(convertMidiTickToInternal(480, 960, out));
    REQUIRE(out == 480);
    REQUIRE(convertMidiTickToInternal(480, 1920, out));
    REQUIRE(out == 240);

    for (auto ppq : ppqs)
    {
        MusicalTick previous = 0;
        REQUIRE(convertMidiTickToInternal(0, ppq, previous));
        for (auto tick : ticks)
        {
            MusicalTick converted = 0;
            REQUIRE(convertMidiTickToInternal(tick, ppq, converted));
            REQUIRE(converted == independentConvert(tick, ppq));
            REQUIRE(converted >= previous);
            previous = converted;
        }
    }

    REQUIRE_FALSE(convertMidiTickToInternal(0, 0, out));
    REQUIRE_FALSE(convertMidiTickToInternal(-1, 480, out));
    REQUIRE_FALSE(convertMidiTickToInternal(10, -480, out));
}

TEST_CASE("browser midi extensions are distinct from wav")
{
    REQUIRE(isSupportedMidiFileName("phrase.mid"));
    REQUIRE(isSupportedMidiFileName("phrase.MIDI"));
    REQUIRE(isSupportedMidiFileName("take.midi"));
    REQUIRE_FALSE(isSupportedMidiFileName("kick.wav"));
    REQUIRE_FALSE(isSupportedMidiFileName("notes.txt"));
}

TEST_CASE("480 ppq midi imports to internal 960 ticks")
{
    auto file = writeTempMidi("essek-5e-480", 480, {{ {}, {{120, 240, 60, 100}} }});
    ProjectDocument document;
    const auto before = document.pianoRollSequences().size();
    const auto tempo = document.tempo().milliBpm();
    const auto swing = document.swing().milliPercent();
    auto result = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
    REQUIRE(result.ok);
    REQUIRE(document.pianoRollSequences().size() == before + 1);
    const auto* sequence = firstImported(document);
    REQUIRE(sequence != nullptr);
    REQUIRE(sequence->notes().size() == 1);
    REQUIRE(sequence->notes().front().startTick == 240);
    REQUIRE(sequence->notes().front().lengthTicks == 240);
    REQUIRE(sequence->notes().front().pitch == 60);
    REQUIRE(sequence->notes().front().velocity == 100);
    REQUIRE(sequence->assetId().empty());
    REQUIRE(sequence->rootPitch() == defaultRootPitch);
    REQUIRE(sequence->mixerChannelId() == document.defaultMixerChannelId());
    REQUIRE(document.tempo().milliBpm() == tempo);
    REQUIRE(document.swing().milliPercent() == swing);
    REQUIRE(document.selectedPianoRollSequenceId() == sequence->id());
    REQUIRE(document.pianoRollClips().empty());
    file.deleteFile();
}

TEST_CASE("960 ppq midi conversion is identity")
{
    auto file = writeTempMidi("essek-5e-960", 960, {{ {}, {{240, 720, 64, 77}} }});
    ProjectDocument document;
    auto result = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
    REQUIRE(result.ok);
    const auto* sequence = firstImported(document);
    REQUIRE(sequence != nullptr);
    REQUIRE(sequence->notes().front().startTick == 240);
    REQUIRE(sequence->notes().front().lengthTicks == 480);
    file.deleteFile();
}

TEST_CASE("nontrivial ppq conversion has no cumulative drift")
{
    const std::int64_t ppqs[] = {100, 192, 384, 1920};
    for (auto ppq : ppqs)
    {
        MidiTrackSpec track;
        track.notes.push_back({0, static_cast<double>(ppq), 60, 100});
        track.notes.push_back({static_cast<double>(ppq * 10 + 3), static_cast<double>(ppq * 10 + 17), 61, 80});
        auto file = writeTempMidi("essek-5e-ppq-" + std::to_string(ppq), static_cast<int>(ppq), {track});
        auto parsed = parseMidiFile(file.getFullPathName().toStdString());
        REQUIRE(parsed.ok);
        REQUIRE(parsed.tracks.size() == 1);
        REQUIRE(parsed.tracks.front().notes.size() == 2);
        REQUIRE(parsed.tracks.front().notes[0].startTick == independentConvert(0, ppq));
        REQUIRE(parsed.tracks.front().notes[1].startTick
                == independentConvert(ppq * 10 + 3, ppq));
        const auto expectedOff = independentConvert(ppq * 10 + 17, ppq);
        const auto actualEnd = parsed.tracks.front().notes[1].startTick
                               + parsed.tracks.front().notes[1].lengthTicks;
        const bool collapsed = parsed.tracks.front().notes[1].lengthTicks == 1;
        REQUIRE((actualEnd == expectedOff || collapsed));
        file.deleteFile();
    }
}

TEST_CASE("multiple overlapping and same-pitch midi notes import deterministically")
{
    MidiTrackSpec track;
    track.notes = {
        {0, 480, 60, 100},
        {120, 600, 64, 80},
        {240, 360, 60, 40},
        {50, 90, 72, 127}
    };
    auto file = writeTempMidi("essek-5e-multi", 480, {track});
    auto parsed = parseMidiFile(file.getFullPathName().toStdString());
    REQUIRE(parsed.ok);
    REQUIRE(parsed.tracks.front().notes.size() == 4);
    ProjectDocument document;
    auto applied = applyMidiImport(document, parsed, MidiImportDestination::PianoRollWorkspace, 0);
    REQUIRE(applied.ok);
    const auto* sequence = firstImported(document);
    REQUIRE(sequence->notes().size() == 4);
    file.deleteFile();
}

TEST_CASE("note-on velocity zero is treated as note-off")
{
    MidiTrackSpec track;
    track.velocityZeroOff = true;
    track.notes.push_back({0, 240, 60, 100});
    auto file = writeTempMidi("essek-5e-vel0", 480, {track});
    auto parsed = parseMidiFile(file.getFullPathName().toStdString());
    REQUIRE(parsed.ok);
    REQUIRE(parsed.tracks.front().notes.size() == 1);
    REQUIRE(parsed.tracks.front().notes.front().velocity == 100);
    REQUIRE(parsed.tracks.front().notes.front().lengthTicks == 480);
    for (const auto& note : parsed.tracks.front().notes)
        REQUIRE(note.velocity >= 1);
    file.deleteFile();
}

TEST_CASE("unmatched note-on and orphan note-off are skipped")
{
    MidiTrackSpec track;
    track.unmatchedOn = true;
    track.orphanOff = true;
    track.notes.push_back({120, 240, 60, 100});
    auto file = writeTempMidi("essek-5e-unmatched", 480, {track});
    auto parsed = parseMidiFile(file.getFullPathName().toStdString());
    REQUIRE(parsed.ok);
    REQUIRE(parsed.unmatchedNoteOns >= 1);
    REQUIRE(parsed.orphanNoteOffs >= 1);
    REQUIRE(parsed.tracks.size() == 1);
    REQUIRE(parsed.tracks.front().notes.size() == 1);
    REQUIRE(parsed.tracks.front().notes.front().pitch == 60);
    ProjectDocument document;
    const auto before = document.contents();
    auto applied = applyMidiImport(document, parsed, MidiImportDestination::PianoRollWorkspace, 0);
    REQUIRE(applied.ok);
    REQUIRE(firstImported(document)->notes().size() == 1);
    (void)before;
    file.deleteFile();
}

TEST_CASE("positive midi duration collapsed by conversion becomes one tick")
{
    MidiTrackSpec track;
    track.notes.push_back({1, 2, 60, 100});
    auto file = writeTempMidi("essek-5e-collapse", 1920, {track});
    auto parsed = parseMidiFile(file.getFullPathName().toStdString());
    REQUIRE(parsed.ok);
    REQUIRE(parsed.tracks.front().notes.size() == 1);
    REQUIRE(parsed.tracks.front().notes.front().startTick == 1);
    REQUIRE(parsed.tracks.front().notes.front().lengthTicks == 1);
    file.deleteFile();
}

TEST_CASE("empty midi tracks create no sequence")
{
    std::vector<MidiTrackSpec> tracks(3);
    tracks[0].notes.push_back({0, 240, 60, 90});
    tracks[2].name = "Lead";
    tracks[2].notes.push_back({0, 120, 72, 80});
    auto file = writeTempMidi("essek-5e-tracks", 480, tracks);
    ProjectDocument document;
    const auto before = document.pianoRollSequences().size();
    auto result = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
    REQUIRE(result.ok);
    REQUIRE(result.sequenceIds.size() == 2);
    REQUIRE(document.pianoRollSequences().size() == before + 2);
    REQUIRE(document.findPianoRollSequence(result.sequenceIds[0]) != nullptr);
    REQUIRE(document.findPianoRollSequence(result.sequenceIds[1]) != nullptr);
    REQUIRE(document.findPianoRollSequence(result.sequenceIds[0])->notes().front().pitch == 60);
    REQUIRE(document.findPianoRollSequence(result.sequenceIds[1])->notes().front().pitch == 72);
    REQUIRE(document.findPianoRollSequence(result.sequenceIds[1])->name().find("Lead") != std::string::npos);
    file.deleteFile();
}

TEST_CASE("sequence naming is deterministic and respects the byte limit")
{
    MidiTrackSpec named;
    named.name = "Pads";
    named.notes.push_back({0, 120, 60, 100});
    auto namedFile = writeTempMidi("groove", 480, {named});
    auto parsedNamed = parseMidiFile(namedFile.getFullPathName().toStdString());
    REQUIRE(parsedNamed.fileStem == "groove");
    REQUIRE(essekstudio::engine::importedSequenceName(parsedNamed.fileStem, parsedNamed.tracks.front(), 1)
            == "groove");

    MidiTrackSpec missing;
    missing.notes.push_back({0, 120, 61, 100});
    MidiTrackSpec longName;
    longName.name = juce::String::repeatedString("A", 80) + juce::String::fromUTF8("\xC3\xA9");
    longName.notes.push_back({0, 120, 62, 100});
    auto multi = writeTempMidi("session", 480, {missing, longName});
    auto parsedMulti = parseMidiFile(multi.getFullPathName().toStdString());
    REQUIRE(parsedMulti.tracks.size() == 2);
    const auto first = essekstudio::engine::importedSequenceName(parsedMulti.fileStem, parsedMulti.tracks[0], 2);
    const auto second = essekstudio::engine::importedSequenceName(parsedMulti.fileStem, parsedMulti.tracks[1], 2);
    REQUIRE(first == "session - Track 1");
    REQUIRE(second.size() <= static_cast<std::size_t>(maxSequenceNameBytes));
    REQUIRE_FALSE(second.empty());
    namedFile.deleteFile();
    multi.deleteFile();
}

TEST_CASE("smpte midi is rejected before mutation")
{
    auto file = writeTempMidi("essek-5e-smpte", 480, {{ {}, {{0, 120, 60, 100}} }}, 1, true);
    ProjectDocument document;
    ProjectHistory history;
    const auto before = document.contents();
    const auto dirty = history.isDirty();
    auto parsed = parseMidiFile(file.getFullPathName().toStdString());
    REQUIRE_FALSE(parsed.ok);
    REQUIRE(parsed.error.find("timing") != std::string::npos);
    MidiImportApplyResult applied;
    REQUIRE_FALSE(history.perform(document, "Import MIDI to Piano Roll", [&]
    {
        applied = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
        return applied.ok;
    }));
    REQUIRE_FALSE(applied.ok);
    REQUIRE(history.undoCount() == 0);
    REQUIRE(history.isDirty() == dirty);
    REQUIRE(essekstudio::core::projectContentsEqual(document.contents(), before));
    file.deleteFile();
}

TEST_CASE("capacity failures are atomic")
{
    auto file = writeTempMidi("essek-5e-cap", 480, {{ {}, {{0, 120, 60, 100}} }});
    ProjectDocument document;
    while (static_cast<int>(document.pianoRollSequences().size()) < maxProjectPianoRollSequences)
        REQUIRE_FALSE(document.createPianoRollSequence().empty());
    const auto before = document.contents();
    auto result = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
    REQUIRE_FALSE(result.ok);
    REQUIRE(result.error.find("too many sequences") != std::string::npos);
    REQUIRE(essekstudio::core::projectContentsEqual(document.contents(), before));

    MidiImportResult overflow;
    overflow.ok = true;
    overflow.fileStem = "overflow";
    overflow.filePpq = 960;
    MidiImportedTrack track;
    track.notes.resize(static_cast<std::size_t>(maxNotesPerSequence) + 1);
    overflow.tracks.push_back(track);
    ProjectDocument notesDocument;
    const auto notesBefore = notesDocument.contents();
    auto notesResult = applyMidiImport(notesDocument, overflow, MidiImportDestination::PianoRollWorkspace, 0);
    REQUIRE_FALSE(notesResult.ok);
    REQUIRE(notesResult.error.find("too many notes") != std::string::npos);
    REQUIRE(essekstudio::core::projectContentsEqual(notesDocument.contents(), notesBefore));
    file.deleteFile();
}

TEST_CASE("piano roll midi drop is one history transaction")
{
    auto file = writeTempMidi("phrase", 480, {{ {}, {{0, 240, 60, 100}} }, { {}, {} }, { {}, {{0, 120, 67, 90}} }});
    ProjectDocument document;
    ProjectHistory history;
    const auto beforeCount = document.pianoRollSequences().size();
    MidiImportApplyResult result;
    REQUIRE(history.perform(document, "Import MIDI to Piano Roll", [&]
    {
        result = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
        return result.ok;
    }));
    REQUIRE(history.undoCount() == 1);
    REQUIRE(result.sequenceIds.size() == 2);
    REQUIRE(document.pianoRollSequences().size() == beforeCount + 2);
    REQUIRE(document.pianoRollClips().empty());
    REQUIRE(document.selectedPianoRollSequenceId() == result.sequenceIds.front());
    const auto firstId = result.sequenceIds[0];
    const auto secondId = result.sequenceIds[1];
    const auto firstNote = document.findPianoRollSequence(firstId)->notes().front().id;
    REQUIRE(history.undo(document));
    REQUIRE(document.pianoRollSequences().size() == beforeCount);
    REQUIRE(document.findPianoRollSequence(firstId) == nullptr);
    REQUIRE(history.redo(document));
    REQUIRE(document.findPianoRollSequence(firstId) != nullptr);
    REQUIRE(document.findPianoRollSequence(secondId) != nullptr);
    REQUIRE(document.findPianoRollSequence(firstId)->notes().front().id == firstNote);
    REQUIRE(document.selectedPianoRollSequenceId() == firstId);
    file.deleteFile();
}

TEST_CASE("arrangement piano roll lane midi drop creates clips at the drop tick")
{
    std::vector<MidiTrackSpec> tracks(2);
    tracks[0].notes.push_back({0, 480, 60, 100});
    tracks[1].notes.push_back({0, 120, 72, 90});
    auto file = writeTempMidi("arrange", 480, tracks);
    ProjectDocument document;
    ProjectHistory history;
    const auto dropX = 88;
    const auto startTick = musicalTicksFromArrangementX(dropX, playlistLaneOriginX, 80.0,
                                                        document.tempo().milliBpm());
    REQUIRE(startTick > 0);
    MidiImportApplyResult result;
    REQUIRE(history.perform(document, "Import MIDI to Arrangement", [&]
    {
        result = importMidiToArrangement(document, file.getFullPathName().toStdString(), startTick);
        return result.ok;
    }));
    REQUIRE(history.undoCount() == 1);
    REQUIRE(result.sequenceIds.size() == 2);
    REQUIRE(result.clipIds.size() == 2);
    REQUIRE(document.pianoRollClips().size() == 2);
    for (std::size_t i = 0; i < result.clipIds.size(); ++i)
    {
        const auto* clip = document.findPianoRollClip(result.clipIds[i]);
        const auto* sequence = document.findPianoRollSequence(result.sequenceIds[i]);
        REQUIRE(clip != nullptr);
        REQUIRE(sequence != nullptr);
        REQUIRE(clip->sequenceId == sequence->id());
        REQUIRE(clip->startTick == startTick);
        REQUIRE(clip->lengthTicks == std::max(sequence->endTick(), ticksPerSixteenth));
    }
    REQUIRE(history.undo(document));
    REQUIRE(document.pianoRollClips().empty());
    REQUIRE(history.redo(document));
    REQUIRE(document.pianoRollClips().size() == 2);
    REQUIRE(document.findPianoRollClip(result.clipIds[0])->startTick == startTick);
    file.deleteFile();
}

TEST_CASE("midi drops on invalid targets do not mutate")
{
    auto file = writeTempMidi("essek-5e-invalid", 480, {{ {}, {{0, 120, 60, 100}} }});
    ProjectDocument document;
    const auto before = document.contents();
    REQUIRE_FALSE(rejectMidiToChannelRack().ok);
    REQUIRE_FALSE(rejectMidiToArrangementAudio().ok);
    REQUIRE_FALSE(rejectMidiToMixer().ok);
    REQUIRE_FALSE(dropSampleToSelectedPattern(document,
                                              filesystemSampleSource(file.getFullPathName().toStdString())).ok);
    REQUIRE_FALSE(dropSampleToArrangement(document,
                                          filesystemSampleSource(file.getFullPathName().toStdString()),
                                          0).ok);
    REQUIRE(essekstudio::core::projectContentsEqual(document.contents(), before));
    file.deleteFile();
}

TEST_CASE("imported midi save reload stays schema 8 without the source file")
{
    std::vector<MidiTrackSpec> tracks(2);
    tracks[0].notes.push_back({0, 240, 60, 100});
    tracks[1].notes.push_back({120, 360, 67, 80});
    auto midi = writeTempMidi("portable", 480, tracks);
    auto fixture = makeLevelAsset(64, 0.2f, "essek-5e-save-src");
    auto imported = importMidiToArrangement(fixture.document, midi.getFullPathName().toStdString(), 480);
    REQUIRE(imported.ok);
    for (const auto& id : imported.sequenceIds)
    {
        auto* sequence = fixture.document.findPianoRollSequence(id);
        REQUIRE(sequence != nullptr);
        sequence->setAssetId(fixture.assetId);
    }
    const auto json = serializeProjectJson(fixture.document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(json.find(midi.getFileName().toStdString()) == std::string::npos);
    REQUIRE(json.find(".mid") == std::string::npos);
    midi.deleteFile();
    REQUIRE_FALSE(midi.existsAsFile());

    auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile("essek-5e-proj", ".essekstudio");
    REQUIRE(directory.createDirectory());
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), fixture.document).ok);
    auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.pianoRollSequences().size() == fixture.document.pianoRollSequences().size());
    REQUIRE(loaded.document.pianoRollClips().size() == 2);
    for (std::size_t i = 0; i < imported.sequenceIds.size(); ++i)
    {
        const auto* original = fixture.document.findPianoRollSequence(imported.sequenceIds[i]);
        const auto* restored = loaded.document.findPianoRollSequence(imported.sequenceIds[i]);
        REQUIRE(restored != nullptr);
        REQUIRE(restored->name() == original->name());
        REQUIRE(restored->assetId() == fixture.assetId);
        REQUIRE(restored->rootPitch() == 60);
        REQUIRE(restored->mixerChannelId() == original->mixerChannelId());
        REQUIRE(restored->notes().size() == original->notes().size());
        REQUIRE(restored->notes().front().id == original->notes().front().id);
        REQUIRE(restored->notes().front().startTick == original->notes().front().startTick);
        REQUIRE(restored->notes().front().pitch == original->notes().front().pitch);
        REQUIRE(restored->notes().front().velocity == original->notes().front().velocity);
    }
    directory.deleteRecursively();
    fixture.wav.deleteFile();
}

TEST_CASE("imported midi playback matches a hand-built sequence")
{
    auto file = writeTempMidi("essek-5e-audible", 480, {{ {}, {{0, 240, 60, 100}} }});
    auto imported = makeLevelAsset(64, 0.25f, "essek-5e-audible-src");
    auto result = importMidiToPianoRoll(imported.document, file.getFullPathName().toStdString());
    REQUIRE(result.ok);
    auto* importedSeq = imported.document.findPianoRollSequence(result.sequenceIds.front());
    importedSeq->setAssetId(imported.assetId);
    prepareDocumentAssets(imported);

    auto manual = makeLevelAsset(64, 0.25f, "essek-5e-audible-manual");
    auto* manualSeq = manual.document.selectedPianoRollSequence();
    manualSeq->setAssetId(manual.assetId);
    REQUIRE_FALSE(manualSeq->addNote(0, 480, 60, 100).empty());
    prepareDocumentAssets(manual);

    auto importedMix = renderBlocks(compileDoc(imported, PlaybackMode::PianoRoll), 32, 16);
    auto manualMix = renderBlocks(compileDoc(manual, PlaybackMode::PianoRoll), 32, 16);
    REQUIRE(importedMix.left[0] == Catch::Approx(manualMix.left[0]).margin(1.0e-6f));
    REQUIRE(importedMix.left[8] == Catch::Approx(manualMix.left[8]).margin(1.0e-6f));
    file.deleteFile();
    imported.wav.deleteFile();
    manual.wav.deleteFile();
}

TEST_CASE("imported midi uses mixer fx and is tempo-independent")
{
    auto file = writeTempMidi("essek-5e-fx", 480, {{ {}, {{0, 240, 60, 127}} }});
    auto fixture = makeLevelAsset(32, 0.4f, "essek-5e-fx-src");
    auto result = importMidiToPianoRoll(fixture.document, file.getFullPathName().toStdString());
    REQUIRE(result.ok);
    auto* sequence = fixture.document.findPianoRollSequence(result.sequenceIds.front());
    sequence->setAssetId(fixture.assetId);
    const auto start = sequence->notes().front().startTick;
    REQUIRE(fixture.document.setBpm(90.0));
    REQUIRE(sequence->notes().front().startTick == start);
    REQUIRE(fixture.document.setBpm(120.0));
    const auto gain = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(),
                                                      essekstudio::core::MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(gain, 6000));
    prepareDocumentAssets(fixture);
    auto mix = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll), 8, 8);
    REQUIRE(mix.left[0] == Catch::Approx(0.4f * utilityGainMilliDbToLinear(6000)).margin(0.002f));
    file.deleteFile();
    fixture.wav.deleteFile();
}

TEST_CASE("undo of midi import removes audible contribution")
{
    auto file = writeTempMidi("essek-5e-undo-audio", 480, {{ {}, {{0, 240, 60, 127}} }});
    auto fixture = makeLevelAsset(32, 0.3f, "essek-5e-undo-src");
    ProjectHistory history;
    MidiImportApplyResult imported;
    REQUIRE(history.perform(fixture.document, "Import MIDI to Piano Roll", [&]
    {
        imported = importMidiToPianoRoll(fixture.document, file.getFullPathName().toStdString());
        return imported.ok;
    }));
    REQUIRE(history.perform(fixture.document, "Change Sequence Source", [&]
    {
        fixture.document.findPianoRollSequence(imported.sequenceIds.front())->setAssetId(fixture.assetId);
        return true;
    }));
    prepareDocumentAssets(fixture);
    auto withNotes = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll, 1), 8, 8);
    REQUIRE(std::abs(withNotes.left[0]) > 0.01f);
    REQUIRE(history.undo(fixture.document));
    REQUIRE(history.undo(fixture.document));
    auto silenced = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll, 2), 8, 8);
    REQUIRE(silenced.left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(history.redo(fixture.document));
    REQUIRE(history.redo(fixture.document));
    auto restored = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll, 3), 8, 8);
    REQUIRE(restored.left[0] == Catch::Approx(withNotes.left[0]).margin(1.0e-6f));
    file.deleteFile();
    fixture.wav.deleteFile();
}

TEST_CASE("imported midi realtime and offline renders match")
{
    auto file = writeTempMidi("essek-5e-rt", 480, {{ {}, {{0, 240, 60, 127}} }});
    auto fixture = makeLevelAsset(48, 0.2f, "essek-5e-rt-src");
    auto result = importMidiToPianoRoll(fixture.document, file.getFullPathName().toStdString());
    REQUIRE(result.ok);
    fixture.document.findPianoRollSequence(result.sequenceIds.front())->setAssetId(fixture.assetId);
    prepareDocumentAssets(fixture);
    auto snapshot = compileDoc(fixture, PlaybackMode::PianoRoll);
    auto realtime = renderBlocks(snapshot, 64, 17);
    OfflineRenderBuffers offline;
    REQUIRE(essekstudio::engine::renderOfflineToBuffers(snapshot, 0, 64, 32, offline).ok);
    REQUIRE(realtime.left.size() == offline.left.size());
    for (std::size_t i = 0; i < realtime.left.size(); ++i)
        REQUIRE(realtime.left[i] == Catch::Approx(offline.left[i]).margin(1.0e-6f));
    file.deleteFile();
    fixture.wav.deleteFile();
}

TEST_CASE("song wav export includes imported arrangement midi")
{
    auto file = writeTempMidi("essek-5e-wav", 480, {{ {}, {{0, 240, 60, 127}} }});
    auto fixture = makeLevelAsset(64, 0.35f, "essek-5e-wav-src");
    auto result = importMidiToArrangement(fixture.document, file.getFullPathName().toStdString(), 0);
    REQUIRE(result.ok);
    fixture.document.findPianoRollSequence(result.sequenceIds.front())->setAssetId(fixture.assetId);
    prepareDocumentAssets(fixture);
    OfflineRenderConfig config;
    config.sampleRate = 48000.0;
    config.blockSize = 64;
    config.mode = PlaybackMode::Song;
    config.milliBpm = fixture.document.tempo().milliBpm();
    config.endTicks = essekstudio::core::arrangementEndTicks(fixture.document);
    auto dest = juce::File::getSpecialLocation(juce::File::tempDirectory)
                    .getNonexistentChildFile("essek-5e-export", ".wav");
    const auto exported = exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    auto decoded = decodeWavFile(dest.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    REQUIRE(decoded.asset.frameCount > 0);
    bool heard = false;
    for (std::size_t i = 0; i < decoded.asset.planar.size() && i < 64; ++i)
    {
        if (std::abs(decoded.asset.planar[i]) > 0.01f)
        {
            heard = true;
            break;
        }
    }
    REQUIRE(heard);
    dest.deleteFile();
    file.deleteFile();
    fixture.wav.deleteFile();
}

TEST_CASE("failed midi parse does not create a history entry")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
                    .getNonexistentChildFile("essek-5e-bad", ".mid");
    REQUIRE(file.replaceWithText("not a midi file"));
    ProjectDocument document;
    ProjectHistory history;
    const auto before = document.contents();
    MidiImportApplyResult result;
    REQUIRE_FALSE(history.perform(document, "Import MIDI to Piano Roll", [&]
    {
        result = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
        return result.ok;
    }));
    REQUIRE_FALSE(result.ok);
    REQUIRE(history.undoCount() == 0);
    REQUIRE_FALSE(history.isDirty());
    REQUIRE(essekstudio::core::projectContentsEqual(document.contents(), before));
    file.deleteFile();
}

TEST_CASE("type 0 midi with notes becomes one sequence")
{
    auto file = writeTempMidi("type0", 480, {{ {}, {{0, 240, 62, 111}} }}, 0);
    ProjectDocument document;
    auto result = importMidiToPianoRoll(document, file.getFullPathName().toStdString());
    REQUIRE(result.ok);
    REQUIRE(result.sequenceIds.size() == 1);
    REQUIRE(document.findPianoRollSequence(result.sequenceIds.front())->name() == "type0");
    file.deleteFile();
}

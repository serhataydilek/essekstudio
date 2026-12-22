#include "WavTestSupport.h"

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/core/ShortcutRouter.h>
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
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::makeEntityId;
using essekstudio::core::maxUndoTransactions;
using essekstudio::core::mixerMilliDbToLinear;
using essekstudio::core::MusicalDeleteAction;
using essekstudio::core::ProjectDocument;
using essekstudio::core::ProjectHistory;
using essekstudio::core::resolveMusicalDelete;
using essekstudio::core::resolveShortcut;
using essekstudio::core::samplesToTicks;
using essekstudio::core::ShortcutAction;
using essekstudio::core::ShortcutModifiers;
using essekstudio::core::ShortcutPhysicalKey;
using essekstudio::core::utilityGainMilliDbToLinear;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::dropSampleToArrangement;
using essekstudio::engine::dropSampleToSelectedPattern;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::filesystemSampleSource;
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

void mixGraph(const EngineSnapshot& snapshot, SamplerEngine& sampler, MixerEngine& mixer,
              std::int64_t start, int count, float* left, float* right)
{
    std::fill(left, left + count, 0.0f);
    std::fill(right, right + count, 0.0f);
    float* channels[2] = { left, right };
    mixer.mix(snapshot, sampler, start, count, channels, 2);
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
        mixGraph(snapshot, sampler, mixer, done, count, left.data(), right.data());
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        std::copy(right.begin(), right.begin() + count, out.right.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    return out;
}

} // namespace

TEST_CASE("history undoes and redoes labeled transactions")
{
    ProjectDocument document;
    ProjectHistory history;
    REQUIRE_FALSE(history.canUndo());
    REQUIRE_FALSE(history.canRedo());
    REQUIRE_FALSE(history.isDirty());

    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(100.0); }));
    REQUIRE(history.perform(document, "Change Swing", [&] { return document.setSwingPercent(60.0); }));
    REQUIRE(document.tempo().bpm() == Catch::Approx(100.0));
    REQUIRE(document.swing().percent() == Catch::Approx(60.0));
    REQUIRE(history.undoLabel() == "Undo Change Swing");
    REQUIRE(history.canUndo());
    REQUIRE_FALSE(history.canRedo());

    REQUIRE(history.undo(document));
    REQUIRE(document.swing().percent() == Catch::Approx(50.0));
    REQUIRE(history.undoLabel() == "Undo Change Tempo");
    REQUIRE(history.redoLabel() == "Redo Change Swing");
    REQUIRE(history.undo(document));
    REQUIRE(document.tempo().bpm() == Catch::Approx(120.0));
    REQUIRE_FALSE(history.canUndo());

    REQUIRE(history.redo(document));
    REQUIRE(document.tempo().bpm() == Catch::Approx(100.0));
    REQUIRE(history.redo(document));
    REQUIRE(document.swing().percent() == Catch::Approx(60.0));
}

TEST_CASE("new edit after undo clears redo")
{
    ProjectDocument document;
    ProjectHistory history;
    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(90.0); }));
    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(110.0); }));
    REQUIRE(history.undo(document));
    REQUIRE(history.canRedo());
    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(140.0); }));
    REQUIRE_FALSE(history.canRedo());
    REQUIRE(document.tempo().bpm() == Catch::Approx(140.0));
    REQUIRE(history.undo(document));
    REQUIRE(document.tempo().bpm() == Catch::Approx(90.0));
}

TEST_CASE("history is bounded")
{
    ProjectDocument document;
    ProjectHistory history;
    for (int i = 0; i < static_cast<int>(maxUndoTransactions) + 40; ++i)
    {
        const auto bpm = 80.0 + static_cast<double>(i % 20);
        REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(bpm); }));
    }
    REQUIRE(history.undoCount() == maxUndoTransactions);
    REQUIRE(document.tempo().milliBpm() > 0);
    for (std::size_t i = 0; i < maxUndoTransactions; ++i)
        REQUIRE(history.undo(document));
    REQUIRE_FALSE(history.canUndo());
}

TEST_CASE("dirty state follows saved history position")
{
    ProjectDocument document;
    ProjectHistory history;
    REQUIRE_FALSE(history.isDirty());
    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(128.0); }));
    REQUIRE(history.isDirty());
    history.markSaved();
    REQUIRE_FALSE(history.isDirty());
    REQUIRE(history.perform(document, "Change Swing", [&] { return document.setSwingPercent(66.0); }));
    REQUIRE(history.isDirty());
    REQUIRE(history.undo(document));
    REQUIRE_FALSE(history.isDirty());
    REQUIRE(history.redo(document));
    REQUIRE(history.isDirty());
    history.markSaved();
    REQUIRE_FALSE(history.isDirty());
    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(90.0); }));
    REQUIRE(history.isDirty());
}

TEST_CASE("failed save leaves dirty state")
{
    ProjectDocument document;
    ProjectHistory history;
    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(95.0); }));
    REQUIRE(history.isDirty());
    // A regular file cannot contain a project directory on any platform.
    const juce::TemporaryFile blocker;
    REQUIRE(blocker.getFile().replaceWithText("not a directory"));
    const auto target = blocker.getFile().getChildFile("Blocked.essekstudio");
    const auto saved = saveProject(target.getFullPathName().toStdString(), document);
    REQUIRE_FALSE(saved.ok);
    REQUIRE(history.isDirty());
}

TEST_CASE("note create move delete restore identity")
{
    ProjectDocument document;
    ProjectHistory history;
    auto* sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence != nullptr);
    essekstudio::core::EntityId noteId;
    REQUIRE(history.perform(document, "Add Note", [&]
    {
        noteId = sequence->addNote(0, 240, 60, 100);
        return !noteId.empty();
    }));
    REQUIRE(sequence->findNote(noteId) != nullptr);
    REQUIRE(history.undo(document));
    sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence->findNote(noteId) == nullptr);
    REQUIRE(history.redo(document));
    sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence->findNote(noteId) != nullptr);

    REQUIRE(history.perform(document, "Move Note", [&]
    {
        return sequence->moveNote(noteId, 480, 64);
    }));
    REQUIRE(sequence->findNote(noteId)->startTick == 480);
    REQUIRE(history.undo(document));
    sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence->findNote(noteId)->startTick == 0);
    REQUIRE(history.redo(document));
    sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence->findNote(noteId)->pitch == 64);

    REQUIRE(history.perform(document, "Delete Note", [&] { return sequence->removeNote(noteId); }));
    REQUIRE(sequence->findNote(noteId) == nullptr);
    REQUIRE(history.undo(document));
    sequence = document.selectedPianoRollSequence();
    const auto* restored = sequence->findNote(noteId);
    REQUIRE(restored != nullptr);
    REQUIRE(restored->id == noteId);
    REQUIRE(restored->startTick == 480);
    REQUIRE(restored->pitch == 64);
}

TEST_CASE("drag gesture coalesces to one transaction")
{
    ProjectDocument document;
    ProjectHistory history;
    auto* sequence = document.selectedPianoRollSequence();
    const auto noteId = sequence->addNote(0, 240, 60, 100);
    history.beginGesture(document, "Move Note");
    for (int i = 1; i <= 40; ++i)
        REQUIRE(sequence->moveNote(noteId, static_cast<essekstudio::core::MusicalTick>(i * 10), 60));
    REQUIRE(history.commitGesture(document));
    REQUIRE(history.undoCount() == 1);
    REQUIRE(sequence->findNote(noteId)->startTick == 400);
    REQUIRE(history.undo(document));
    sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence->findNote(noteId)->startTick == 0);
    REQUIRE(history.redo(document));
    sequence = document.selectedPianoRollSequence();
    REQUIRE(sequence->findNote(noteId)->startTick == 400);
}

TEST_CASE("unchanged gesture does not create history")
{
    ProjectDocument document;
    ProjectHistory history;
    history.beginGesture(document, "Move Note");
    REQUIRE(history.commitGesture(document));
    REQUIRE_FALSE(history.canUndo());
    REQUIRE_FALSE(history.isDirty());
}

TEST_CASE("arrangement clip identity is restored")
{
    ProjectDocument document;
    ProjectHistory history;
    const auto patternId = document.selectedPatternId();
    essekstudio::core::EntityId clipId;
    REQUIRE(history.perform(document, "Add Pattern Clip", [&]
    {
        clipId = document.addPatternClip(patternId, 16, 16);
        return !clipId.empty();
    }));
    REQUIRE(history.perform(document, "Move Pattern Clip", [&]
    {
        return document.setPatternClipPlacement(clipId, 32, 8);
    }));
    REQUIRE(document.findPatternClip(clipId)->startStep == 32);
    REQUIRE(history.undo(document));
    REQUIRE(document.findPatternClip(clipId)->startStep == 16);
    REQUIRE(document.findPatternClip(clipId)->lengthSteps == 16);
    REQUIRE(history.perform(document, "Delete Pattern Clip", [&] { return document.removePatternClip(clipId); }));
    REQUIRE(document.findPatternClip(clipId) == nullptr);
    REQUIRE(history.undo(document));
    REQUIRE(document.findPatternClip(clipId) != nullptr);
    REQUIRE(document.findPatternClip(clipId)->id == clipId);

    auto* sequence = document.selectedPianoRollSequence();
    essekstudio::core::EntityId pianoClip;
    REQUIRE(history.perform(document, "Add Piano Roll Clip", [&]
    {
        pianoClip = document.addPianoRollClip(sequence->id(), 0, 960);
        return !pianoClip.empty();
    }));
    REQUIRE(history.perform(document, "Delete Piano Roll Clip", [&]
    {
        return document.removePianoRollClip(pianoClip);
    }));
    REQUIRE(history.undo(document));
    REQUIRE(document.findPianoRollClip(pianoClip) != nullptr);
}

TEST_CASE("pattern channel and step edits restore order")
{
    auto fixture = makeLevelAsset(32, 0.2f, "essek-5d-pattern");
    ProjectHistory history;
    essekstudio::core::EntityId first;
    essekstudio::core::EntityId second;
    REQUIRE(history.perform(fixture.document, "Add Pattern Channel", [&]
    {
        first = fixture.document.selectedPattern()->addChannel(fixture.assetId,
                                                                fixture.document.defaultMixerChannelId());
        return !first.empty();
    }));
    REQUIRE(history.perform(fixture.document, "Add Pattern Channel", [&]
    {
        second = fixture.document.selectedPattern()->addChannel(fixture.assetId,
                                                               fixture.document.defaultMixerChannelId());
        return !second.empty();
    }));
    REQUIRE(history.perform(fixture.document, "Toggle Step", [&]
    {
        return fixture.document.selectedPattern()->toggleStep(first, 0);
    }));
    REQUIRE(fixture.document.selectedPattern()->channels().size() == 2);
    REQUIRE(history.perform(fixture.document, "Remove Pattern Channel", [&]
    {
        return fixture.document.selectedPattern()->removeChannel(first);
    }));
    REQUIRE(fixture.document.selectedPattern()->channels().front().id == second);
    REQUIRE(history.undo(fixture.document));
    REQUIRE(fixture.document.selectedPattern()->channels().front().id == first);
    REQUIRE(fixture.document.selectedPattern()->channels().back().id == second);
    REQUIRE(history.perform(fixture.document, "Rename Pattern", [&]
    {
        return fixture.document.renamePattern(fixture.document.selectedPatternId(), "Kick");
    }));
    REQUIRE(history.undo(fixture.document));
    REQUIRE(fixture.document.selectedPattern()->name() != "Kick");
    fixture.file.deleteFile();
}

TEST_CASE("mixer fader gesture and fx order restore")
{
    ProjectDocument document;
    ProjectHistory history;
    const auto insert = document.defaultMixerChannelId();
    history.beginGesture(document, "Change Mixer Volume");
    REQUIRE(document.setMixerVolume(insert, -3000));
    REQUIRE(document.setMixerVolume(insert, -6000));
    REQUIRE(document.setMixerVolume(insert, -9000));
    REQUIRE(history.commitGesture(document));
    REQUIRE(history.undoCount() == 1);
    REQUIRE(document.findMixerChannel(insert)->volumeMilliDb == -9000);
    REQUIRE(history.undo(document));
    REQUIRE(document.findMixerChannel(insert)->volumeMilliDb == 0);

    REQUIRE(history.perform(document, "Change Mixer Pan", [&] { return document.setMixerPan(insert, 500); }));
    REQUIRE(history.perform(document, "Mute Mixer Channel", [&] { return document.setMixerMute(insert, true); }));
    REQUIRE(history.perform(document, "Solo Mixer Channel", [&] { return document.setMixerSolo(insert, true); }));
    REQUIRE(history.undo(document));
    REQUIRE_FALSE(document.findMixerChannel(insert)->solo);

    essekstudio::core::EntityId gain;
    essekstudio::core::EntityId clip;
    REQUIRE(history.perform(document, "Add FX", [&]
    {
        gain = document.addMixerFxSlot(insert, essekstudio::core::MixerFxType::UtilityGain);
        return !gain.empty();
    }));
    REQUIRE(history.perform(document, "Add FX", [&]
    {
        clip = document.addMixerFxSlot(insert, essekstudio::core::MixerFxType::HardClip);
        return !clip.empty();
    }));
    REQUIRE(document.findMixerChannel(insert)->fxSlots.front().id == gain);
    REQUIRE(history.perform(document, "Reorder FX", [&] { return document.moveMixerFxSlot(insert, clip, 0); }));
    REQUIRE(document.findMixerChannel(insert)->fxSlots.front().id == clip);
    REQUIRE(history.undo(document));
    REQUIRE(document.findMixerChannel(insert)->fxSlots.front().id == gain);
    REQUIRE(history.redo(document));
    REQUIRE(document.findMixerChannel(insert)->fxSlots.front().id == clip);

    REQUIRE(history.perform(document, "Bypass FX", [&] { return document.setMixerFxBypass(insert, gain, true); }));
    REQUIRE(history.perform(document, "Change Utility Gain", [&]
    {
        return document.setUtilityGainMilliDb(gain, 6000);
    }));
    REQUIRE(history.undo(document));
    REQUIRE(document.findMixerFxSlot(gain)->gainMilliDb == 0);
    essekstudio::core::EntityId createdInsert;
    REQUIRE(history.perform(document, "Create Mixer Insert", [&]
    {
        createdInsert = document.createMixerChannel();
        return !createdInsert.empty();
    }));
    REQUIRE(history.undo(document));
    REQUIRE(document.findMixerChannel(createdInsert) == nullptr);
    REQUIRE(history.redo(document));
    REQUIRE(document.findMixerChannel(createdInsert) != nullptr);
}

TEST_CASE("browser drop is one transaction and restores identity")
{
    auto file = essekstudio::tests::writeTempWav("essek-5d-drop", 48000.0, 1, 16,
                                                      [](int, int) { return 0.2f; });
    ProjectDocument document;
    ProjectHistory history;
    auto existing = dropSampleToSelectedPattern(document, filesystemSampleSource(file.getFullPathName().toStdString()));
    REQUIRE(existing.ok);
    const auto beforeAssets = document.assets().size();
    essekstudio::core::EntityId channelId;
    REQUIRE(history.perform(document, "Drop Sample to Channel Rack", [&]
    {
        auto result = dropSampleToSelectedPattern(document, projectAssetSampleSource(existing.assetId));
        channelId = result.createdId;
        return result.ok;
    }));
    REQUIRE(history.undoCount() == 1);
    REQUIRE(document.assets().size() == beforeAssets);
    REQUIRE(document.selectedPattern()->channels().back().id == channelId);
    REQUIRE(history.undo(document));
    REQUIRE(document.selectedPattern()->findChannel(channelId) == nullptr);
    REQUIRE(history.redo(document));
    REQUIRE(document.selectedPattern()->findChannel(channelId) != nullptr);
    REQUIRE(document.selectedPattern()->findChannel(channelId)->assetId == existing.assetId);

    essekstudio::core::EntityId clipId;
    const auto assetsBeforeImport = document.assets().size();
    REQUIRE(history.perform(document, "Import Sample to Arrangement", [&]
    {
        auto result = dropSampleToArrangement(document,
                                                filesystemSampleSource(file.getFullPathName().toStdString()),
                                                0);
        clipId = result.createdId;
        return result.ok;
    }));
    REQUIRE(document.assets().size() == assetsBeforeImport + 1);
    REQUIRE(document.findClip(clipId) != nullptr);
    REQUIRE(history.undo(document));
    REQUIRE(document.findClip(clipId) == nullptr);
    REQUIRE(document.assets().size() == assetsBeforeImport);
    file.deleteFile();
}

TEST_CASE("tempo swing and load clear history")
{
    ProjectDocument first;
    ProjectHistory history;
    REQUIRE(history.perform(first, "Change Tempo", [&] { return first.setBpm(88.0); }));
    REQUIRE(history.canUndo());
    ProjectDocument second;
    history.clear();
    REQUIRE_FALSE(history.canUndo());
    REQUIRE_FALSE(history.isDirty());
    REQUIRE(history.perform(second, "Change Tempo", [&] { return second.setBpm(90.0); }));
    REQUIRE(history.canUndo());
    REQUIRE(second.tempo().bpm() == Catch::Approx(90.0));
}

TEST_CASE("shortcut router mappings and text focus")
{
    ShortcutModifiers control;
    control.control = true;
    ShortcutModifiers controlShift;
    controlShift.control = true;
    controlShift.shift = true;

    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterZ, control, false) == ShortcutAction::Undo);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterZ, controlShift, false) == ShortcutAction::Redo);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterY, control, false) == ShortcutAction::Redo);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterS, control, false) == ShortcutAction::Save);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::Space, {}, false) == ShortcutAction::ToggleTransport);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::Delete, {}, false) == ShortcutAction::Delete);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::Backspace, {}, false) == ShortcutAction::Delete);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::Escape, {}, false) == ShortcutAction::Cancel);

    REQUIRE(resolveShortcut(ShortcutPhysicalKey::Space, {}, true) == ShortcutAction::None);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::Delete, {}, true) == ShortcutAction::None);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::Backspace, {}, true) == ShortcutAction::None);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterZ, control, true) == ShortcutAction::None);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterS, control, true) == ShortcutAction::Save);

    REQUIRE(resolveMusicalDelete(true, essekstudio::core::EditorSurface::PianoRoll, true, true)
            == MusicalDeleteAction::None);
    REQUIRE(resolveMusicalDelete(false, essekstudio::core::EditorSurface::PianoRoll, true, true)
            == MusicalDeleteAction::DeleteSelectedNote);
    REQUIRE(resolveMusicalDelete(false, essekstudio::core::EditorSurface::Arrangement, true, true)
            == MusicalDeleteAction::DeleteSelectedPlaylistClip);
    REQUIRE(resolveMusicalDelete(false, essekstudio::core::EditorSurface::Mixer, true, true)
            == MusicalDeleteAction::None);
}

TEST_CASE("history is not serialized and schema stays 9")
{
    ProjectDocument document;
    ProjectHistory history;
    REQUIRE(history.perform(document, "Change Tempo", [&] { return document.setBpm(111.0); }));
    const auto json = serializeProjectJson(document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(json.find("\"undo\"") == std::string::npos);
    REQUIRE(json.find("\"history\"") == std::string::npos);
    REQUIRE(json.find("\"browser\"") == std::string::npos);
    const auto loaded = parseProjectJson(json, {});
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.tempo().bpm() == Catch::Approx(111.0));
}

TEST_CASE("undo redo mixer gain is audible")
{
    auto fixture = makeLevelAsset(64, 0.4f, "essek-5d-gain");
    ProjectHistory history;
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
    const auto original = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern, 1), 8, 16);
    REQUIRE(history.perform(fixture.document, "Change Mixer Volume", [&]
    {
        return fixture.document.setMixerVolume(fixture.document.defaultMixerChannelId(), -6000);
    }));
    const auto edited = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern, 2), 8, 16);
    REQUIRE(edited.left[0] == Catch::Approx(original.left[0] * mixerMilliDbToLinear(-6000)).margin(0.002f));
    REQUIRE(history.undo(fixture.document));
    const auto undone = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern, 3), 8, 16);
    REQUIRE(undone.left[0] == Catch::Approx(original.left[0]).margin(1.0e-6f));
    REQUIRE(history.redo(fixture.document));
    const auto redone = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern, 4), 8, 16);
    REQUIRE(redone.left[0] == Catch::Approx(edited.left[0]).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("undo redo note edit is audible")
{
    auto fixture = makeLevelAsset(8000, 1.0f, "essek-5d-note");
    ProjectHistory history;
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    essekstudio::core::EntityId noteId;
    REQUIRE(history.perform(fixture.document, "Add Note", [&]
    {
        noteId = sequence->addNote(0, 1920, 60, 127);
        return !noteId.empty();
    }));
    const auto original = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll, 1), 8, 16);
    REQUIRE(history.perform(fixture.document, "Edit Note", [&]
    {
        return sequence->setNoteVelocity(noteId, 1);
    }));
    const auto edited = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll, 2), 8, 16);
    REQUIRE(edited.left[0] == Catch::Approx(original.left[0] / 127.0f).margin(0.002f));
    REQUIRE(history.undo(fixture.document));
    const auto undone = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll, 3), 8, 16);
    REQUIRE(undone.left[0] == Catch::Approx(original.left[0]).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("undo redo fx parameter is audible")
{
    auto fixture = makeLevelAsset(64, 0.5f, "essek-5d-fx");
    ProjectHistory history;
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
    const auto slot = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(),
                                                       essekstudio::core::MixerFxType::UtilityGain);
    REQUIRE(history.perform(fixture.document, "Change Utility Gain", [&]
    {
        return fixture.document.setUtilityGainMilliDb(slot, 6000);
    }));
    const auto edited = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern, 1), 8, 16);
    REQUIRE(edited.left[0] == Catch::Approx(0.5f * utilityGainMilliDbToLinear(6000)).margin(0.002f));
    REQUIRE(history.undo(fixture.document));
    const auto undone = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern, 2), 8, 16);
    REQUIRE(undone.left[0] == Catch::Approx(0.5f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("live undo does not reset voices or retro-fire")
{
    auto fixture = makeLevelAsset(4000, 0.3f, "essek-5d-live");
    ProjectHistory history;
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
    auto first = compileDoc(fixture, PlaybackMode::Pattern, 1);
    SamplerEngine sampler;
    MixerEngine mixer;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(first, sampler, mixer, 0, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    const auto peak = left[0];

    REQUIRE(history.perform(fixture.document, "Change Mixer Volume", [&]
    {
        return fixture.document.setMixerVolume(fixture.document.defaultMixerChannelId(), -6000);
    }));
    auto quieter = compileDoc(fixture, PlaybackMode::Pattern, 2);
    mixGraph(quieter, sampler, mixer, 64, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(0.3f * mixerMilliDbToLinear(-6000)).margin(0.002f));

    REQUIRE(history.undo(fixture.document));
    auto undone = compileDoc(fixture, PlaybackMode::Pattern, 3);
    mixGraph(undone, sampler, mixer, 128, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(peak).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("undo redo remains realtime offline equivalent and exports")
{
    auto fixture = makeLevelAsset(128, 0.15f, "essek-5d-eq");
    ProjectHistory history;
    REQUIRE(history.perform(fixture.document, "Import Sample to Arrangement", [&]
    {
        essekstudio::core::AudioClip clip;
        clip.assetId = fixture.assetId;
        clip.durationTicks = samplesToTicks(128LL, 48000LL);
        fixture.document.addClip(clip);
        return true;
    }));
    REQUIRE(history.perform(fixture.document, "Change Mixer Volume", [&]
    {
        return fixture.document.setMixerVolume(fixture.document.defaultMixerChannelId(), -6000);
    }));
    auto snapshot = compileDoc(fixture, PlaybackMode::Song, 1);
    const auto realtime = renderBlocks(snapshot, 64, 17);
    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 64, 32, offline).ok);
    for (std::size_t i = 0; i < realtime.left.size(); ++i)
        REQUIRE(realtime.left[i] == Catch::Approx(offline.left[i]).margin(1.0e-5f));

    REQUIRE(history.undo(fixture.document));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 2);
    const auto undoneRealtime = renderBlocks(snapshot, 64, 17);
    OfflineRenderBuffers undoneOffline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 64, 32, undoneOffline).ok);
    REQUIRE(undoneRealtime.left[0] == Catch::Approx(undoneOffline.left[0]).margin(1.0e-5f));
    REQUIRE(undoneRealtime.left[0] == Catch::Approx(0.15f).margin(0.002f));

    OfflineRenderConfig config;
    config.endTicks = samplesToTicks(64LL, 48000LL);
    config.mode = PlaybackMode::Song;
    auto dest = juce::File::getSpecialLocation(juce::File::tempDirectory)
                      .getNonexistentChildFile("essek-5d-export", ".wav");
    REQUIRE(exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString()).ok);
    auto decoded = decodeWavFile(dest.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    REQUIRE(decoded.asset.planar[0] == Catch::Approx(0.15f).margin(0.01f));
    dest.deleteFile();
    fixture.file.deleteFile();
}

#include "TempPath.h"
#include "WavTestSupport.h"

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/core/ShortcutRouter.h>
#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/PluginRuntimeHost.h>
#include <essekstudio/engine/ProjectAssets.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/RecentProjects.h>
#include <essekstudio/engine/RecoveryStore.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <thread>
#include <unordered_map>

using namespace essekstudio;

namespace {

struct TempFolder
{
    juce::File root = tests::uniqueTempPath("essek-safety");
    TempFolder() { REQUIRE(root.createDirectory().wasOk()); }
    ~TempFolder() { root.deleteRecursively(); }
    [[nodiscard]] juce::File child(const juce::String& name) const { return root.getChildFile(name); }
};

std::string path(const juce::File& file) { return file.getFullPathName().toStdString(); }

juce::File makeWav(const juce::File& destination, float level, int frames = 32)
{
    const auto temporary = tests::writeTempWav("essek-safety-src", 48000.0, 1, frames,
                                               [level](int, int) { return level; });
    REQUIRE(destination.getParentDirectory().createDirectory().wasOk());
    REQUIRE(temporary.moveFileTo(destination));
    return destination;
}

core::EntityId addSample(core::ProjectDocument& document, const std::string& sourcePath, const std::string& name,
                         std::int64_t frames = 32)
{
    core::AudioAsset asset;
    asset.sourcePath = sourcePath;
    asset.originalFileName = name;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    const auto id = document.addAsset(std::move(asset)).id;
    core::AudioClip clip;
    clip.assetId = id;
    clip.durationTicks = 1000;
    document.addClip(clip);
    return id;
}

core::MixerFxPluginDescriptor instrumentDescriptor()
{
    auto descriptor = engine::makeMockPluginDescriptor();
    descriptor.role = core::PluginRole::Instrument;
    return descriptor;
}

} // namespace

// --- Unsaved changes -------------------------------------------------------

TEST_CASE("assigning changing and removing an instrument counts as unsaved work")
{
    core::ProjectDocument document;
    core::ProjectHistory history;
    const auto id = document.selectedPianoRollSequenceId();

    REQUIRE(history.perform(document, "Assign", [&]
        { return document.findPianoRollSequence(id)->assignInstrument(instrumentDescriptor(), {1, 2}); }));
    REQUIRE(history.isDirty());
    REQUIRE(history.undoCount() == 1);
    history.markSaved();

    history.perform(document, "Bypass", [&]
        { document.findPianoRollSequence(id)->instrument()->slot.bypass = true; return true; });
    REQUIRE(history.isDirty());
    history.markSaved();

    history.perform(document, "Remove", [&]
        { document.findPianoRollSequence(id)->clearInstrument(); return true; });
    REQUIRE(history.isDirty());
    REQUIRE(history.undo(document));
    REQUIRE(document.findPianoRollSequence(id)->instrument().has_value());
}

TEST_CASE("the change token moves with every edit undo and redo")
{
    core::ProjectDocument document;
    core::ProjectHistory history;
    const auto start = history.changeToken();
    history.perform(document, "Tempo", [&] { return document.setBpm(90.0); });
    const auto edited = history.changeToken();
    REQUIRE(edited != start);
    history.undo(document);
    REQUIRE(history.changeToken() == start);
    history.redo(document);
    REQUIRE(history.changeToken() == edited);
}

TEST_CASE("project shortcuts resolve")
{
    using namespace core;
    const ShortcutModifiers control {true, false, false};
    const ShortcutModifiers controlShift {true, true, false};
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterN, control, false) == ShortcutAction::New);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterO, control, false) == ShortcutAction::Open);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterS, controlShift, false) == ShortcutAction::SaveAs);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterS, controlShift, true) == ShortcutAction::SaveAs);
    REQUIRE(resolveShortcut(ShortcutPhysicalKey::LetterN, {}, false) == ShortcutAction::None);
}

TEST_CASE("one plugin that fails to report its settings does not cost the others theirs")
{
    engine::MockHostedProcessorFactory factory;
    engine::PluginRuntimeHost host;
    std::string error;
    const auto descriptor = engine::makeMockPluginDescriptor();
    factory.setAvailable(descriptor, true);
    const core::EntityId broken {"broken"};
    const core::EntityId healthy {"healthy"};
    factory.setCaptureFails(true);
    host.activate(broken, factory.create(descriptor, {}, 48000.0, 512, error), false);
    factory.setCaptureFails(false);
    host.activate(healthy, factory.create(descriptor, {}, 48000.0, 512, error), false);

    std::unordered_map<std::string, std::vector<std::uint8_t>> states;
    REQUIRE_FALSE(host.captureAll({broken, healthy}, states, error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(states.count("broken") == 0);
    REQUIRE(states.count("healthy") == 1);
}

// --- Choosing where to save ------------------------------------------------

TEST_CASE("a typed project name becomes one project folder")
{
    TempFolder temp;
    REQUIRE(engine::projectFolderFromChoice(temp.child("My Song")) == temp.child("My Song.essekstudio"));
    REQUIRE(engine::projectFolderFromChoice(temp.child("v1.2 mix")) == temp.child("v1.2 mix.essekstudio"));
    REQUIRE(engine::projectFolderFromChoice(temp.child("Song.essekstudio")) == temp.child("Song.essekstudio"));
    // Browsing into an existing project folder means that project, not a project inside it.
    const auto inside = temp.child("Song.essekstudio").getChildFile("project.json");
    REQUIRE(engine::projectFolderFromChoice(inside) == temp.child("Song.essekstudio"));
}

// --- Earlier versions ------------------------------------------------------

TEST_CASE("saving keeps earlier versions that can be opened")
{
    TempFolder temp;
    const auto directory = temp.child("Song.essekstudio");
    core::ProjectDocument document;
    document.setBpm(100.0);
    REQUIRE(engine::saveProject(path(directory), document).ok);
    REQUIRE(engine::listProjectVersions(path(directory)).empty());

    document.setBpm(110.0);
    REQUIRE(engine::saveProject(path(directory), document).ok);
    const auto versions = engine::listProjectVersions(path(directory));
    REQUIRE(versions.size() == 1);

    const auto earlier = engine::loadProjectVersion(path(directory), versions.front());
    REQUIRE(earlier.ok);
    REQUIRE(earlier.document.tempo().milliBpm() == 100000);
    REQUIRE(engine::loadProject(path(directory)).document.tempo().milliBpm() == 110000);
}

TEST_CASE("saving without changes adds no version and old versions are limited")
{
    TempFolder temp;
    const auto directory = temp.child("Song.essekstudio");
    core::ProjectDocument document;
    REQUIRE(engine::saveProject(path(directory), document).ok);
    REQUIRE(engine::saveProject(path(directory), document).ok);
    REQUIRE(engine::listProjectVersions(path(directory)).empty());

    for (int i = 0; i < engine::maxProjectVersions + 5; ++i)
    {
        document.setBpm(100.0 + i);
        REQUIRE(engine::saveProject(path(directory), document).ok);
    }
    const auto versions = engine::listProjectVersions(path(directory));
    REQUIRE(static_cast<int>(versions.size()) == engine::maxProjectVersions);
    for (std::size_t i = 1; i < versions.size(); ++i)
        REQUIRE(versions[i - 1].savedAt >= versions[i].savedAt);
    // The newest version is the save just before the current one.
    REQUIRE(engine::loadProjectVersion(path(directory), versions.front()).document.tempo().milliBpm()
            == 100000 + (engine::maxProjectVersions + 3) * 1000);
}

// --- Samples travel with the project ---------------------------------------

TEST_CASE("collected samples let a project move to another place")
{
    TempFolder temp;
    const auto wav = makeWav(temp.child("downloads/kick.wav"), 0.5f);
    const auto directory = temp.child("Song.essekstudio");
    core::ProjectDocument document;
    addSample(document, path(wav), "kick.wav");

    const auto collected = engine::collectProjectAssets(document, {}, path(directory));
    REQUIRE(collected.copied == 1);
    REQUIRE(collected.failed.empty());
    REQUIRE(document.assets().front().sourcePath == "samples/kick.wav");
    REQUIRE(engine::saveProject(path(directory), document).ok);

    REQUIRE(wav.deleteFile());
    const auto moved = temp.child("elsewhere/Song.essekstudio");
    REQUIRE(moved.getParentDirectory().createDirectory().wasOk());
    REQUIRE(directory.moveFileTo(moved));
    const auto loaded = engine::loadProject(path(moved));
    REQUIRE(loaded.ok);
    REQUIRE_FALSE(loaded.document.assets().front().missing);
}

TEST_CASE("collecting keeps different samples with the same name apart and shares equal ones")
{
    TempFolder temp;
    const auto directory = temp.child("Song.essekstudio");
    core::ProjectDocument document;
    addSample(document, path(makeWav(temp.child("a/kick.wav"), 0.5f)), "kick.wav");
    addSample(document, path(makeWav(temp.child("b/kick.wav"), 0.1f)), "kick.wav");
    addSample(document, path(makeWav(temp.child("c/kick.wav"), 0.5f)), "kick.wav");

    const auto collected = engine::collectProjectAssets(document, {}, path(directory));
    REQUIRE(collected.copied == 2);
    const auto& assets = document.assets();
    REQUIRE(assets[0].sourcePath != assets[1].sourcePath);
    REQUIRE(assets[0].sourcePath == assets[2].sourcePath);
    REQUIRE(directory.getChildFile(assets[1].sourcePath).hasIdenticalContentTo(temp.child("b/kick.wav")));

    REQUIRE(engine::collectProjectAssets(document, path(directory), path(directory)).copied == 0);
}

TEST_CASE("save as brings samples stored inside the first project")
{
    TempFolder temp;
    const auto first = temp.child("First.essekstudio");
    const auto second = temp.child("Second.essekstudio");
    core::ProjectDocument document;
    addSample(document, path(makeWav(temp.child("kick.wav"), 0.5f)), "kick.wav");
    engine::collectProjectAssets(document, {}, path(first));

    // The target already holds a different file under the same name.
    makeWav(second.getChildFile("samples/kick.wav"), 0.2f);
    const auto collected = engine::collectProjectAssets(document, path(first), path(second));
    REQUIRE(collected.copied == 1);
    const auto copy = juce::File(engine::resolveAssetPath(path(second), document.assets().front().sourcePath));
    REQUIRE(copy.isAChildOf(second));
    REQUIRE(copy.hasIdenticalContentTo(first.getChildFile("samples/kick.wav")));
}

TEST_CASE("collecting reports a missing sample and does not lose track of it")
{
    TempFolder temp;
    core::ProjectDocument document;
    addSample(document, "samples/gone.wav", "gone.wav");
    const auto collected = engine::collectProjectAssets(document, path(temp.child("A.essekstudio")),
                                                        path(temp.child("B.essekstudio")));
    REQUIRE(collected.copied == 0);
    REQUIRE(collected.failed.size() == 1);
    REQUIRE(document.assets().front().sourcePath
            == path(temp.child("A.essekstudio").getChildFile("samples/gone.wav")));
}

TEST_CASE("undo after collecting still points at the collected samples")
{
    TempFolder temp;
    const auto directory = temp.child("Song.essekstudio");
    core::ProjectDocument document;
    core::ProjectHistory history;
    history.perform(document, "Import", [&]
        { addSample(document, path(makeWav(temp.child("kick.wav"), 0.5f)), "kick.wav"); return true; });
    history.perform(document, "Tempo", [&] { return document.setBpm(90.0); });

    engine::collectProjectAssets(document, {}, path(directory));
    history.adoptAssetPaths(document);
    REQUIRE(history.undo(document));
    REQUIRE(document.assets().front().sourcePath == "samples/kick.wav");
    REQUIRE(history.redo(document));
    REQUIRE(document.assets().front().sourcePath == "samples/kick.wav");
}

TEST_CASE("redoing an import after save as still finds the sample in the first project")
{
    core::ProjectDocument document;
    core::ProjectHistory history;
    core::EntityId id;
    REQUIRE(history.perform(document, "Import", [&]
    {
        core::AudioAsset asset;
        asset.sourcePath = "samples/kick.wav";
        asset.originalFileName = "kick.wav";
        id = document.addAsset(asset).id;
        return true;
    }));
    REQUIRE(history.undo(document));

    history.adoptAssetPaths(document, [](const std::string& stored) { return "/first/" + stored; });

    REQUIRE(history.redo(document));
    REQUIRE(document.findAsset(id)->sourcePath == "/first/samples/kick.wav");
}

TEST_CASE("locating one missing sample finds the others beside it")
{
    TempFolder temp;
    core::ProjectDocument document;
    const auto kick = addSample(document, path(temp.child("old/kick.wav")), "kick.wav");
    const auto snare = addSample(document, path(temp.child("old/snare.wav")), "snare.wav");
    const auto hat = addSample(document, path(temp.child("old/hat.wav")), "hat.wav");
    for (const auto& id : {kick, snare, hat})
        document.markAssetMissing(id, true);

    makeWav(temp.child("new/kick renamed.wav"), 0.5f);
    makeWav(temp.child("new/snare.wav"), 0.4f);
    makeWav(temp.child("new/hat.wav"), 0.3f, 99); // same name, different sound

    const auto result = engine::relocateAsset(document, kick, path(temp.child("new/kick renamed.wav")));
    REQUIRE(result.ok);
    REQUIRE(result.relinked == std::vector<core::EntityId> {kick, snare});
    REQUIRE_FALSE(document.findAsset(kick)->missing);
    REQUIRE_FALSE(document.findAsset(snare)->missing);
    REQUIRE(document.findAsset(hat)->missing);

    makeWav(temp.child("new/text.wav"), 0.1f).replaceWithText("not audio");
    REQUIRE_FALSE(engine::relocateAsset(document, hat, path(temp.child("new/text.wav"))).ok);
    REQUIRE(document.findAsset(hat)->missing);
}

// --- Recovery --------------------------------------------------------------

TEST_CASE("a crashed session can be recovered with its samples and project folder")
{
    TempFolder temp;
    const auto directory = temp.child("Song.essekstudio");
    makeWav(directory.getChildFile("samples/kick.wav"), 0.5f);
    core::ProjectDocument document;
    addSample(document, "samples/kick.wav", "kick.wav");
    document.setBpm(133.0);

    {
        engine::RecoveryStore crashed(temp.child("recovery"));
        std::string error;
        REQUIRE(crashed.write(document, path(directory), error));
    } // destroyed without clear(), like a crash

    engine::RecoveryStore next(temp.child("recovery"));
    const auto entries = next.findAbandoned();
    REQUIRE(entries.size() == 1);
    REQUIRE(entries.front().projectDirectory == path(directory));
    REQUIRE(entries.front().savedAt.toMilliseconds() > 0);

    const auto recovered = next.load(entries.front());
    REQUIRE(recovered.ok);
    REQUIRE(recovered.document.tempo().milliBpm() == 133000);
    REQUIRE_FALSE(recovered.document.assets().front().missing);
    REQUIRE(next.remove(entries.front()));
    REQUIRE(next.findAbandoned().empty());
}

TEST_CASE("a cleared session leaves nothing to recover")
{
    TempFolder temp;
    std::string error;
    {
        engine::RecoveryStore store(temp.child("recovery"));
        REQUIRE(store.write(core::ProjectDocument {}, {}, error));
        store.clear();
    }
    REQUIRE(engine::RecoveryStore(temp.child("recovery")).findAbandoned().empty());
}

TEST_CASE("clearing also cancels an autosave that is still queued or being written")
{
    TempFolder temp;
    {
        engine::RecoveryStore store(temp.child("recovery"));
        for (int i = 0; i < 50; ++i)
        {
            store.writeInBackground(core::ProjectDocument {}, {});
            if (i % 3 == 0)
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            store.clear();
        }
    }
    REQUIRE(engine::RecoveryStore(temp.child("recovery")).findAbandoned().empty());
}

TEST_CASE("background autosaves finish before the store closes and keep the newest state")
{
    TempFolder temp;
    {
        engine::RecoveryStore store(temp.child("recovery"));
        core::ProjectDocument document;
        for (int i = 0; i < 20; ++i)
        {
            document.setBpm(100.0 + i);
            store.writeInBackground(document, {});
        }
    }
    engine::RecoveryStore next(temp.child("recovery"));
    const auto entries = next.findAbandoned();
    REQUIRE(entries.size() == 1);
    REQUIRE(next.load(entries.front()).document.tempo().milliBpm() == 119000);
}

TEST_CASE("work belonging to another running window is never offered")
{
    TempFolder temp;
    std::string error;
    engine::RecoveryStore other(temp.child("recovery"));
    REQUIRE(other.write(core::ProjectDocument {}, {}, error));
    const auto running = other.sessionId();
    engine::RecoveryStore mine(temp.child("recovery"),
                               [running](const juce::String& id) { return id == running; });
    REQUIRE(mine.findAbandoned().empty());
}

TEST_CASE("a damaged recovery copy is reported and kept")
{
    TempFolder temp;
    std::string error;
    {
        engine::RecoveryStore store(temp.child("recovery"));
        REQUIRE(store.write(core::ProjectDocument {}, {}, error));
        temp.child("recovery").getChildFile(store.sessionId()).getChildFile("project.json").replaceWithText("{ broken");
    }
    engine::RecoveryStore next(temp.child("recovery"));
    const auto entries = next.findAbandoned();
    REQUIRE(entries.size() == 1);
    REQUIRE_FALSE(next.load(entries.front()).ok);
    REQUIRE(next.findAbandoned().size() == 1);
}

// --- Recent projects -------------------------------------------------------

TEST_CASE("recent projects are newest first unique limited and survive restarts")
{
    TempFolder temp;
    const auto file = temp.child("recent.json");
    {
        engine::RecentProjects recent(file);
        REQUIRE(recent.list().empty());
        for (int i = 0; i < engine::maxRecentProjects + 3; ++i)
            recent.add(path(temp.child("Song " + juce::String(i))));
        recent.add(path(temp.child("Song 5")));
    }
    engine::RecentProjects recent(file);
    const auto entries = recent.list();
    REQUIRE(static_cast<int>(entries.size()) == engine::maxRecentProjects);
    REQUIRE(entries.front() == path(temp.child("Song 5")));
    REQUIRE(std::count(entries.begin(), entries.end(), entries.front()) == 1);
    recent.remove(entries.front());
    REQUIRE(recent.list().front() != entries.front());

    REQUIRE(file.replaceWithText("not json"));
    REQUIRE(engine::RecentProjects(file).list().empty());
}

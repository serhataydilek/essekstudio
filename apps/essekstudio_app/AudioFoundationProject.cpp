// New, open, save, autosave, recovery and missing samples.

#include "AudioFoundationComponent.h"
#include "Diagnostics.h"

#include <essekstudio/engine/ProjectAssets.h>
#include <essekstudio/engine/ProjectIo.h>

#include <algorithm>

namespace essekstudio::app {
namespace {

constexpr juce::uint32 autosaveIntervalMs = 30000;

[[nodiscard]] juce::String text(const std::string& utf8)
{
    return juce::String::fromUTF8(utf8.c_str());
}

[[nodiscard]] std::string pathOf(const juce::File& file)
{
    return file == juce::File() ? std::string() : file.getFullPathName().toStdString();
}

[[nodiscard]] juce::String projectTitle(const juce::File& directory)
{
    return directory == juce::File() ? juce::String("Untitled") : directory.getFileNameWithoutExtension();
}

[[nodiscard]] juce::String dateAndTime(const juce::Time& time)
{
    return time.formatted("%d %b %Y, %H:%M");
}

[[nodiscard]] juce::String sampleCount(std::size_t count)
{
    return juce::String(static_cast<int>(count)) + (count == 1 ? " sample" : " samples");
}

} // namespace

void AudioFoundationComponent::ask(const juce::String& title,
                                   const juce::String& message,
                                   const juce::StringArray& buttons,
                                   std::function<void(int)> answer)
{
    auto options = juce::MessageBoxOptions()
                       .withIconType(juce::MessageBoxIconType::QuestionIcon)
                       .withTitle(title)
                       .withMessage(message)
                       .withAssociatedComponent(this);
    for (const auto& button : buttons)
        options = options.withButton(button);

    // JUCE numbers the buttons 1, 2, ... and the last one, which Escape also picks, 0.
    questionOpen = true;
    juce::AlertWindow::showAsync(options,
        [safe = juce::Component::SafePointer<AudioFoundationComponent>(this), answer = std::move(answer)](int button)
        {
            if (safe == nullptr)
                return;
            safe->questionOpen = false;
            if (answer != nullptr)
                answer(button);
        });
}

void AudioFoundationComponent::tell(const juce::String& title, const juce::String& message)
{
    logLine(title + " " + message.replace("\n", " "));
    ask(title, message, {"OK"}, {});
}

void AudioFoundationComponent::confirmDiscardThen(std::function<void()> next)
{
    if (questionOpen)
        return;

    if (engine.recording().busy())
    {
        ask("Stop recording?", "A MIDI take is still being recorded. Continuing discards that take.",
            {"Discard take", "Keep recording"},
            [this, next = std::move(next)](int button)
            {
                if (button != 1)
                    return;
                engine.recording().cancelForProject();
                refreshRecording();
                confirmDiscardThen(next);
            });
        return;
    }

    if (engine.consumePluginDirty())
        history.markUnsaved();
    if (!history.isDirty())
    {
        next();
        return;
    }

    ask("Save changes to \"" + projectTitle(lastProjectDirectory) + "\"?",
        "Changes since the last save will be lost if you don't save them.",
        {"Save", "Don't save", "Cancel"},
        [this, next = std::move(next)](int button)
        {
            if (button == 1)
                saveProject(next);
            else if (button == 2)
                next();
        });
}

void AudioFoundationComponent::requestClose(std::function<void()> closeNow)
{
    confirmDiscardThen([this, closeNow = std::move(closeNow)]
    {
        closing = true; // no autosave may follow the clear
        recovery.clear();
        closeNow();
    });
}

void AudioFoundationComponent::adoptDocument(core::ProjectDocument next,
                                             const juce::File& directory,
                                             const juce::String& message,
                                             bool unsaved)
{
    closeAllPluginEditors();
    document = std::move(next);
    pianoRollEditor.bind(document);
    history.clear();
    if (unsaved)
        history.markUnsaved();
    recovery.clear();
    autosavedToken.reset();

    engine.openProject(document, pathOf(directory));
    juce::ignoreUnused(engine.consumePluginDirty()); // loading a plugin is not an edit

    lastProjectDirectory = directory;
    projectPathLabel.setText("Project file: " + (directory == juce::File() ? juce::String("-")
                                                                           : directory.getFullPathName()),
                             juce::dontSendNotification);
    setPersistenceMessage(message);
    logLine(message + ": " + projectTitle(directory));
    modeBox.setSelectedId(1, juce::dontSendNotification);
    pianoRollEditor.resetEditorState();
    syncEditorsFromDocument();
    timeline.repaint();
    channelRack.refreshFromModel();
    playlist.refreshFromModel();
    pianoRoll.refreshFromModel();
    browser.refreshFromModel();
    refreshUndoRedo();
}

void AudioFoundationComponent::newProject()
{
    confirmDiscardThen([this] { adoptDocument({}, {}, "New project", false); });
}

void AudioFoundationComponent::saveProject(std::function<void()> afterwards)
{
    if (lastProjectDirectory != juce::File() && lastProjectDirectory.isDirectory())
        saveProjectTo(lastProjectDirectory, std::move(afterwards));
    else
        saveProjectAs(std::move(afterwards));
}

void AudioFoundationComponent::saveProjectAs(std::function<void()> afterwards)
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }

    const auto folder = lastProjectDirectory != juce::File()
                            ? lastProjectDirectory.getParentDirectory()
                            : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    const auto suggestion = folder.getChildFile(projectTitle(lastProjectDirectory));
    fileChooser = std::make_unique<juce::FileChooser>("Save project as", suggestion);
    // The user types a name. Overwriting is checked below, once the real folder name is known.
    fileChooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [this, afterwards = std::move(afterwards)](const juce::FileChooser& chooser)
        {
            if (chooser.getResult() == juce::File())
                return;
            const auto directory = engine::projectFolderFromChoice(chooser.getResult());
            if (directory != lastProjectDirectory && directory.getChildFile(core::projectFileName).existsAsFile())
            {
                ask("Replace \"" + projectTitle(directory) + "\"?",
                    "A project with this name already exists. If you replace it, the old one stays available "
                    "under Earlier versions.",
                    {"Replace", "Cancel"},
                    [this, directory, afterwards](int button)
                    {
                        if (button == 1)
                            saveProjectTo(directory, afterwards);
                    });
                return;
            }
            saveProjectTo(directory, afterwards);
        });
}

void AudioFoundationComponent::saveProjectTo(const juce::File& directory, std::function<void()> afterwards)
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }

    juce::StringArray warnings;
    std::string pluginError;
    if (!engine.captureHostedPluginState(document, pluginError))
        warnings.add("A plugin did not hand over its current settings, so its last known settings were saved.");

    auto toSave = document;
    const auto collected = engine::collectProjectAssets(toSave, pathOf(lastProjectDirectory), pathOf(directory));
    if (!collected.failed.empty())
        warnings.add(sampleCount(collected.failed.size())
                     + " could not be copied into the project, starting with \""
                     + text(collected.failed.front()) + "\".");

    const auto saved = engine::saveProject(pathOf(directory), toSave);
    if (!saved.ok)
    {
        setPersistenceMessage("Save failed");
        refreshDirtyState();
        tell("The project was not saved.", text(saved.error) + "\n\nYour work is still open. Try Save as with another folder.");
        return;
    }

    for (const auto& asset : toSave.assets())
        document.findAsset(asset.id)->sourcePath = asset.sourcePath;
    if (directory == lastProjectDirectory)
        history.adoptAssetPaths(document);
    else
        history.adoptAssetPaths(document, [former = pathOf(lastProjectDirectory)](const std::string& stored)
            { return engine::resolveAssetPath(former, stored); });
    history.markSaved();
    lastProjectDirectory = directory;
    recovery.clear();
    autosavedToken.reset();
    recentProjects.add(pathOf(directory));
    projectPathLabel.setText("Project file: " + directory.getFullPathName(), juce::dontSendNotification);
    setPersistenceMessage("Saved");
    logLine("Saved " + projectTitle(directory));
    refreshUndoRedo();

    if (!warnings.isEmpty())
    {
        logLine("Saved with a warning: " + warnings.joinIntoString(" ") + " " + text(pluginError));
        ask("Saved, with a warning", warnings.joinIntoString("\n\n"), {"OK"},
            [afterwards = std::move(afterwards)](int) { if (afterwards != nullptr) afterwards(); });
        return;
    }
    if (afterwards != nullptr)
        afterwards();
}

void AudioFoundationComponent::openProject()
{
    confirmDiscardThen([this]
    {
        const auto start = lastProjectDirectory != juce::File() ? lastProjectDirectory.getParentDirectory() : juce::File();
        fileChooser = std::make_unique<juce::FileChooser>("Open project", start, "*.essekstudio");
        fileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [this](const juce::FileChooser& chooser)
            {
                auto directory = chooser.getResult();
                if (directory == juce::File())
                    return;
                if (directory.existsAsFile() && directory.getFileName() == core::projectFileName)
                    directory = directory.getParentDirectory();
                openProjectFolder(directory);
            });
    });
}

void AudioFoundationComponent::openProjectFolder(const juce::File& directory)
{
    auto loaded = engine::loadProject(pathOf(directory));
    if (!loaded.ok)
    {
        const auto versions = engine::listProjectVersions(pathOf(directory));
        if (versions.empty())
        {
            tell("This project could not be opened.", directory.getFullPathName() + "\n\n" + text(loaded.error));
            return;
        }
        ask("This project could not be opened.",
            text(loaded.error) + "\n\nThe version from " + dateAndTime(versions.front().savedAt) + " may still work.",
            {"Open that version", "Cancel"},
            [this, directory, versions](int button)
            {
                if (button == 1)
                    openProjectVersion(directory, versions.front());
            });
        return;
    }
    recentProjects.add(pathOf(directory));
    adoptDocument(std::move(loaded.document), directory, "Opened", false);
    offerToLocateMissingSamples();
}

void AudioFoundationComponent::openProjectVersion(const juce::File& directory, const engine::ProjectVersion& version)
{
    auto loaded = engine::loadProjectVersion(pathOf(directory), version);
    if (!loaded.ok)
    {
        tell("This version could not be opened.", text(loaded.error));
        return;
    }
    adoptDocument(std::move(loaded.document), directory,
                  "Opened the version from " + dateAndTime(version.savedAt) + ". Save to keep it", true);
    offerToLocateMissingSamples();
}

void AudioFoundationComponent::showProjectMenu()
{
    enum { newItem = 1, openItem, saveItem, saveAsItem, locateItem, logItem, recentItems = 100, versionItems = 200 };

    const auto recent = recentProjects.list();
    juce::PopupMenu recentMenu;
    for (std::size_t i = 0; i < recent.size(); ++i)
    {
        const juce::File directory(text(recent[i]));
        recentMenu.addItem(recentItems + static_cast<int>(i),
                           projectTitle(directory) + "  (" + directory.getParentDirectory().getFullPathName() + ")",
                           directory.isDirectory());
    }

    const auto directory = lastProjectDirectory;
    const auto versions = directory == juce::File() ? std::vector<engine::ProjectVersion> {}
                                                    : engine::listProjectVersions(pathOf(directory));
    juce::PopupMenu versionMenu;
    for (std::size_t i = 0; i < versions.size(); ++i)
        versionMenu.addItem(versionItems + static_cast<int>(i), dateAndTime(versions[i].savedAt));

    const auto anyMissing = std::any_of(document.assets().begin(), document.assets().end(),
                                        [](const core::AudioAsset& asset) { return asset.missing; });
    juce::PopupMenu menu;
    menu.addItem(newItem, "New project (Ctrl+N)");
    menu.addItem(openItem, "Open... (Ctrl+O)");
    menu.addSubMenu("Open recent", recentMenu, !recent.empty());
    menu.addSeparator();
    menu.addItem(saveItem, "Save (Ctrl+S)");
    menu.addItem(saveAsItem, "Save as... (Ctrl+Shift+S)");
    menu.addSubMenu("Earlier versions", versionMenu, !versions.empty());
    menu.addSeparator();
    menu.addItem(locateItem, "Locate missing samples...", anyMissing);
    menu.addItem(logItem, "Show log folder");

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(projectMenuButton),
        [safe = juce::Component::SafePointer<AudioFoundationComponent>(this), recent, versions, directory](int choice)
        {
            if (safe == nullptr || choice == 0)
                return;
            switch (choice)
            {
                case newItem: safe->newProject(); return;
                case openItem: safe->openProject(); return;
                case saveItem: safe->saveProject(); return;
                case saveAsItem: safe->saveProjectAs(); return;
                case locateItem: safe->locateMissingSample(); return;
                case logItem: logFolder().revealToUser(); return;
                default: break;
            }
            const auto recentIndex = static_cast<std::size_t>(choice - recentItems);
            const auto versionIndex = static_cast<std::size_t>(choice - versionItems);
            if (choice >= versionItems && versionIndex < versions.size())
                safe->confirmDiscardThen([component = safe.getComponent(), directory, version = versions[versionIndex]]
                    { component->openProjectVersion(directory, version); });
            else if (choice < versionItems && recentIndex < recent.size())
                safe->confirmDiscardThen([component = safe.getComponent(), chosen = juce::File(text(recent[recentIndex]))]
                    { component->openProjectFolder(chosen); });
        });
}

void AudioFoundationComponent::offerToLocateMissingSamples()
{
    const auto count = std::count_if(document.assets().begin(), document.assets().end(),
                                     [](const core::AudioAsset& asset) { return asset.missing; });
    if (count == 0)
        return;
    ask(sampleCount(static_cast<std::size_t>(count)) + " could not be found",
        "The files were moved, renamed or deleted, so they will be silent. Locate one of them "
        "and essekstudio looks for the others in the same folder.",
        {"Locate", "Not now"},
        [this](int button) { if (button == 1) locateMissingSample(); });
}

void AudioFoundationComponent::locateMissingSample()
{
    const auto& assets = document.assets();
    const auto missing = std::find_if(assets.begin(), assets.end(),
                                      [](const core::AudioAsset& asset) { return asset.missing; });
    if (missing == assets.end())
        return;

    const auto assetId = missing->id;
    fileChooser = std::make_unique<juce::FileChooser>("Where is \"" + text(missing->originalFileName) + "\"?",
                                                      lastProjectDirectory == juce::File()
                                                          ? juce::File() : lastProjectDirectory.getParentDirectory(),
                                                      "*.wav");
    fileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, assetId](const juce::FileChooser& chooser)
        {
            const auto file = chooser.getResult();
            if (file == juce::File())
                return;
            engine::RelocateAssetResult result;
            history.perform(document, "Locate Samples", [&]
            {
                result = engine::relocateAsset(document, assetId, pathOf(file));
                return result.ok;
            });
            if (!result.ok)
            {
                tell("That file could not be used.", text(result.error));
                return;
            }
            publishDocument();
            for (const auto& id : result.relinked)
                engine.prepareAsset(id, document.findAsset(id)->sourcePath);
            setPersistenceMessage("Found " + sampleCount(result.relinked.size()));
            browser.refreshFromModel();
            refreshUndoRedo();
            offerToLocateMissingSamples();
        });
}

void AudioFoundationComponent::autosave()
{
    if (closing || history.gestureActive())
        return;
    if (const auto error = recovery.takeError(); !error.empty())
    {
        setPersistenceMessage("Autosave failed: " + text(error));
        logLine("Autosave failed: " + text(error));
        autosavedToken.reset();
    }

    if (!history.isDirty())
    {
        if (autosavedToken.has_value())
        {
            recovery.clear();
            autosavedToken.reset();
        }
        pluginEditsPending = false;
        return;
    }

    const auto now = juce::Time::getMillisecondCounter();
    if (autosavedAt != 0 && now - autosavedAt < autosaveIntervalMs)
        return;

    // Reading plugin settings interrupts their sound, so while music plays the last known settings
    // are used and the current ones follow once playback stops.
    const bool playing = engine.snapshotStatus().transport.state == engine::TransportState::playing;
    const bool edited = autosavedToken != history.changeToken();
    if (!edited && (playing || !pluginEditsPending))
        return;

    auto copy = document;
    if (!playing)
    {
        std::string error;
        if (!engine.captureHostedPluginState(copy, error))
            logLine("Autosave used older plugin settings: " + text(error));
        pluginEditsPending = false;
    }
    recovery.writeInBackground(std::move(copy), pathOf(lastProjectDirectory));
    autosavedToken = history.changeToken();
    autosavedAt = now;
}

void AudioFoundationComponent::offerRecovery()
{
    const auto entries = recovery.findAbandoned();
    if (entries.empty())
        return;

    const auto entry = entries.front();
    const auto title = projectTitle(juce::File(text(entry.projectDirectory)));
    auto message = "essekstudio did not close properly. Unsaved work on \"" + title + "\" from "
                 + dateAndTime(entry.savedAt) + " was kept.";
    if (entries.size() > 1)
        message += "\n\nOlder unsaved work was also kept. You will be asked about it next time.";
    logLine("Found unsaved work from a session that did not close properly");

    ask("Recover unsaved work?", message, {"Recover", "Delete it", "Not now"}, [this, entry, title](int button)
    {
        if (button == 1)
            recoverSession(entry);
        else if (button == 2)
            ask("Delete the unsaved work on \"" + title + "\"?", "This cannot be undone.", {"Delete", "Keep it"},
                [this, entry](int confirmed) { if (confirmed == 1) recovery.remove(entry); });
    });
}

void AudioFoundationComponent::recoverSession(const engine::RecoveryStore::Entry& entry)
{
    auto loaded = recovery.load(entry);
    if (!loaded.ok)
    {
        tell("The unsaved work could not be read.",
             text(loaded.error) + "\n\nIt was kept in " + engine::RecoveryStore::defaultFolder().getFullPathName());
        return;
    }

    const auto directory = entry.projectDirectory.empty() ? juce::File() : juce::File(text(entry.projectDirectory));
    adoptDocument(std::move(loaded.document), directory, "Recovered. Save to keep it", true);

    // Keep the old copy until this session has its own.
    std::string error;
    if (recovery.write(document, pathOf(directory), error))
    {
        autosavedToken = history.changeToken();
        recovery.remove(entry);
    }
    offerToLocateMissingSamples();
}

}

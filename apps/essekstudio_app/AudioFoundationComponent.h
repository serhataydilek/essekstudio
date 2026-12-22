#pragma once

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/core/ShortcutRouter.h>
#include <essekstudio/engine/AudioEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/RecentProjects.h>
#include <essekstudio/engine/RecoveryStore.h>

#include "ChannelRackComponent.h"
#include "PlaylistComponent.h"
#include "PianoRollComponent.h"
#include "MixerComponent.h"
#include "BrowserComponent.h"

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>

namespace essekstudio::app {

class TimelineLaneComponent final : public juce::Component,
                                    public juce::DragAndDropTarget
{
public:
    TimelineLaneComponent(engine::AudioEngine& audioEngine,
                          core::ProjectDocument& projectDocument,
                          core::ProjectHistory& history);

    void paint(juce::Graphics& graphics) override;
    void setPlayheadSeconds(double seconds);
    void setPixelsPerSecond(double pixels);

    bool isInterestedInDragSource(const SourceDetails& details) override;
    void itemDragEnter(const SourceDetails& details) override;
    void itemDragMove(const SourceDetails& details) override;
    void itemDragExit(const SourceDetails& details) override;
    void itemDropped(const SourceDetails& details) override;

    std::function<void(core::EntityId)> onClipDropped;

private:
    engine::AudioEngine& engine;
    core::ProjectDocument& document;
    core::ProjectHistory& history;
    double playheadSeconds {0.0};
    double pixelsPerSecond {80.0};
    bool dropArmed {false};
    int dropPreviewX {-1};
};

class AudioFoundationComponent final : public juce::Component,
                                       public juce::DragAndDropContainer,
                                       private juce::Timer
{
public:
    explicit AudioFoundationComponent(engine::AudioEngine& audioEngine);
    ~AudioFoundationComponent() override;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void parentHierarchyChanged() override { refreshDirtyState(); } // names the window

    // Asks about unsaved work first. closeNow runs only if the user agrees to close.
    void requestClose(std::function<void()> closeNow);
    // Offers work left behind by a session that crashed. Call once the window is visible.
    void offerRecovery();

private:
    void timerCallback() override;
    void refreshStatus();
    void refreshRecording();
    void toggleRecording();
    bool recordingUiBusy {false};
    void importWav();
    void applyClipEdits();
    void syncEditorsFromDocument();
    void ask(const juce::String& title, const juce::String& message, const juce::StringArray& buttons,
             std::function<void(int)> answer);
    void tell(const juce::String& title, const juce::String& message);
    void confirmDiscardThen(std::function<void()> next);
    void adoptDocument(core::ProjectDocument next, const juce::File& directory, const juce::String& message,
                       bool unsaved);
    void newProject();
    void saveProject(std::function<void()> afterwards = {});
    void saveProjectAs(std::function<void()> afterwards = {});
    void saveProjectTo(const juce::File& directory, std::function<void()> afterwards);
    void openProject();
    void openProjectFolder(const juce::File& directory);
    void openProjectVersion(const juce::File& directory, const engine::ProjectVersion& version);
    void showProjectMenu();
    void offerToLocateMissingSamples();
    void locateMissingSample();
    void autosave();
    void recoverSession(const engine::RecoveryStore::Entry& entry);
    void exportWav();
    void applyTempo();
    void applySwing();
    void publishDocument();
    void setExportProgress(std::int64_t renderedFrames, std::int64_t totalFrames);
    void finishExport(const engine::OfflineRenderResult& result, const juce::String& destinationPath);
    void setPersistenceMessage(const juce::String& message);
    void syncClipMixerChoices();
    void showWorkspace(int page);
    void prepareImportedAsset(const core::EntityId& assetId);
    void undoEdit();
    void redoEdit();
    void refreshUndoRedo();
    void refreshDirtyState();
    void handleGlobalShortcut(core::ShortcutAction action);
    void deleteInFocusedEditor();
    void cancelActiveGesture();
    [[nodiscard]] bool isTextInputFocused() const;
    [[nodiscard]] core::EditorSurface currentEditorSurface() const noexcept;
    void suppressChromeKeyboardFocus();
    void rebuildMidiDeviceChoices();
    void applyMidiFromBox();
    void showPluginChooser(bool instrument = false);
    void addVst3Instrument(const core::MixerFxPluginDescriptor& descriptor);
    void addVst3Effect(const core::MixerFxPluginDescriptor& descriptor);
    void openPluginEditor(const core::EntityId& slotId);
    void closePluginEditor(const core::EntityId& slotId);
    void closeAllPluginEditors();
    void recoverPlugin(const core::EntityId& slotId);
    void refreshPluginEditors();

    engine::AudioEngine& engine;
    core::ProjectDocument document;
    core::ProjectHistory history;
    core::PianoRollEditor pianoRollEditor;
    juce::Label title;
    juce::Label deviceLabel;
    juce::Label typeLabel;
    juce::Label sampleRateLabel;
    juce::Label bufferLabel;
    juce::Label statusLabel;
    juce::Label cpuLabel;
    juce::Label xrunLabel;
    juce::Label availableTypesLabel;
    juce::Label preferencesLabel;
    juce::Label transportStateLabel;
    juce::Label transportTimeLabel;
    juce::Label transportSamplesLabel;
    juce::Label errorLabel;
    juce::Label projectStatusLabel;
    juce::Label projectPathLabel;
    juce::Label persistenceLabel;
    juce::Label importStatusLabel;
    juce::Label assetLabel;
    juce::Label samplerLabel;
    juce::Label meterCaption;
    juce::TextButton recordButton {"Record"};
    juce::ToggleButton recordArmButton {"Arm selected sequence"};
    juce::Label recordingLabel;
    juce::TextButton playButton { "Play" };
    juce::TextButton stopButton { "Stop" };
    juce::TextButton returnButton { "Return to Start" };
    juce::TextButton triggerSamplerButton { "Trigger Sample" };
    juce::Label bpmCaption;
    juce::TextEditor bpmEditor;
    juce::Label swingCaption;
    juce::TextEditor swingEditor;
    juce::Label modeCaption;
    juce::ComboBox modeBox;
    juce::Label midiCaption;
    juce::ComboBox midiBox;
    juce::TextButton midiRefreshButton { "Refresh" };
    juce::TextButton midiPanicButton { "Panic" };
    juce::Label midiActivity;
    juce::Label midiSourceLabel;
    juce::ToggleButton toneButton { "Test Tone" };
    juce::TextButton restartButton { "Restart Audio" };
    juce::TextButton closeAudioButton { "Close Audio" };
    juce::TextButton reopenButton { "Reopen Audio" };
    juce::TextButton settingsButton { "Audio Settings" };
    juce::TextButton importButton { "Import WAV" };
    juce::TextButton saveProjectButton { "Save Project" };
    juce::TextButton openProjectButton { "Open Project" };
    juce::TextButton projectMenuButton { "Project..." };
    juce::TextButton undoButton { "Undo" };
    juce::TextButton redoButton { "Redo" };
    juce::TextButton exportWavButton { "Export WAV" };
    juce::ComboBox exportRateBox;
    juce::Label exportRateCaption;
    juce::Label exportStatusLabel;
    juce::Label startCaption;
    juce::Label offsetCaption;
    juce::Label durationCaption;
    juce::Label gainCaption;
    juce::Label panCaption;
    juce::Label mixerCaption;
    juce::Label loopLengthCaption;
    juce::TextEditor startEditor;
    juce::TextEditor offsetEditor;
    juce::TextEditor durationEditor;
    juce::TextEditor gainEditor;
    juce::Slider panSlider;
    juce::ComboBox mixerBox;
    juce::ToggleButton loopButton { "Loop" };
    juce::TextEditor loopLengthEditor;
    juce::TextButton applyClipButton { "Apply Clip" };
    juce::Component meterBar;
    TimelineLaneComponent timeline;
    PlaylistComponent playlist;
    ChannelRackComponent channelRack;
    PianoRollComponent pianoRoll;
    MixerComponent mixer;
    BrowserComponent browser;
    juce::TextButton showBrowserButton { ">" };
    int browserWidth {228};
    bool browserCollapsed {false};
    juce::TextButton arrangementTab { "Arrangement" };
    juce::TextButton pianoRollTab { "Piano Roll" };
    juce::TextButton mixerTab { "Mixer" };
    int workspacePage {0};
    juce::AudioDeviceSelectorComponent deviceSelector;
    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::File lastProjectDirectory;
    engine::RecoveryStore recovery {engine::RecoveryStore::defaultFolder()};
    engine::RecentProjects recentProjects {engine::RecentProjects::defaultFile()};
    std::optional<std::uint64_t> autosavedToken; // the state the recovery copy holds
    juce::uint32 autosavedAt {0};
    bool pluginEditsPending {false};
    bool questionOpen {false};
    bool closing {false};
    juce::String loggedDeviceState;
    juce::String persistenceMessage;
    float displayedPeak {0.0f};
    bool settingsVisible {false};
    bool exportRateInitialised {false};
    bool exportRunning {false};
    bool rebuildingClipMixer {false};
    bool rebuildingMidi {false};
    std::vector<std::string> midiDeviceIdentifiers;
    std::uint64_t lastMidiActivity {0};
    float midiActivityLevel {0.0f};
    std::shared_ptr<std::atomic<bool>> exportCancel;
    std::thread exportThread;
    juce::Component::SafePointer<juce::DialogWindow> pluginChooser;
    std::unordered_map<std::string, std::unique_ptr<juce::DocumentWindow>> pluginEditors;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioFoundationComponent)
};

}

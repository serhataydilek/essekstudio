#pragma once

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/AudioStatus.h>
#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/LiveMidi.h>
#include <essekstudio/engine/MidiRecording.h>
#include <essekstudio/engine/PreparedAsset.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/SnapshotMailbox.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/PluginCatalog.h>
#include <essekstudio/engine/PluginRuntimeHost.h>
#include <essekstudio/engine/Vst3HostedProcessor.h>
#include <essekstudio/engine/HostPlayHead.h>
#include <essekstudio/engine/TestToneRenderer.h>
#include <essekstudio/engine/TransportClock.h>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace essekstudio::engine {

class AudioEngine final : private juce::AudioIODeviceCallback,
                          private juce::ChangeListener,
                          private juce::AsyncUpdater
{
public:
    AudioEngine();
    ~AudioEngine() override;

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    void initialise();
    void shutdown();
    void restartAudio();
    void closeAudioOutput();
    void reopenAudioOutput();

    void setToneEnabled(bool shouldEnable) noexcept;
    [[nodiscard]] bool toneEnabled() const noexcept;

    [[nodiscard]] MidiRecording& recording() noexcept { return midiRecording; }
    bool armRecording(const core::EntityId& sequenceId);
    bool beginRecording();
    bool commitRecording(core::ProjectDocument& document, core::ProjectHistory& history, std::string& error);
    bool injectNoteAtSample(LiveMidiEvent event, std::int64_t sample) noexcept { return midiInput.injectNoteAtSample(event, sample); }
    void play() noexcept;
    void stop() noexcept;
    void returnToStart() noexcept;
    void triggerSamplerNow() noexcept;

    void refreshMidiInputs();
    bool selectMidiInput(const std::string& deviceIdentifier);
    void disableMidiInput();
    void panicLiveMidi() noexcept;
    [[nodiscard]] LiveMidiSessionStatus midiInputStatus() const;

    void setPattern(const core::Pattern& pattern);
    bool setBpm(double bpm);
    bool setMilliBpm(std::int64_t milliBpm);
    bool setSwingPercent(double percent);
    bool setMilliPercent(std::int64_t milliPercent);
    [[nodiscard]] const core::Pattern& pattern() const noexcept;
    [[nodiscard]] const core::Tempo& tempo() const noexcept { return projectDocument.tempo(); }
    [[nodiscard]] const core::Swing& swing() const noexcept { return projectDocument.swing(); }

    void setPlaybackMode(PlaybackMode mode);
    [[nodiscard]] PlaybackMode playbackMode() const noexcept { return transportMode; }

    void setProject(const core::ProjectDocument& document);
    void openProject(const core::ProjectDocument& document, const std::string& projectDirectory);
    void prepareAsset(const core::EntityId& assetId, const std::string& path);
    void compileAndPublish();
    [[nodiscard]] bool captureHostedPluginState(core::ProjectDocument& document, std::string& error);
    bool recoverMissingPlugin(const core::EntityId& slotId, std::string& error);
    void drainHostedPlugins();
    [[nodiscard]] PluginCatalog& pluginCatalog() noexcept { return catalog; }
    [[nodiscard]] PluginRuntimeHost& hostedPlugins() noexcept { return hosted; }
    [[nodiscard]] HostedProcessorFactory& hostedFactory() noexcept { return vst3Factory; }
    void setPluginDirtyCallback(std::function<void()> callback);
    [[nodiscard]] bool consumePluginDirty() noexcept;
    [[nodiscard]] const std::string& projectDirectory() const noexcept { return openProjectDirectory; }

    using AssetPreparedCallback = std::function<void(core::EntityId, bool, std::string)>;
    void setAssetPreparedCallback(AssetPreparedCallback callback);

    [[nodiscard]] const core::ProjectDocument& project() const noexcept { return projectDocument; }
    [[nodiscard]] const PreparedAsset* preparedAsset(const core::EntityId& assetId) const;
    [[nodiscard]] const EngineSnapshot* currentSnapshot() const noexcept;

    [[nodiscard]] AudioStatus snapshotStatus() const;
    [[nodiscard]] juce::AudioDeviceManager& deviceManager() noexcept { return devices; }
    [[nodiscard]] const juce::AudioDeviceManager& deviceManager() const noexcept { return devices; }
    [[nodiscard]] juce::String preferencesPath() const;

    void persistDeviceSettings();

private:
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                          int numInputChannels,
                                          float* const* outputChannelData,
                                          int numOutputChannels,
                                          int numSamples,
                                          const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceError(const juce::String& errorMessage) override;
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    void handleAsyncUpdate() override;

    void openSavedOrDefaultDevice();
    void adoptCurrentSetupAsChosen();
    void startCurrentSetup();
    void captureDeviceInfoOnMessageThread();
    void setRuntimeState(DeviceRuntimeState newState) noexcept;
    void applyOpenResult();
    void workerLoop();

    struct PrepareJob
    {
        core::EntityId assetId;
        std::string path;
    };

    juce::AudioDeviceManager devices;
    TestToneRenderer toneRenderer;
    TransportClock transport;
    SamplerEngine sampler;
    MidiRecording midiRecording;
    LiveMidiInputController midiInput {sampler.liveMidiQueue(), &midiRecording};
    MixerEngine mixerGraph;
    PluginCatalog catalog;
    Vst3HostedProcessorFactory vst3Factory {catalog};
    PluginRuntimeHost hosted;
    SnapshotMailbox mailbox;
    core::ProjectDocument projectDocument;
    std::string openProjectDirectory;
    std::unordered_map<std::string, PreparedAsset> preparedAssets;
    AssetPreparedCallback assetPreparedCallback;

    std::atomic<DeviceRuntimeState> runtimeState {DeviceRuntimeState::noDevice};
    std::atomic<bool> running {false};
    std::atomic<double> sampleRate {0.0};
    std::atomic<int> bufferSize {0};
    std::atomic<float> outputPeak {0.0f};
    std::atomic<bool> persistEnabled {false};

    juce::String deviceName {"None"};
    juce::String deviceTypeName {"None"};
    juce::String lastError;
    std::string compileError;
    std::string compileWarning;
    std::string prepareStatus;
    std::uint64_t snapshotGeneration {1};
    PlaybackMode transportMode {PlaybackMode::Pattern};
    double lastHostedRate {0.0};
    int lastHostedBlock {0};
    std::function<void()> pluginDirtyCallback;
    std::atomic<bool> pluginDirtyFlag {false};
    bool callbackRegistered {false};
    bool liveMidiPlayable {false};
    core::EntityId retainedLiveMidiAssetId;

    std::mutex prepareMutex;
    std::condition_variable prepareCv;
    std::vector<PrepareJob> prepareJobs;
    std::shared_ptr<std::atomic<bool>> alive;
    std::thread prepareThread;
};

}

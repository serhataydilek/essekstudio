#pragma once

#include <essekstudio/engine/AudioStatus.h>
#include <essekstudio/engine/TestToneRenderer.h>
#include <essekstudio/engine/TransportClock.h>

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>

namespace essekstudio::engine {

class AudioEngine final : private juce::AudioIODeviceCallback,
                          private juce::ChangeListener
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

    void play() noexcept;
    void stop() noexcept;
    void returnToStart() noexcept;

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

    void openSavedOrDefaultDevice();
    void adoptCurrentSetupAsChosen();
    void startCurrentSetup();
    void captureDeviceInfoOnMessageThread();
    void setRuntimeState(DeviceRuntimeState newState) noexcept;
    void applyOpenResult();

    juce::AudioDeviceManager devices;
    TestToneRenderer toneRenderer;
    TransportClock transport;
    std::atomic<DeviceRuntimeState> runtimeState {DeviceRuntimeState::noDevice};
    std::atomic<bool> running {false};
    std::atomic<double> sampleRate {0.0};
    std::atomic<int> bufferSize {0};
    std::atomic<float> outputPeak {0.0f};
    std::atomic<bool> persistEnabled {false};

    juce::String deviceName {"None"};
    juce::String deviceTypeName {"None"};
    juce::String lastError;
    bool callbackRegistered {false};
};

}

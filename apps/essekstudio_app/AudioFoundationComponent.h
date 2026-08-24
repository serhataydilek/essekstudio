#pragma once

#include <essekstudio/engine/AudioEngine.h>

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace essekstudio::app {

class AudioFoundationComponent final : public juce::Component,
                                       private juce::Timer
{
public:
    explicit AudioFoundationComponent(engine::AudioEngine& audioEngine);
    ~AudioFoundationComponent() override;

    void resized() override;
    void paint(juce::Graphics& graphics) override;

private:
    void timerCallback() override;
    void refreshStatus();

    engine::AudioEngine& engine;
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
    juce::Label meterCaption;
    juce::TextButton playButton { "Play" };
    juce::TextButton stopButton { "Stop" };
    juce::TextButton returnButton { "Return to Start" };
    juce::ToggleButton toneButton { "Test Tone" };
    juce::TextButton restartButton { "Restart Audio" };
    juce::TextButton closeAudioButton { "Close Audio" };
    juce::TextButton reopenButton { "Reopen Audio" };
    juce::TextButton settingsButton { "Audio Settings" };
    juce::Component meterBar;
    juce::AudioDeviceSelectorComponent deviceSelector;
    float displayedPeak {0.0f};
    bool settingsVisible {false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioFoundationComponent)
};

}

#include "AudioFoundationComponent.h"

#include <cmath>

namespace essekstudio::app {
namespace {

const auto background = juce::Colour(0xff121212);
const auto panel = juce::Colour(0xff1c1c1c);
const auto accent = juce::Colour(0xff3d9a6a);

juce::String makeLine(const juce::String& key, const juce::String& value)
{
    return key + ": " + value;
}

juce::String formatTransportTime(double seconds)
{
    if (!(seconds > 0.0) || !std::isfinite(seconds))
        seconds = 0.0;

    const auto totalMs = juce::jmax(0, static_cast<int>(std::llround(seconds * 1000.0)));
    const auto minutes = totalMs / 60000;
    const auto secs = (totalMs / 1000) % 60;
    const auto millis = totalMs % 1000;
    return juce::String::formatted("%02d:%02d.%03d", minutes, secs, millis);
}

} // namespace

AudioFoundationComponent::AudioFoundationComponent(engine::AudioEngine& audioEngine)
    : engine(audioEngine),
      deviceSelector(audioEngine.deviceManager(), 0, 0, 1, 2, false, false, true, false)
{
    title.setText("essekstudio audio foundation", juce::dontSendNotification);
    title.setColour(juce::Label::textColourId, juce::Colours::white);
    title.setFont(juce::FontOptions(22.0f, juce::Font::bold));

    for (auto* label : { &deviceLabel, &typeLabel, &sampleRateLabel, &bufferLabel,
                         &statusLabel, &cpuLabel, &xrunLabel, &availableTypesLabel,
                         &preferencesLabel, &transportStateLabel, &transportTimeLabel,
                         &transportSamplesLabel, &errorLabel, &meterCaption })
    {
        label->setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        addAndMakeVisible(*label);
    }

    meterCaption.setText("Output peak", juce::dontSendNotification);
    errorLabel.setColour(juce::Label::textColourId, juce::Colour(0xffd08080));
    addAndMakeVisible(title);
    addAndMakeVisible(playButton);
    addAndMakeVisible(stopButton);
    addAndMakeVisible(returnButton);
    addAndMakeVisible(toneButton);
    addAndMakeVisible(restartButton);
    addAndMakeVisible(closeAudioButton);
    addAndMakeVisible(reopenButton);
    addAndMakeVisible(settingsButton);
    addAndMakeVisible(meterBar);
    addChildComponent(deviceSelector);

    toneButton.setColour(juce::ToggleButton::textColourId, juce::Colours::white);

    playButton.onClick = [this] { engine.play(); };
    stopButton.onClick = [this] { engine.stop(); };
    returnButton.onClick = [this] { engine.returnToStart(); };
    restartButton.onClick = [this] { engine.restartAudio(); };
    closeAudioButton.onClick = [this] { engine.closeAudioOutput(); };
    reopenButton.onClick = [this] { engine.reopenAudioOutput(); };
    toneButton.onClick = [this]
    {
        engine.setToneEnabled(toneButton.getToggleState());
    };
    settingsButton.onClick = [this]
    {
        settingsVisible = !settingsVisible;
        deviceSelector.setVisible(settingsVisible);
        const auto settingsText = settingsVisible ? "Hide Settings" : "Audio Settings";
        settingsButton.setButtonText(settingsText);
        settingsButton.setTitle(settingsText);
        resized();
    };

    refreshStatus();
    startTimerHz(15);
    setSize(820, 760);
}

AudioFoundationComponent::~AudioFoundationComponent()
{
    stopTimer();
}

void AudioFoundationComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(background);
    graphics.setColour(panel);
    graphics.fillRoundedRectangle(getLocalBounds().reduced(18, 18).toFloat(), 8.0f);

    auto meterBounds = meterBar.getBounds().toFloat();
    graphics.setColour(juce::Colour(0xff101010));
    graphics.fillRoundedRectangle(meterBounds, 3.0f);
    graphics.setColour(accent);
    const float width = meterBounds.getWidth() * juce::jlimit(0.0f, 1.0f, displayedPeak / engine::TestToneRenderer::defaultGain);
    graphics.fillRoundedRectangle(meterBounds.withWidth(width), 3.0f);
}

void AudioFoundationComponent::resized()
{
    auto bounds = getLocalBounds().reduced(32, 28);
    title.setBounds(bounds.removeFromTop(32));
    bounds.removeFromTop(8);

    auto row = [&bounds]()
    {
        return bounds.removeFromTop(22);
    };

    deviceLabel.setBounds(row());
    typeLabel.setBounds(row());
    sampleRateLabel.setBounds(row());
    bufferLabel.setBounds(row());
    statusLabel.setBounds(row());
    cpuLabel.setBounds(row());
    xrunLabel.setBounds(row());
    availableTypesLabel.setBounds(row());
    preferencesLabel.setBounds(row());
    transportStateLabel.setBounds(row());
    transportTimeLabel.setBounds(row());
    transportSamplesLabel.setBounds(row());
    errorLabel.setBounds(row());
    bounds.removeFromTop(6);
    meterCaption.setBounds(row());
    meterBar.setBounds(bounds.removeFromTop(16));
    bounds.removeFromTop(12);

    auto transportRow = bounds.removeFromTop(28);
    playButton.setBounds(transportRow.removeFromLeft(90));
    transportRow.removeFromLeft(8);
    stopButton.setBounds(transportRow.removeFromLeft(90));
    transportRow.removeFromLeft(8);
    returnButton.setBounds(transportRow.removeFromLeft(140));
    bounds.removeFromTop(8);

    auto deviceRow = bounds.removeFromTop(28);
    toneButton.setBounds(deviceRow.removeFromLeft(120));
    deviceRow.removeFromLeft(8);
    restartButton.setBounds(deviceRow.removeFromLeft(120));
    deviceRow.removeFromLeft(8);
    closeAudioButton.setBounds(deviceRow.removeFromLeft(110));
    deviceRow.removeFromLeft(8);
    reopenButton.setBounds(deviceRow.removeFromLeft(120));
    deviceRow.removeFromLeft(8);
    settingsButton.setBounds(deviceRow.removeFromLeft(130));
    bounds.removeFromTop(12);

    if (settingsVisible)
        deviceSelector.setBounds(bounds);
}

void AudioFoundationComponent::timerCallback()
{
    refreshStatus();
}

void AudioFoundationComponent::refreshStatus()
{
    const auto status = engine.snapshotStatus();
    displayedPeak = juce::jmax(status.outputPeak, displayedPeak * 0.78f);
    if (status.state == engine::DeviceRuntimeState::stopped
        || status.state == engine::DeviceRuntimeState::noDevice
        || status.state == engine::DeviceRuntimeState::error)
    {
        displayedPeak *= 0.5f;
        if (displayedPeak < 0.0001f)
            displayedPeak = 0.0f;
    }

    deviceLabel.setText(makeLine("Device", status.deviceName), juce::dontSendNotification);
    typeLabel.setText(makeLine("Type", status.deviceType), juce::dontSendNotification);
    sampleRateLabel.setText(makeLine("Sample rate",
                                     status.sampleRate > 0.0 ? juce::String(status.sampleRate, 0) + " Hz" : "-"),
                            juce::dontSendNotification);
    bufferLabel.setText(makeLine("Buffer",
                                 status.bufferSize > 0 ? juce::String(status.bufferSize) + " samples" : "-"),
                            juce::dontSendNotification);
    statusLabel.setText(makeLine("Status", engine::toString(status.state)), juce::dontSendNotification);
    cpuLabel.setText(makeLine("CPU", juce::String(status.cpuUsage * 100.0, 2) + " %"), juce::dontSendNotification);
    xrunLabel.setText(makeLine("Xruns", juce::String(status.xrunCount)), juce::dontSendNotification);
    preferencesLabel.setText(makeLine("Preferences", status.preferencesPath.empty() ? "-" : status.preferencesPath),
                             juce::dontSendNotification);
    transportStateLabel.setText(makeLine("Transport", engine::toString(status.transport.state)),
                                juce::dontSendNotification);
    transportTimeLabel.setText(makeLine("Position", formatTransportTime(status.transport.elapsedSeconds)),
                               juce::dontSendNotification);
    transportSamplesLabel.setText(makeLine("Samples", juce::String(status.transport.samplePosition)),
                                  juce::dontSendNotification);
    errorLabel.setText(makeLine("Last error", status.errorMessage.empty() ? "-" : status.errorMessage),
                       juce::dontSendNotification);
    toneButton.setToggleState(status.toneEnabled, juce::dontSendNotification);

    juce::StringArray typeNames;
    for (auto* type : engine.deviceManager().getAvailableDeviceTypes())
        typeNames.add(type->getTypeName());
    availableTypesLabel.setText(makeLine("Available types",
                                         typeNames.isEmpty() ? juce::String("-") : typeNames.joinIntoString(", ")),
                                juce::dontSendNotification);

    repaint();
}

}

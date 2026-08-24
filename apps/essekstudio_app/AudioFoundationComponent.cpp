#include "AudioFoundationComponent.h"

namespace essekstudio::app {
namespace {

const auto background = juce::Colour(0xff121212);
const auto panel = juce::Colour(0xff1c1c1c);
const auto accent = juce::Colour(0xff3d9a6a);

juce::String makeLine(const juce::String& key, const juce::String& value)
{
    return key + ": " + value;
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
                         &statusLabel, &cpuLabel, &xrunLabel, &availableTypesLabel, &meterCaption })
    {
        label->setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        addAndMakeVisible(*label);
    }

    meterCaption.setText("Output peak", juce::dontSendNotification);
    addAndMakeVisible(title);
    addAndMakeVisible(toneButton);
    addAndMakeVisible(settingsButton);
    addAndMakeVisible(meterBar);
    addChildComponent(deviceSelector);

    toneButton.setColour(juce::ToggleButton::textColourId, juce::Colours::white);
    toneButton.onClick = [this]
    {
        engine.setToneEnabled(toneButton.getToggleState());
    };

    settingsButton.onClick = [this]
    {
        settingsVisible = !settingsVisible;
        deviceSelector.setVisible(settingsVisible);
        settingsButton.setButtonText(settingsVisible ? "Hide Settings" : "Audio Settings");
        resized();
    };

    refreshStatus();
    startTimerHz(15);
    setSize(760, 560);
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
    bounds.removeFromTop(12);

    auto row = [&bounds]()
    {
        return bounds.removeFromTop(24);
    };

    deviceLabel.setBounds(row());
    typeLabel.setBounds(row());
    sampleRateLabel.setBounds(row());
    bufferLabel.setBounds(row());
    statusLabel.setBounds(row());
    cpuLabel.setBounds(row());
    xrunLabel.setBounds(row());
    availableTypesLabel.setBounds(row());
    bounds.removeFromTop(8);
    meterCaption.setBounds(row());
    meterBar.setBounds(bounds.removeFromTop(18));
    bounds.removeFromTop(16);

    auto buttons = bounds.removeFromTop(32);
    toneButton.setBounds(buttons.removeFromLeft(160));
    buttons.removeFromLeft(12);
    settingsButton.setBounds(buttons.removeFromLeft(160));
    bounds.removeFromTop(16);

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
    toneButton.setToggleState(status.toneEnabled, juce::dontSendNotification);

    if ((status.state == engine::DeviceRuntimeState::error
         || status.state == engine::DeviceRuntimeState::noDevice)
        && !status.errorMessage.empty())
    {
        statusLabel.setText(makeLine("Status",
                                     juce::String(engine::toString(status.state)) + " - " + status.errorMessage),
                            juce::dontSendNotification);
    }

    juce::StringArray typeNames;
    for (auto* type : engine.deviceManager().getAvailableDeviceTypes())
        typeNames.add(type->getTypeName());
    availableTypesLabel.setText(makeLine("Available types",
                                         typeNames.isEmpty() ? juce::String("-") : typeNames.joinIntoString(", ")),
                                juce::dontSendNotification);

    repaint();
}

}

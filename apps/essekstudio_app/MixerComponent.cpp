#include "MixerComponent.h"

#include <cmath>

namespace essekstudio::app {
namespace {

constexpr int insertStripWidth = 76;
constexpr int masterStripWidth = 92;
constexpr int stripGap = 2;

const auto mixerBackground = juce::Colour(0xff101214);
const auto insertFace = juce::Colour(0xff1a1d22);
const auto masterFace = juce::Colour(0xff1c2118);
const auto stripBorder = juce::Colour(0xff2c3138);
const auto masterBorder = juce::Colour(0xffc4a35a);
const auto muteOn = juce::Colour(0xff8a3a3a);
const auto soloOn = juce::Colour(0xffc4a35a);
const auto faderTrack = juce::Colour(0xff3d9a6a);

[[nodiscard]] std::int32_t sliderDbToMilli(double db) noexcept
{
    const auto milli = static_cast<std::int32_t>(std::lround(db * 1000.0));
    return juce::jlimit(core::minMixerMilliDb, core::maxMixerMilliDb, milli);
}

} // namespace

MixerComponent::ChannelStrip::ChannelStrip(core::ProjectDocument& projectDocument,
                                          core::EntityId id,
                                          bool master,
                                          std::function<void()> edited,
                                          std::function<void()> deleted)
    : document(projectDocument),
      channelId(std::move(id)),
      isMaster(master),
      onEdited(std::move(edited)),
      onDeleted(std::move(deleted))
{
    nameEditor.setFont(juce::FontOptions(11.0f));
    nameEditor.setJustification(juce::Justification::centred);
    nameEditor.setInputRestrictions(core::mixerNameMaxBytes);
    nameEditor.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff121416));
    nameEditor.setColour(juce::TextEditor::textColourId, juce::Colours::white);
    nameEditor.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    nameEditor.onReturnKey = [this] { applyName(); };
    nameEditor.onFocusLost = [this] { applyName(); };
    nameEditor.setEnabled(!isMaster);
    addAndMakeVisible(nameEditor);

    if (!isMaster)
    {
        panSlider.setSliderStyle(juce::Slider::RotaryHorizontalDrag);
        panSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        panSlider.setRange(core::minMixerPanMilli, core::maxMixerPanMilli, 1.0);
        panSlider.setRotaryParameters(juce::degreesToRadians(225.0f),
                                       juce::degreesToRadians(495.0f),
                                       true);
        panSlider.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xff5aa0b0));
        panSlider.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0xff2a2d33));
        panSlider.onValueChange = [this] { applyPan(); };
        addAndMakeVisible(panSlider);
        addAndMakeVisible(soloButton);
        soloButton.setClickingTogglesState(true);
        soloButton.onClick = [this] { applySolo(); };
        addAndMakeVisible(deleteButton);
        deleteButton.onClick = [this]
        {
            if (onDeleted)
                onDeleted();
        };
    }

    muteButton.setClickingTogglesState(true);
    muteButton.onClick = [this] { applyMute(); };
    addAndMakeVisible(muteButton);

    fader.setSliderStyle(juce::Slider::LinearVertical);
    fader.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 56, 16);
    fader.setRange(core::minMixerMilliDb / 1000.0, core::maxMixerMilliDb / 1000.0, 0.1);
    fader.setSkewFactorFromMidPoint(0.0);
    fader.setColour(juce::Slider::thumbColourId, juce::Colours::white);
    fader.setColour(juce::Slider::trackColourId, faderTrack);
    fader.textFromValueFunction = [](double value)
    {
        return juce::String(value, 1) + " dB";
    };
    fader.onValueChange = [this] { applyVolume(); };
    addAndMakeVisible(fader);

    refresh();
}

void MixerComponent::ChannelStrip::resized()
{
    auto bounds = getLocalBounds().reduced(4, 4);
    nameEditor.setBounds(bounds.removeFromTop(18));
    bounds.removeFromTop(4);
    if (!isMaster)
    {
        panSlider.setBounds(bounds.removeFromTop(40).reduced(8, 0));
        bounds.removeFromTop(2);
        auto buttons = bounds.removeFromTop(20);
        muteButton.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2).reduced(1, 0));
        soloButton.setBounds(buttons.reduced(1, 0));
        bounds.removeFromTop(4);
        deleteButton.setBounds(bounds.removeFromBottom(16));
        bounds.removeFromBottom(2);
    }
    else
    {
        muteButton.setBounds(bounds.removeFromTop(20));
        bounds.removeFromTop(4);
    }
    fader.setBounds(bounds);
}

void MixerComponent::ChannelStrip::paint(juce::Graphics& graphics)
{
    graphics.fillAll(isMaster ? masterFace : insertFace);
    graphics.setColour(isMaster ? masterBorder : stripBorder);
    graphics.drawRect(getLocalBounds(), isMaster ? 2 : 1);
}

void MixerComponent::ChannelStrip::refresh()
{
    syncing = true;
    if (isMaster)
    {
        nameEditor.setText("Master", juce::dontSendNotification);
        fader.setValue(document.mixerMaster().volumeMilliDb / 1000.0, juce::dontSendNotification);
        muteButton.setToggleState(document.mixerMaster().mute, juce::dontSendNotification);
        muteButton.setColour(juce::ToggleButton::tickColourId,
                              document.mixerMaster().mute ? muteOn : juce::Colours::grey);
    }
    else if (const auto* channel = document.findMixerChannel(channelId))
    {
        nameEditor.setText(channel->name, juce::dontSendNotification);
        panSlider.setValue(channel->panMilli, juce::dontSendNotification);
        fader.setValue(channel->volumeMilliDb / 1000.0, juce::dontSendNotification);
        muteButton.setToggleState(channel->mute, juce::dontSendNotification);
        soloButton.setToggleState(channel->solo, juce::dontSendNotification);
        muteButton.setColour(juce::ToggleButton::tickColourId, channel->mute ? muteOn : juce::Colours::grey);
        soloButton.setColour(juce::ToggleButton::tickColourId, channel->solo ? soloOn : juce::Colours::grey);
        deleteButton.setEnabled(!document.mixerChannelHasSources(channelId)
                               && static_cast<int>(document.mixerChannels().size()) > core::minMixerChannelCount);
    }
    syncing = false;
}

void MixerComponent::ChannelStrip::applyName()
{
    if (syncing || isMaster)
        return;
    if (!document.renameMixerChannel(channelId, nameEditor.getText().toStdString()))
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applyVolume()
{
    if (syncing)
        return;
    const auto milli = sliderDbToMilli(fader.getValue());
    const bool ok = isMaster ? document.setMasterVolume(milli) : document.setMixerVolume(channelId, milli);
    if (!ok)
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applyPan()
{
    if (syncing || isMaster)
        return;
    if (!document.setMixerPan(channelId, static_cast<int>(std::lround(panSlider.getValue()))))
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applyMute()
{
    if (syncing)
        return;
    const bool mute = muteButton.getToggleState();
    const bool ok = isMaster ? document.setMasterMute(mute) : document.setMixerMute(channelId, mute);
    if (!ok)
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applySolo()
{
    if (syncing || isMaster)
        return;
    if (!document.setMixerSolo(channelId, soloButton.getToggleState()))
        refresh();
    else if (onEdited)
        onEdited();
}

MixerComponent::MixerComponent(core::ProjectDocument& projectDocument)
    : document(projectDocument)
{
    addAndMakeVisible(insertViewport);
    insertViewport.setViewedComponent(&insertBank, false);
    insertViewport.setScrollBarsShown(false, true);
    insertViewport.setScrollBarThickness(8);
    addAndMakeVisible(addButton);
    addButton.onClick = [this] { addInsert(); };
    rebuildStrips();
}

void MixerComponent::resized()
{
    auto bounds = getLocalBounds();
    auto footer = bounds.removeFromBottom(24);
    addButton.setBounds(footer.removeFromLeft(88).reduced(2, 2));
    masterStrip->setBounds(bounds.removeFromRight(masterStripWidth));
    bounds.removeFromRight(stripGap);
    insertViewport.setBounds(bounds);

    int x = 0;
    for (auto& strip : inserts)
    {
        strip->setBounds(x, 0, insertStripWidth, insertViewport.getHeight());
        x += insertStripWidth + stripGap;
    }
    insertBank.setSize(juce::jmax(x, insertViewport.getWidth()), insertViewport.getHeight());
}

void MixerComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(mixerBackground);
    graphics.setColour(juce::Colour(0xff2a2a2a));
    graphics.drawRect(getLocalBounds());
}

void MixerComponent::refreshFromModel()
{
    rebuildStrips();
}

void MixerComponent::rebuildStrips()
{
    inserts.clear();
    insertBank.removeAllChildren();
    for (const auto& channel : document.mixerChannels())
    {
        const auto id = channel.id;
        auto strip = std::make_unique<ChannelStrip>(
            document,
            id,
            false,
            [this]
            {
                if (onEdited)
                    onEdited();
            },
            [this, id]
            {
                if (!document.removeMixerChannel(id))
                    return;
                if (onEdited)
                    onEdited();
                rebuildStrips();
            });
        insertBank.addAndMakeVisible(*strip);
        inserts.push_back(std::move(strip));
    }

    masterStrip = std::make_unique<ChannelStrip>(
        document,
        core::EntityId {},
        true,
        [this]
        {
            if (onEdited)
                onEdited();
        },
        [] {});
    addAndMakeVisible(*masterStrip);
    resized();
}

void MixerComponent::addInsert()
{
    if (document.createMixerChannel().empty())
        return;
    if (onEdited)
        onEdited();
    rebuildStrips();
}

} // namespace essekstudio::app

#include "MixerComponent.h"

#include <cmath>

namespace essekstudio::app {
namespace {

constexpr int insertStripWidth = 76;
constexpr int masterStripWidth = 92;
constexpr int stripGap = 2;
constexpr int fxRackHeight = 168;
constexpr int fxRowHeight = 28;

const auto mixerBackground = juce::Colour(0xff101214);
const auto insertFace = juce::Colour(0xff1a1d22);
const auto masterFace = juce::Colour(0xff1c2118);
const auto stripBorder = juce::Colour(0xff2c3138);
const auto masterBorder = juce::Colour(0xffc4a35a);
const auto selectedBorder = juce::Colour(0xff5aa070);
const auto muteOn = juce::Colour(0xff8a3a3a);
const auto soloOn = juce::Colour(0xffc4a35a);
const auto faderTrack = juce::Colour(0xff3d9a6a);
const auto rackFace = juce::Colour(0xff14171b);
const auto bypassedSlot = juce::Colour(0xff2a2d31);

[[nodiscard]] std::int32_t sliderDbToMilli(double db, std::int32_t minMilli, std::int32_t maxMilli) noexcept
{
    const auto milli = static_cast<std::int32_t>(std::lround(db * 1000.0));
    return juce::jlimit(minMilli, maxMilli, milli);
}

} // namespace

MixerComponent::ChannelStrip::ChannelStrip(core::ProjectDocument& projectDocument,
                                          core::ProjectHistory& projectHistory,
                                          core::EntityId id,
                                          bool master,
                                          std::function<void()> edited,
                                          std::function<void()> deleted,
                                          std::function<void()> selectedCallback)
    : document(projectDocument),
      history(projectHistory),
      channelId(std::move(id)),
      isMaster(master),
      onEdited(std::move(edited)),
      onDeleted(std::move(deleted)),
      onSelected(std::move(selectedCallback))
{
    addMouseListener(this, true);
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
        panSlider.onDragStart = [this]
        {
            if (!syncing)
                history.beginGesture(document, "Change Mixer Pan");
        };
        panSlider.onValueChange = [this] { applyPan(); };
        panSlider.onDragEnd = [this]
        {
            history.commitGesture(document);
            if (onEdited)
                onEdited();
        };
        addAndMakeVisible(panSlider);
        addAndMakeVisible(soloButton);
        soloButton.setClickingTogglesState(true);
        soloButton.onClick = [this] { applySolo(); };
        addAndMakeVisible(deleteButton);
        deleteButton.onClick = [this]
        {
            notifySelected();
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
    fader.onDragStart = [this]
    {
        if (!syncing)
            history.beginGesture(document, isMaster ? "Change Master Volume" : "Change Mixer Volume");
    };
    fader.onValueChange = [this] { applyVolume(); };
    fader.onDragEnd = [this]
    {
        history.commitGesture(document);
        if (onEdited)
            onEdited();
    };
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
    graphics.setColour(selected ? selectedBorder : (isMaster ? masterBorder : stripBorder));
    graphics.drawRect(getLocalBounds(), selected || isMaster ? 2 : 1);
}

void MixerComponent::ChannelStrip::mouseDown(const juce::MouseEvent&)
{
    notifySelected();
}

void MixerComponent::ChannelStrip::setSelected(bool isSelected)
{
    selected = isSelected;
    repaint();
}

void MixerComponent::ChannelStrip::notifySelected()
{
    if (onSelected)
        onSelected();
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
    notifySelected();
    if (!history.perform(document, "Rename Mixer Channel", [&]
        {
            return document.renameMixerChannel(channelId, nameEditor.getText().toStdString());
        }))
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applyVolume()
{
    if (syncing)
        return;
    notifySelected();
    const auto milli = sliderDbToMilli(fader.getValue(), core::minMixerMilliDb, core::maxMixerMilliDb);
    auto apply = [&] {
        return isMaster ? document.setMasterVolume(milli) : document.setMixerVolume(channelId, milli);
    };
    const bool ok = history.gestureActive() ? apply()
                                          : history.perform(document,
                                                             isMaster ? "Change Master Volume" : "Change Mixer Volume",
                                                             apply);
    if (!ok)
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applyPan()
{
    if (syncing || isMaster)
        return;
    notifySelected();
    const auto pan = static_cast<int>(std::lround(panSlider.getValue()));
    auto apply = [&] { return document.setMixerPan(channelId, pan); };
    const bool ok = history.gestureActive() ? apply()
                                           : history.perform(document, "Change Mixer Pan", apply);
    if (!ok)
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applyMute()
{
    if (syncing)
        return;
    notifySelected();
    const bool mute = muteButton.getToggleState();
    const bool ok = history.perform(document, isMaster ? "Mute Master" : "Mute Mixer Channel", [&]
    {
        return isMaster ? document.setMasterMute(mute) : document.setMixerMute(channelId, mute);
    });
    if (!ok)
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::ChannelStrip::applySolo()
{
    if (syncing || isMaster)
        return;
    notifySelected();
    const bool solo = soloButton.getToggleState();
    if (!history.perform(document, "Solo Mixer Channel", [&] { return document.setMixerSolo(channelId, solo); }))
        refresh();
    else if (onEdited)
        onEdited();
}

MixerComponent::FxSlotRow::FxSlotRow(core::ProjectDocument& projectDocument,
                                     core::ProjectHistory& projectHistory,
                                     core::EntityId ownerId,
                                     bool master,
                                     core::EntityId id,
                                     int slotOrder,
                                     int length,
                                     std::function<void()> edited,
                                     std::function<void(const core::EntityId&)> openPlugin,
                                     std::function<void(const core::EntityId&)> recoverPlugin,
                                     std::function<bool(const core::EntityId&)> missingFn,
                                     std::function<bool(const core::EntityId&)> hasEditorFn,
                                     std::function<int(const core::EntityId&)> latencyFn)
    : document(projectDocument),
      history(projectHistory),
      channelId(std::move(ownerId)),
      slotId(std::move(id)),
      isMaster(master),
      order(slotOrder),
      chainLength(length),
      onEdited(std::move(edited)),
      onOpenPlugin(std::move(openPlugin)),
      onRecoverPlugin(std::move(recoverPlugin)),
      isPluginMissing(std::move(missingFn)),
      pluginHasEditor(std::move(hasEditorFn)),
      pluginLatency(std::move(latencyFn))
{
    orderLabel.setFont(juce::FontOptions(11.0f));
    orderLabel.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(orderLabel);

    typeLabel.setFont(juce::FontOptions(11.0f));
    typeLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    addAndMakeVisible(typeLabel);

    bypassButton.setClickingTogglesState(true);
    bypassButton.onClick = [this] { applyBypass(); };
    addAndMakeVisible(bypassButton);

    parameter.setSliderStyle(juce::Slider::LinearHorizontal);
    parameter.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 16);
    parameter.onDragStart = [this]
    {
        if (syncing)
            return;
        const auto* slot = document.findMixerFxSlot(slotId);
        history.beginGesture(document, slot != nullptr && slot->type == core::MixerFxType::HardClip
                                            ? "Change Hard Clip Threshold"
                                            : "Change Utility Gain");
    };
    parameter.onValueChange = [this] { applyParameter(); };
    parameter.onDragEnd = [this]
    {
        history.commitGesture(document);
        if (onEdited)
            onEdited();
    };
    addAndMakeVisible(parameter);

    upButton.onClick = [this] { move(order - 1); };
    downButton.onClick = [this] { move(order + 1); };
    removeButton.onClick = [this] { removeSlot(); };
    addAndMakeVisible(upButton);
    addAndMakeVisible(downButton);
    addAndMakeVisible(openButton);
    addAndMakeVisible(recoverButton);
    addAndMakeVisible(removeButton);
    openButton.onClick = [this]
    {
        if (onOpenPlugin)
            onOpenPlugin(slotId);
    };
    recoverButton.onClick = [this]
    {
        if (onRecoverPlugin)
            onRecoverPlugin(slotId);
    };
    refresh();
}

void MixerComponent::FxSlotRow::resized()
{
    auto bounds = getLocalBounds().reduced(2, 2);
    orderLabel.setBounds(bounds.removeFromLeft(18));
    typeLabel.setBounds(bounds.removeFromLeft(132));
    bypassButton.setBounds(bounds.removeFromLeft(28));
    removeButton.setBounds(bounds.removeFromRight(22));
    downButton.setBounds(bounds.removeFromRight(22));
    upButton.setBounds(bounds.removeFromRight(22));
    recoverButton.setBounds(bounds.removeFromRight(56));
    openButton.setBounds(bounds.removeFromRight(44));
    parameter.setBounds(bounds.reduced(4, 0));
}

void MixerComponent::FxSlotRow::paint(juce::Graphics& graphics)
{
    const auto* slot = document.findMixerFxSlot(slotId);
    graphics.fillAll(slot != nullptr && slot->bypass ? bypassedSlot : juce::Colour(0xff1a1d22));
    graphics.setColour(juce::Colour(0xff2c3138));
    graphics.drawRect(getLocalBounds());
}

void MixerComponent::FxSlotRow::refresh()
{
    const auto* slot = document.findMixerFxSlot(slotId);
    if (slot == nullptr)
        return;
    syncing = true;
    orderLabel.setText(juce::String(order + 1), juce::dontSendNotification);
    juce::String label;
    const bool missing = slot->type == core::MixerFxType::ExternalPlugin
                         && isPluginMissing && isPluginMissing(slotId);
    if (slot->type == core::MixerFxType::UtilityGain)
        label = "Utility Gain";
    else if (slot->type == core::MixerFxType::HardClip)
        label = "Hard Clip";
    else
    {
        label = juce::String::fromUTF8(slot->plugin.name.c_str());
        if (label.isEmpty())
            label = "VST3";
        if (missing)
            label += " [Missing]";
        else
            label += " [VST3]";
        if (pluginLatency)
        {
            const auto latency = pluginLatency(slotId);
            if (latency > 0)
                label += " +" + juce::String(latency);
        }
    }
    typeLabel.setText(label, juce::dontSendNotification);
    bypassButton.setToggleState(slot->bypass, juce::dontSendNotification);
    bypassButton.setColour(juce::ToggleButton::tickColourId,
                            slot->bypass ? juce::Colour(0xff8a8a4a) : juce::Colours::grey);
    typeLabel.setColour(juce::Label::textColourId,
                         slot->bypass ? juce::Colour(0xff888888) : juce::Colours::white);
    if (slot->type == core::MixerFxType::UtilityGain)
    {
        parameter.setVisible(true);
        openButton.setVisible(false);
        recoverButton.setVisible(false);
        parameter.setRange(core::minUtilityGainMilliDb / 1000.0, core::maxUtilityGainMilliDb / 1000.0, 0.1);
        parameter.setValue(slot->gainMilliDb / 1000.0, juce::dontSendNotification);
        parameter.textFromValueFunction = [](double value)
        {
            return juce::String(value, 1) + " dB";
        };
    }
    else if (slot->type == core::MixerFxType::HardClip)
    {
        parameter.setVisible(true);
        openButton.setVisible(false);
        recoverButton.setVisible(false);
        parameter.setRange(core::minHardClipThresholdMilli / 1000.0,
                            core::maxHardClipThresholdMilli / 1000.0,
                            0.001);
        parameter.setValue(slot->thresholdMilli / 1000.0, juce::dontSendNotification);
        parameter.textFromValueFunction = [](double value)
        {
            return juce::String(value, 3);
        };
    }
    else
    {
        parameter.setVisible(false);
        const bool hasEditor = pluginHasEditor && pluginHasEditor(slotId);
        openButton.setVisible(!missing);
        openButton.setEnabled(hasEditor);
        openButton.setButtonText(hasEditor ? "Open" : "No UI");
        recoverButton.setVisible(missing);
    }
    upButton.setEnabled(order > 0);
    downButton.setEnabled(order + 1 < chainLength);
    syncing = false;
}

void MixerComponent::FxSlotRow::applyBypass()
{
    if (syncing)
        return;
    const bool ok = history.perform(document, "Bypass FX", [&]
    {
        return isMaster ? document.setMasterFxBypass(slotId, bypassButton.getToggleState())
                        : document.setMixerFxBypass(channelId, slotId, bypassButton.getToggleState());
    });
    if (!ok)
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::FxSlotRow::applyParameter()
{
    if (syncing)
        return;
    const auto* slot = document.findMixerFxSlot(slotId);
    if (slot == nullptr || slot->type == core::MixerFxType::ExternalPlugin)
        return;
    auto apply = [&]() -> bool
    {
        if (slot->type == core::MixerFxType::UtilityGain)
        {
            return document.setUtilityGainMilliDb(
                slotId,
                sliderDbToMilli(parameter.getValue(), core::minUtilityGainMilliDb, core::maxUtilityGainMilliDb));
        }
        const auto milli = juce::jlimit(core::minHardClipThresholdMilli,
                                          core::maxHardClipThresholdMilli,
                                          static_cast<int>(std::lround(parameter.getValue() * 1000.0)));
        return document.setHardClipThresholdMilli(slotId, milli);
    };
    const auto label = slot->type == core::MixerFxType::UtilityGain ? "Change Utility Gain" : "Change Hard Clip Threshold";
    const bool ok = history.gestureActive() ? apply() : history.perform(document, label, apply);
    if (!ok)
        refresh();
    else if (onEdited)
        onEdited();
}

void MixerComponent::FxSlotRow::move(int newIndex)
{
    history.perform(document, "Reorder FX", [&]
    {
        return isMaster ? document.moveMasterFxSlot(slotId, newIndex)
                        : document.moveMixerFxSlot(channelId, slotId, newIndex);
    });
    if (onEdited)
        onEdited();
}

void MixerComponent::FxSlotRow::removeSlot()
{
    history.perform(document, "Remove FX", [&]
    {
        return isMaster ? document.removeMasterFxSlot(slotId)
                        : document.removeMixerFxSlot(channelId, slotId);
    });
    if (onEdited)
        onEdited();
}

MixerComponent::MixerComponent(core::ProjectDocument& projectDocument, core::ProjectHistory& projectHistory)
    : document(projectDocument),
      history(projectHistory)
{
    addAndMakeVisible(insertViewport);
    insertViewport.setViewedComponent(&insertBank, false);
    insertViewport.setScrollBarsShown(false, true);
    insertViewport.setScrollBarThickness(8);
    addAndMakeVisible(addButton);
    addButton.onClick = [this] { addInsert(); };

    addAndMakeVisible(fxRack);
    fxTitle.setFont(juce::FontOptions(12.0f));
    fxTitle.setColour(juce::Label::textColourId, juce::Colours::white);
    fxRack.addAndMakeVisible(fxTitle);
    fxRack.addAndMakeVisible(fxViewport);
    fxViewport.setViewedComponent(&fxBank, false);
    fxViewport.setScrollBarsShown(true, false);
    addTypeBox.addItem("Utility Gain", 1);
    addTypeBox.addItem("Hard Clip", 2);
    addTypeBox.addItem("VST3 Plugins...", 3);
    addTypeBox.setSelectedId(1, juce::dontSendNotification);
    fxRack.addAndMakeVisible(addTypeBox);
    fxRack.addAndMakeVisible(addFxButton);
    addFxButton.onClick = [this] { addFx(); };

    if (!document.mixerChannels().empty())
        selectedChannelId = document.mixerChannels().front().id;
    rebuildStrips();
}

void MixerComponent::resized()
{
    auto bounds = getLocalBounds();
    auto footer = bounds.removeFromBottom(24);
    addButton.setBounds(footer.removeFromLeft(88).reduced(2, 2));
    fxRack.setBounds(bounds.removeFromBottom(fxRackHeight));
    auto rack = fxRack.getLocalBounds().reduced(4, 4);
    auto addRow = rack.removeFromBottom(22);
    addFxButton.setBounds(addRow.removeFromRight(52));
    addRow.removeFromRight(4);
    addTypeBox.setBounds(addRow.removeFromRight(140));
    fxTitle.setBounds(rack.removeFromTop(18));
    fxViewport.setBounds(rack);

    if (masterStrip != nullptr)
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
    graphics.setColour(rackFace);
    graphics.fillRect(fxRack.getBounds());
    graphics.setColour(juce::Colour(0xff2a2a2a));
    graphics.drawRect(getLocalBounds());
    graphics.setColour(stripBorder);
    graphics.drawRect(fxRack.getBounds());
}

void MixerComponent::refreshFromModel()
{
    rebuildStrips();
}

void MixerComponent::rebuildStrips()
{
    if (!masterSelected && document.findMixerChannel(selectedChannelId) == nullptr)
    {
        masterSelected = false;
        selectedChannelId = document.mixerChannels().empty() ? core::EntityId {}
                                                              : document.mixerChannels().front().id;
    }

    inserts.clear();
    insertBank.removeAllChildren();
    for (const auto& channel : document.mixerChannels())
    {
        const auto id = channel.id;
        auto strip = std::make_unique<ChannelStrip>(
            document,
            history,
            id,
            false,
            [this]
            {
                if (onEdited)
                    onEdited();
                rebuildFxRack();
            },
            [this, id]
            {
                history.perform(document, "Delete Mixer Channel", [&] { return document.removeMixerChannel(id); });
                if (onEdited)
                    onEdited();
                rebuildStrips();
            },
            [this, id] { selectInsert(id); });
        strip->setSelected(!masterSelected && id == selectedChannelId);
        insertBank.addAndMakeVisible(*strip);
        inserts.push_back(std::move(strip));
    }

    masterStrip = std::make_unique<ChannelStrip>(
        document,
        history,
        core::EntityId {},
        true,
        [this]
        {
            if (onEdited)
                onEdited();
            rebuildFxRack();
        },
        [] {},
        [this] { selectMaster(); });
    masterStrip->setSelected(masterSelected);
    addAndMakeVisible(*masterStrip);
    rebuildFxRack();
    resized();
}

void MixerComponent::rebuildFxRack()
{
    fxRows.clear();
    fxBank.removeAllChildren();
    const auto* chain = selectedChain();
    fxTitle.setText(masterSelected ? "Master FX"
                                 : (document.findMixerChannel(selectedChannelId) != nullptr
                                        ? juce::String(document.findMixerChannel(selectedChannelId)->name) + " FX"
                                        : "FX"),
                    juce::dontSendNotification);

    if (chain != nullptr)
    {
        const auto length = static_cast<int>(chain->size());
        for (int i = 0; i < length; ++i)
        {
            auto row = std::make_unique<FxSlotRow>(
                document,
                history,
                selectedChannelId,
                masterSelected,
                chain->at(static_cast<std::size_t>(i)).id,
                i,
                length,
                [this]
                {
                    if (onEdited)
                        onEdited();
                    rebuildFxRack();
                },
                onOpenPlugin,
                onRecoverPlugin,
                isPluginMissing,
                pluginHasEditor,
                pluginLatency);
            fxBank.addAndMakeVisible(*row);
            fxRows.push_back(std::move(row));
        }
    }

    int y = 0;
    for (auto& row : fxRows)
    {
        row->setBounds(0, y, fxViewport.getWidth() > 0 ? fxViewport.getWidth() : 400, fxRowHeight);
        y += fxRowHeight + 1;
    }
    fxBank.setSize(juce::jmax(fxViewport.getWidth(), 200), juce::jmax(y, fxViewport.getHeight()));
    addFxButton.setEnabled(chain != nullptr && static_cast<int>(chain->size()) < core::maxMixerFxSlots);
}

void MixerComponent::addInsert()
{
    core::EntityId created;
    if (!history.perform(document, "Create Mixer Insert", [&]
        {
            created = document.createMixerChannel();
            return !created.empty();
        }))
        return;
    const auto id = created;
    if (onEdited)
        onEdited();
    selectInsert(id);
    rebuildStrips();
}

void MixerComponent::addFx()
{
    if (addTypeBox.getSelectedId() == 3)
    {
        if (onChooseVst3)
            onChooseVst3();
        return;
    }
    const auto type = addTypeBox.getSelectedId() == 2 ? core::MixerFxType::HardClip
                                                           : core::MixerFxType::UtilityGain;
    core::EntityId created;
    if (!history.perform(document, "Add FX", [&]
        {
            created = masterSelected ? document.addMasterFxSlot(type)
                                   : document.addMixerFxSlot(selectedChannelId, type);
            return !created.empty();
        }))
        return;
    if (onEdited)
        onEdited();
    rebuildFxRack();
}

void MixerComponent::selectInsert(const core::EntityId& channelId)
{
    masterSelected = false;
    selectedChannelId = channelId;
    for (auto& strip : inserts)
        strip->setSelected(strip->channel() == channelId);
    if (masterStrip != nullptr)
        masterStrip->setSelected(false);
    rebuildFxRack();
}

void MixerComponent::selectMaster()
{
    masterSelected = true;
    selectedChannelId = {};
    for (auto& strip : inserts)
        strip->setSelected(false);
    if (masterStrip != nullptr)
        masterStrip->setSelected(true);
    rebuildFxRack();
}

const std::vector<core::MixerFxSlot>* MixerComponent::selectedChain() const
{
    if (masterSelected)
        return &document.mixerMaster().fxSlots;
    if (const auto* channel = document.findMixerChannel(selectedChannelId))
        return &channel->fxSlots;
    return nullptr;
}

} // namespace essekstudio::app

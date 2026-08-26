#include "ChannelRackComponent.h"

namespace essekstudio::app {
namespace {

const auto rackBackground = juce::Colour(0xff101010);
const auto rackBorder = juce::Colour(0xff2a2a2a);
const auto stepOff = juce::Colour(0xff2a2a2a);
const auto stepOn = juce::Colour(0xff3d9a6a);
const auto stepBeat = juce::Colour(0xff3a3a3a);
const auto stepSelected = juce::Colour(0xffc4a35a);

} // namespace

ChannelRackComponent::ChannelRowComponent::ChannelRowComponent(core::Pattern& ownedPattern,
                                                               const core::ChannelRackRowView& row,
                                                               std::function<void(int)> edited,
                                                               std::function<void()> removed)
    : pattern(ownedPattern),
      channelId(row.channelId),
      onEdited(std::move(edited)),
      onRemoved(std::move(removed))
{
    nameLabel.setText(row.label, juce::dontSendNotification);
    nameLabel.setColour(juce::Label::textColourId,
                        row.assetMissing ? juce::Colour(0xffd08080) : juce::Colours::lightgrey);
    nameLabel.setTooltip(row.assetMissing ? "Channel asset is unresolved" : row.label);
    addAndMakeVisible(nameLabel);
    addAndMakeVisible(removeButton);
    removeButton.onClick = [this]
    {
        pattern.removeChannel(channelId);
        if (onRemoved)
            onRemoved();
    };

    stepButtons.reserve(row.activeSteps.size());
    for (int i = 0; i < static_cast<int>(row.activeSteps.size()); ++i)
    {
        auto button = std::make_unique<juce::TextButton>(juce::String(i + 1));
        button->setConnectedEdges(juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
        button->onClick = [this, i]
        {
            pattern.toggleStep(channelId, i);
            syncStepColours();
            if (onEdited)
                onEdited(i);
        };
        addAndMakeVisible(*button);
        stepButtons.push_back(std::move(button));
    }
    syncStepColours();
}

void ChannelRackComponent::ChannelRowComponent::setSelectedStep(int stepIndex)
{
    selectedStep = stepIndex;
    syncStepColours();
}

void ChannelRackComponent::ChannelRowComponent::syncStepColours()
{
    for (int i = 0; i < static_cast<int>(stepButtons.size()); ++i)
    {
        const bool active = pattern.isStepActive(channelId, i);
        const bool beat = (i % 4) == 0;
        const bool selected = i == selectedStep;
        const int velocity = pattern.stepVelocity(channelId, i);
        const float intensity = active
            ? 0.45f + 0.55f * static_cast<float>(juce::jlimit(1, 127, velocity)) / 127.0f
            : 1.0f;
        auto* button = stepButtons[static_cast<std::size_t>(i)].get();
        const auto base = active ? stepOn.withMultipliedBrightness(intensity) : (beat ? stepBeat : stepOff);
        button->setColour(juce::TextButton::buttonColourId, selected ? stepSelected : base);
        button->setColour(juce::TextButton::textColourOffId,
                          active || selected ? juce::Colours::white : juce::Colours::grey);
    }
}

void ChannelRackComponent::ChannelRowComponent::resized()
{
    auto bounds = getLocalBounds();
    nameLabel.setBounds(bounds.removeFromLeft(168));
    bounds.removeFromLeft(6);
    removeButton.setBounds(bounds.removeFromLeft(70));
    bounds.removeFromLeft(8);
    if (stepButtons.empty())
        return;

    const int stepWidth = juce::jmax(18, bounds.getWidth() / static_cast<int>(stepButtons.size()));
    for (auto& button : stepButtons)
        button->setBounds(bounds.removeFromLeft(stepWidth).reduced(1, 4));
}

ChannelRackComponent::ChannelRackComponent(core::Pattern& ownedPattern, const core::ProjectDocument& projectDocument)
    : pattern(ownedPattern),
      document(projectDocument)
{
    headerLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    stepCountCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    velocityCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    stepCountCaption.setText("Steps", juce::dontSendNotification);
    velocityCaption.setText("Vel", juce::dontSendNotification);
    addAndMakeVisible(headerLabel);
    addAndMakeVisible(stepCountCaption);
    addAndMakeVisible(stepCountBox);
    addAndMakeVisible(assetBox);
    addAndMakeVisible(addChannelButton);
    addAndMakeVisible(velocityCaption);
    addAndMakeVisible(velocityEditor);
    addAndMakeVisible(rowViewport);
    rowViewport.setViewedComponent(&rowList, false);
    rowViewport.setScrollBarsShown(true, false);

    velocityEditor.setInputRestrictions(3, "0123456789");
    velocityEditor.setText("127", juce::dontSendNotification);
    velocityEditor.setJustification(juce::Justification::centred);
    velocityEditor.onReturnKey = [this] { applyVelocity(); };
    velocityEditor.onFocusLost = [this] { applyVelocity(); };

    stepCountBox.addItem("16", 16);
    stepCountBox.addItem("32", 32);
    stepCountBox.addItem("64", 64);
    stepCountBox.setSelectedId(pattern.stepCount() == 32 || pattern.stepCount() == 64 ? pattern.stepCount() : 16,
                               juce::dontSendNotification);
    stepCountBox.onChange = [this]
    {
        const auto selected = stepCountBox.getSelectedId();
        if (selected <= 0)
            return;
        pattern.setStepCount(selected);
        if (selectedStepIndex >= pattern.stepCount())
            selectedStepIndex = -1;
        rebuildRows();
        syncVelocityEditor();
        if (onPatternEdited)
            onPatternEdited();
    };

    addChannelButton.onClick = [this] { addSelectedAsset(); };
    refreshFromModel();
}

void ChannelRackComponent::paint(juce::Graphics& graphics)
{
    graphics.setColour(rackBackground);
    graphics.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);
    graphics.setColour(rackBorder);
    graphics.drawRoundedRectangle(getLocalBounds().toFloat(), 4.0f, 1.0f);
}

void ChannelRackComponent::resized()
{
    auto bounds = getLocalBounds().reduced(8, 6);
    auto header = bounds.removeFromTop(28);
    headerLabel.setBounds(header.removeFromLeft(220));
    header.removeFromLeft(8);
    stepCountCaption.setBounds(header.removeFromLeft(44));
    stepCountBox.setBounds(header.removeFromLeft(64));
    header.removeFromLeft(8);
    addChannelButton.setBounds(header.removeFromRight(110));
    header.removeFromRight(8);
    assetBox.setBounds(header);
    bounds.removeFromTop(4);
    auto velocityRow = bounds.removeFromTop(24);
    velocityCaption.setBounds(velocityRow.removeFromLeft(36));
    velocityEditor.setBounds(velocityRow.removeFromLeft(56));
    bounds.removeFromTop(6);
    rowViewport.setBounds(bounds);
    rowList.setBounds(0, 0, rowViewport.getMaximumVisibleWidth(),
                      juce::jmax(rowViewport.getHeight(), static_cast<int>(rows.size()) * 32));
    auto rowBounds = rowList.getLocalBounds();
    for (auto& row : rows)
        row->setBounds(rowBounds.removeFromTop(32));
}

void ChannelRackComponent::refreshFromModel()
{
    rebuildAssetChoices();
    rebuildRows();
    headerLabel.setText(juce::String::fromUTF8(pattern.name().c_str())
                            + "  (" + juce::String(static_cast<int>(pattern.channels().size()))
                            + " ch)",
                        juce::dontSendNotification);
    if (stepCountBox.getSelectedId() != pattern.stepCount()
        && (pattern.stepCount() == 16 || pattern.stepCount() == 32 || pattern.stepCount() == 64))
    {
        stepCountBox.setSelectedId(pattern.stepCount(), juce::dontSendNotification);
    }
    syncVelocityEditor();
}

void ChannelRackComponent::rebuildAssetChoices()
{
    const auto previous = assetBox.getSelectedItemIndex();
    assetBox.clear(juce::dontSendNotification);
    selectableAssetIds.clear();
    int itemId = 1;
    for (const auto& asset : document.assets())
    {
        if (asset.id.empty())
            continue;
        selectableAssetIds.push_back(asset.id);
        auto label = asset.originalFileName.empty() ? juce::String("asset")
                                                    : juce::String::fromUTF8(asset.originalFileName.c_str());
        if (asset.missing)
            label += " (missing)";
        assetBox.addItem(label, itemId++);
    }
    if (assetBox.getNumItems() > 0)
    {
        const auto index = juce::jlimit(0, assetBox.getNumItems() - 1, previous);
        assetBox.setSelectedItemIndex(index, juce::dontSendNotification);
    }
}

void ChannelRackComponent::rebuildRows()
{
    rows.clear();
    rowList.removeAllChildren();
    const auto view = core::describeChannelRack(pattern, document);
    for (const auto& row : view)
    {
        const auto channelId = row.channelId;
        auto component = std::make_unique<ChannelRowComponent>(
            pattern,
            row,
            [this, channelId](int stepIndex)
            {
                selectedChannelId = channelId;
                selectedStepIndex = stepIndex;
                updateRowSelection();
                syncVelocityEditor();
                if (onPatternEdited)
                    onPatternEdited();
            },
            [this, channelId]
            {
                if (selectedChannelId == channelId)
                {
                    selectedChannelId = {};
                    selectedStepIndex = -1;
                }
                refreshFromModel();
                if (onPatternEdited)
                    onPatternEdited();
            });
        rowList.addAndMakeVisible(*component);
        rows.push_back(std::move(component));
    }
    updateRowSelection();
    resized();
}

void ChannelRackComponent::updateRowSelection()
{
    for (auto& row : rows)
        row->setSelectedStep(row->channel() == selectedChannelId ? selectedStepIndex : -1);
}

void ChannelRackComponent::syncVelocityEditor()
{
    if (selectedChannelId.empty() || selectedStepIndex < 0)
    {
        velocityEditor.setText("127", juce::dontSendNotification);
        return;
    }

    const auto velocity = pattern.stepVelocity(selectedChannelId, selectedStepIndex);
    velocityEditor.setText(juce::String(velocity > 0 ? velocity : core::defaultStepVelocity),
                           juce::dontSendNotification);
}

void ChannelRackComponent::applyVelocity()
{
    if (selectedChannelId.empty() || selectedStepIndex < 0)
    {
        syncVelocityEditor();
        return;
    }

    const auto velocity = velocityEditor.getText().getIntValue();
    if (!pattern.setStepVelocity(selectedChannelId, selectedStepIndex, velocity))
    {
        syncVelocityEditor();
        return;
    }

    updateRowSelection();
    if (onPatternEdited)
        onPatternEdited();
}

void ChannelRackComponent::addSelectedAsset()
{
    const auto index = assetBox.getSelectedItemIndex();
    if (index < 0 || index >= static_cast<int>(selectableAssetIds.size()))
        return;
    pattern.addChannel(selectableAssetIds[static_cast<std::size_t>(index)]);
    refreshFromModel();
    if (onPatternEdited)
        onPatternEdited();
}

} // namespace essekstudio::app

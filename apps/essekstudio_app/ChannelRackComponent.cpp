#include "ChannelRackComponent.h"

#include <essekstudio/engine/SampleWorkflow.h>
#include "SampleDrag.h"

namespace essekstudio::app {
namespace {

const auto rackBackground = juce::Colour(0xff101010);
const auto rackBorder = juce::Colour(0xff2a2a2a);
const auto stepOff = juce::Colour(0xff2a2a2a);
const auto stepOn = juce::Colour(0xff3d9a6a);
const auto stepBeat = juce::Colour(0xff3a3a3a);
const auto stepSelected = juce::Colour(0xffc4a35a);

} // namespace

ChannelRackComponent::ChannelRowComponent::ChannelRowComponent(core::ProjectDocument& projectDocument,
                                                               core::ProjectHistory& projectHistory,
                                                               core::Pattern& ownedPattern,
                                                               const core::ChannelRackRowView& row,
                                                               std::function<void(int)> edited,
                                                               std::function<void()> removed)
    : document(projectDocument),
      history(projectHistory),
      pattern(ownedPattern),
      channelId(row.channelId),
      onEdited(std::move(edited)),
      onRemoved(std::move(removed))
{
    nameLabel.setText(row.label, juce::dontSendNotification);
    nameLabel.setColour(juce::Label::textColourId,
                        row.assetMissing ? juce::Colour(0xffd08080) : juce::Colours::lightgrey);
    nameLabel.setTooltip(row.assetMissing ? "Channel asset is unresolved" : row.label);
    addAndMakeVisible(nameLabel);
    addAndMakeVisible(mixerBox);
    mixerBox.setTextWhenNothingSelected("Mixer");
    int itemId = 1;
    int selected = 0;
    const auto* channel = pattern.findChannel(channelId);
    for (const auto& mixerChannel : document.mixerChannels())
    {
        mixerBox.addItem(mixerChannel.name, itemId);
        if (channel != nullptr && mixerChannel.id == channel->mixerChannelId)
            selected = itemId;
        ++itemId;
    }
    if (selected > 0)
        mixerBox.setSelectedId(selected, juce::dontSendNotification);
    mixerBox.onChange = [this]
    {
        const auto index = mixerBox.getSelectedItemIndex();
        if (index < 0 || index >= static_cast<int>(document.mixerChannels().size()))
            return;
        const auto mixerId = document.mixerChannels()[static_cast<std::size_t>(index)].id;
        history.perform(document, "Change Channel Mixer Route", [&]
        {
            return document.setPatternChannelMixerChannel(pattern.id(), channelId, mixerId);
        });
        if (onEdited)
            onEdited(selectedStep);
    };
    addAndMakeVisible(removeButton);
    removeButton.onClick = [this]
    {
        history.perform(document, "Remove Pattern Channel", [&]
        {
            return pattern.removeChannel(channelId);
        });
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
            history.perform(document, "Toggle Step", [&] { return pattern.toggleStep(channelId, i); });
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
    nameLabel.setBounds(bounds.removeFromLeft(120));
    bounds.removeFromLeft(4);
    mixerBox.setBounds(bounds.removeFromLeft(92));
    bounds.removeFromLeft(4);
    removeButton.setBounds(bounds.removeFromLeft(62));
    bounds.removeFromLeft(8);
    if (stepButtons.empty())
        return;

    const int stepWidth = juce::jmax(18, bounds.getWidth() / static_cast<int>(stepButtons.size()));
    for (auto& button : stepButtons)
        button->setBounds(bounds.removeFromLeft(stepWidth).reduced(1, 4));
}

ChannelRackComponent::ChannelRackComponent(core::ProjectDocument& projectDocument, core::ProjectHistory& projectHistory)
    : document(projectDocument),
      history(projectHistory)
{
    headerLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    stepCountCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    velocityCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    stepCountCaption.setText("Steps", juce::dontSendNotification);
    velocityCaption.setText("Vel", juce::dontSendNotification);
    addAndMakeVisible(patternBox);
    addAndMakeVisible(nameEditor);
    addAndMakeVisible(newPatternButton);
    addAndMakeVisible(duplicatePatternButton);
    addAndMakeVisible(deletePatternButton);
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

    nameEditor.setInputRestrictions(core::maxPatternNameBytes);
    nameEditor.setJustification(juce::Justification::centredLeft);
    nameEditor.onReturnKey = [this] { applyRename(); };
    nameEditor.onFocusLost = [this] { applyRename(); };

    velocityEditor.setInputRestrictions(3, "0123456789");
    velocityEditor.setText("127", juce::dontSendNotification);
    velocityEditor.setJustification(juce::Justification::centred);
    velocityEditor.onReturnKey = [this] { applyVelocity(); };
    velocityEditor.onFocusLost = [this] { applyVelocity(); };

    stepCountBox.addItem("16", 16);
    stepCountBox.addItem("32", 32);
    stepCountBox.addItem("64", 64);
    stepCountBox.onChange = [this]
    {
        auto* pattern = editablePattern();
        if (pattern == nullptr)
            return;
        const auto selected = stepCountBox.getSelectedId();
        if (selected <= 0)
            return;
        history.perform(document, "Change Pattern Length", [&] { return pattern->setStepCount(selected); });
        if (selectedStepIndex >= pattern->stepCount())
            selectedStepIndex = -1;
        rebuildRows();
        syncVelocityEditor();
        notifyEdited();
    };

    patternBox.onChange = [this] { selectPatternFromBox(); };
    newPatternButton.onClick = [this] { createPattern(); };
    duplicatePatternButton.onClick = [this] { duplicatePattern(); };
    deletePatternButton.onClick = [this] { deletePattern(); };
    addChannelButton.onClick = [this] { addSelectedAsset(); };
    refreshFromModel();
}

void ChannelRackComponent::paint(juce::Graphics& graphics)
{
    graphics.setColour(rackBackground);
    graphics.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);
    graphics.setColour(dropArmed ? juce::Colour(0xff5aa070) : rackBorder);
    graphics.drawRoundedRectangle(getLocalBounds().toFloat(), 4.0f, dropArmed ? 2.0f : 1.0f);
}

void ChannelRackComponent::resized()
{
    auto bounds = getLocalBounds().reduced(8, 6);
    auto patternRow = bounds.removeFromTop(26);
    patternBox.setBounds(patternRow.removeFromLeft(180));
    patternRow.removeFromLeft(6);
    nameEditor.setBounds(patternRow.removeFromLeft(140));
    patternRow.removeFromLeft(6);
    newPatternButton.setBounds(patternRow.removeFromLeft(56));
    patternRow.removeFromLeft(4);
    duplicatePatternButton.setBounds(patternRow.removeFromLeft(84));
    patternRow.removeFromLeft(4);
    deletePatternButton.setBounds(patternRow.removeFromLeft(64));
    bounds.removeFromTop(4);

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

core::Pattern* ChannelRackComponent::editablePattern() noexcept
{
    return document.selectedPattern();
}

void ChannelRackComponent::notifyEdited()
{
    if (onPatternEdited)
        onPatternEdited();
}

bool ChannelRackComponent::isInterestedInDragSource(const SourceDetails& details)
{
    engine::SampleSource source;
    return parseSampleDragDescription(details.description, source);
}

void ChannelRackComponent::itemDragEnter(const SourceDetails&)
{
    dropArmed = true;
    repaint();
}

void ChannelRackComponent::itemDragExit(const SourceDetails&)
{
    dropArmed = false;
    repaint();
}

void ChannelRackComponent::itemDropped(const SourceDetails& details)
{
    dropArmed = false;
    engine::SampleSource source;
    if (!parseSampleDragDescription(details.description, source))
    {
        repaint();
        return;
    }
    const auto result = [&]
    {
        engine::SampleDropResult dropResult;
        const auto label = source.kind == engine::SampleSource::Kind::ProjectAsset
                                ? "Drop Sample to Channel Rack"
                                : "Import Sample to Channel Rack";
        history.perform(document, label, [&]
        {
            dropResult = engine::dropSampleToSelectedPattern(document, source);
            return dropResult.ok;
        });
        return dropResult;
    }();
    refreshFromModel();
    if (result.ok)
    {
        if (onSampleDropped)
            onSampleDropped(result.assetId);
        notifyEdited();
    }
    repaint();
}

void ChannelRackComponent::refreshFromModel()
{
    rebuildPatternSelector();
    rebuildAssetChoices();
    rebuildRows();
    auto* pattern = editablePattern();
    headerLabel.setText(pattern == nullptr
                            ? juce::String("Pattern")
                            : juce::String::fromUTF8(pattern->name().c_str())
                                  + "  (" + juce::String(static_cast<int>(pattern->channels().size()))
                                  + " ch)",
                        juce::dontSendNotification);
    const auto stepCount = pattern == nullptr ? core::defaultPatternStepCount : pattern->stepCount();
    if (stepCountBox.getSelectedId() != stepCount
        && (stepCount == 16 || stepCount == 32 || stepCount == 64))
    {
        stepCountBox.setSelectedId(stepCount, juce::dontSendNotification);
    }
    deletePatternButton.setEnabled(document.patterns().size() > 1
                                   && !document.patternHasPlaylistClips(document.selectedPatternId()));
    syncRenameEditor();
    syncVelocityEditor();
}

void ChannelRackComponent::rebuildPatternSelector()
{
    rebuildingSelector = true;
    patternBox.clear(juce::dontSendNotification);
    int selectedItem = 0;
    for (int i = 0; i < static_cast<int>(document.patterns().size()); ++i)
    {
        const auto& pattern = document.patterns()[static_cast<std::size_t>(i)];
        patternBox.addItem(juce::String::fromUTF8(pattern.name().c_str()), i + 1);
        if (pattern.id() == document.selectedPatternId())
            selectedItem = i + 1;
    }
    if (selectedItem > 0)
        patternBox.setSelectedId(selectedItem, juce::dontSendNotification);
    rebuildingSelector = false;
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
    auto* pattern = editablePattern();
    if (pattern == nullptr)
    {
        resized();
        return;
    }

    const auto view = core::describeChannelRack(*pattern, document);
    for (const auto& row : view)
    {
        const auto channelId = row.channelId;
        auto component = std::make_unique<ChannelRowComponent>(
            document,
            history,
            *pattern,
            row,
            [this, channelId](int stepIndex)
            {
                selectedChannelId = channelId;
                selectedStepIndex = stepIndex;
                updateRowSelection();
                syncVelocityEditor();
                notifyEdited();
            },
            [this, channelId]
            {
                if (selectedChannelId == channelId)
                {
                    selectedChannelId = {};
                    selectedStepIndex = -1;
                }
                refreshFromModel();
                notifyEdited();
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

void ChannelRackComponent::syncRenameEditor()
{
    auto* pattern = editablePattern();
    nameEditor.setText(pattern == nullptr ? juce::String() : juce::String::fromUTF8(pattern->name().c_str()),
                       juce::dontSendNotification);
}

void ChannelRackComponent::syncVelocityEditor()
{
    auto* pattern = editablePattern();
    if (pattern == nullptr || selectedChannelId.empty() || selectedStepIndex < 0)
    {
        velocityEditor.setText("127", juce::dontSendNotification);
        return;
    }

    const auto velocity = pattern->stepVelocity(selectedChannelId, selectedStepIndex);
    velocityEditor.setText(juce::String(velocity > 0 ? velocity : core::defaultStepVelocity),
                           juce::dontSendNotification);
}

void ChannelRackComponent::applyRename()
{
    auto* pattern = editablePattern();
    if (pattern == nullptr)
        return;
    if (!history.perform(document, "Rename Pattern", [&]
        {
            return document.renamePattern(pattern->id(), nameEditor.getText().toStdString());
        }))
    {
        syncRenameEditor();
        return;
    }
    refreshFromModel();
    notifyEdited();
}

void ChannelRackComponent::applyVelocity()
{
    auto* pattern = editablePattern();
    if (pattern == nullptr || selectedChannelId.empty() || selectedStepIndex < 0)
    {
        syncVelocityEditor();
        return;
    }

    const auto velocity = velocityEditor.getText().getIntValue();
    if (!history.perform(document, "Change Step Velocity", [&]
        {
            return pattern->setStepVelocity(selectedChannelId, selectedStepIndex, velocity);
        }))
    {
        syncVelocityEditor();
        return;
    }

    updateRowSelection();
    notifyEdited();
}

void ChannelRackComponent::addSelectedAsset()
{
    auto* pattern = editablePattern();
    const auto index = assetBox.getSelectedItemIndex();
    if (pattern == nullptr || index < 0 || index >= static_cast<int>(selectableAssetIds.size()))
        return;
    history.perform(document, "Add Pattern Channel", [&]
    {
        return !pattern->addChannel(selectableAssetIds[static_cast<std::size_t>(index)],
                                    document.defaultMixerChannelId())
                    .empty();
    });
    refreshFromModel();
    notifyEdited();
}

void ChannelRackComponent::selectPatternFromBox()
{
    if (rebuildingSelector)
        return;
    const auto index = patternBox.getSelectedId() - 1;
    if (index < 0 || index >= static_cast<int>(document.patterns().size()))
        return;
    if (!document.selectPattern(document.patterns()[static_cast<std::size_t>(index)].id()))
        return;
    selectedChannelId = {};
    selectedStepIndex = -1;
    refreshFromModel();
    notifyEdited();
}

void ChannelRackComponent::createPattern()
{
    if (!history.perform(document, "Create Pattern", [&] { return !document.createPattern().empty(); }))
        return;
    selectedChannelId = {};
    selectedStepIndex = -1;
    refreshFromModel();
    notifyEdited();
}

void ChannelRackComponent::duplicatePattern()
{
    const auto source = document.selectedPatternId();
    if (!history.perform(document, "Duplicate Pattern", [&]
        {
            return !document.duplicatePattern(source).empty();
        }))
        return;
    selectedChannelId = {};
    selectedStepIndex = -1;
    refreshFromModel();
    notifyEdited();
}

void ChannelRackComponent::deletePattern()
{
    if (!history.perform(document, "Delete Pattern", [&]
        {
            return document.removePattern(document.selectedPatternId());
        }))
        return;
    selectedChannelId = {};
    selectedStepIndex = -1;
    refreshFromModel();
    notifyEdited();
}

} // namespace essekstudio::app

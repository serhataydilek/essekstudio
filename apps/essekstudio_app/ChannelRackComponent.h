#pragma once

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace essekstudio::app {

class ChannelRackComponent final : public juce::Component,
                                    public juce::DragAndDropTarget
{
public:
    ChannelRackComponent(core::ProjectDocument& document, core::ProjectHistory& history);
    ~ChannelRackComponent() override = default;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    void refreshFromModel();

    bool isInterestedInDragSource(const SourceDetails& details) override;
    void itemDragEnter(const SourceDetails& details) override;
    void itemDragExit(const SourceDetails& details) override;
    void itemDropped(const SourceDetails& details) override;

    std::function<void()> onPatternEdited;
    std::function<void(core::EntityId)> onSampleDropped;

private:
    class ChannelRowComponent final : public juce::Component
    {
    public:
        ChannelRowComponent(core::ProjectDocument& document,
                            core::ProjectHistory& history,
                            core::Pattern& pattern,
                            const core::ChannelRackRowView& row,
                            std::function<void(int)> onEdited,
                            std::function<void()> onRemoved);

        void resized() override;
        void setSelectedStep(int stepIndex);
        [[nodiscard]] const core::EntityId& channel() const noexcept { return channelId; }

    private:
        void syncStepColours();

        core::ProjectDocument& document;
        core::ProjectHistory& history;
        core::Pattern& pattern;
        core::EntityId channelId;
        int selectedStep {-1};
        juce::Label nameLabel;
        juce::ComboBox mixerBox;
        juce::TextButton removeButton { "Remove" };
        std::vector<std::unique_ptr<juce::TextButton>> stepButtons;
        std::function<void(int)> onEdited;
        std::function<void()> onRemoved;
    };

    [[nodiscard]] core::Pattern* editablePattern() noexcept;
    void rebuildRows();
    void rebuildAssetChoices();
    void rebuildPatternSelector();
    void addSelectedAsset();
    void applyVelocity();
    void applyRename();
    void syncVelocityEditor();
    void syncRenameEditor();
    void updateRowSelection();
    void notifyEdited();
    void createPattern();
    void duplicatePattern();
    void deletePattern();
    void selectPatternFromBox();

    core::ProjectDocument& document;
    core::ProjectHistory& history;
    core::EntityId selectedChannelId;
    int selectedStepIndex {-1};
    juce::ComboBox patternBox;
    juce::TextEditor nameEditor;
    juce::TextButton newPatternButton { "New" };
    juce::TextButton duplicatePatternButton { "Duplicate" };
    juce::TextButton deletePatternButton { "Delete" };
    juce::Label headerLabel;
    juce::Label stepCountCaption;
    juce::ComboBox stepCountBox;
    juce::ComboBox assetBox;
    juce::TextButton addChannelButton { "Add Channel" };
    juce::Label velocityCaption;
    juce::TextEditor velocityEditor;
    juce::Viewport rowViewport;
    juce::Component rowList;
    std::vector<std::unique_ptr<ChannelRowComponent>> rows;
    std::vector<core::EntityId> selectableAssetIds;
    bool rebuildingSelector {false};
    bool dropArmed {false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChannelRackComponent)
};

} // namespace essekstudio::app

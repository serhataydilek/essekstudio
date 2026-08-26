#pragma once

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace essekstudio::app {

class ChannelRackComponent final : public juce::Component
{
public:
    ChannelRackComponent(core::Pattern& pattern, const core::ProjectDocument& document);
    ~ChannelRackComponent() override = default;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    void refreshFromModel();

    std::function<void()> onPatternEdited;

private:
    class ChannelRowComponent final : public juce::Component
    {
    public:
        ChannelRowComponent(core::Pattern& pattern,
                            const core::ChannelRackRowView& row,
                            std::function<void(int)> onEdited,
                            std::function<void()> onRemoved);

        void resized() override;
        void setSelectedStep(int stepIndex);
        [[nodiscard]] const core::EntityId& channel() const noexcept { return channelId; }

    private:
        void syncStepColours();

        core::Pattern& pattern;
        core::EntityId channelId;
        int selectedStep {-1};
        juce::Label nameLabel;
        juce::TextButton removeButton { "Remove" };
        std::vector<std::unique_ptr<juce::TextButton>> stepButtons;
        std::function<void(int)> onEdited;
        std::function<void()> onRemoved;
    };

    void rebuildRows();
    void rebuildAssetChoices();
    void addSelectedAsset();
    void applyVelocity();
    void syncVelocityEditor();
    void updateRowSelection();

    core::Pattern& pattern;
    const core::ProjectDocument& document;
    core::EntityId selectedChannelId;
    int selectedStepIndex {-1};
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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChannelRackComponent)
};

} // namespace essekstudio::app

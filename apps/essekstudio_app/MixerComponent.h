#pragma once

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace essekstudio::app {

class MixerComponent final : public juce::Component
{
public:
    MixerComponent(core::ProjectDocument& document, core::ProjectHistory& history);
    ~MixerComponent() override = default;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    void refreshFromModel();
    [[nodiscard]] bool masterIsSelected() const noexcept { return masterSelected; }
    [[nodiscard]] const core::EntityId& selectedInsert() const noexcept { return selectedChannelId; }

    std::function<void()> onEdited;
    std::function<void()> onChooseVst3;
    std::function<void(const core::EntityId&)> onOpenPlugin;
    std::function<void(const core::EntityId&)> onRecoverPlugin;
    std::function<bool(const core::EntityId&)> isPluginMissing;
    std::function<bool(const core::EntityId&)> pluginHasEditor;
    std::function<int(const core::EntityId&)> pluginLatency;

private:
    class ChannelStrip final : public juce::Component
    {
    public:
        ChannelStrip(core::ProjectDocument& document,
                     core::ProjectHistory& history,
                     core::EntityId channelId,
                     bool master,
                     std::function<void()> onEdited,
                     std::function<void()> onDeleted,
                     std::function<void()> onSelected);

        void resized() override;
        void paint(juce::Graphics& graphics) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void refresh();
        void setSelected(bool selected);
        [[nodiscard]] const core::EntityId& channel() const noexcept { return channelId; }
        [[nodiscard]] bool master() const noexcept { return isMaster; }

    private:
        void applyName();
        void applyVolume();
        void applyPan();
        void applyMute();
        void applySolo();
        void notifySelected();

        core::ProjectDocument& document;
        core::ProjectHistory& history;
        core::EntityId channelId;
        bool isMaster {false};
        bool selected {false};
        bool syncing {false};
        juce::TextEditor nameEditor;
        juce::Slider panSlider;
        juce::ToggleButton muteButton { "M" };
        juce::ToggleButton soloButton { "S" };
        juce::Slider fader;
        juce::TextButton deleteButton { "x" };
        std::function<void()> onEdited;
        std::function<void()> onDeleted;
        std::function<void()> onSelected;
    };

    class FxSlotRow final : public juce::Component
    {
    public:
        FxSlotRow(core::ProjectDocument& document,
                   core::ProjectHistory& history,
                   core::EntityId channelId,
                   bool master,
                   core::EntityId slotId,
                   int order,
                   int chainLength,
                   std::function<void()> onEdited,
                   std::function<void(const core::EntityId&)> onOpenPlugin,
                   std::function<void(const core::EntityId&)> onRecoverPlugin,
                   std::function<bool(const core::EntityId&)> isPluginMissing,
                   std::function<bool(const core::EntityId&)> pluginHasEditor,
                   std::function<int(const core::EntityId&)> pluginLatency);

        void resized() override;
        void paint(juce::Graphics& graphics) override;
        void refresh();

    private:
        void applyBypass();
        void applyParameter();
        void move(int newIndex);
        void removeSlot();

        core::ProjectDocument& document;
        core::ProjectHistory& history;
        core::EntityId channelId;
        core::EntityId slotId;
        bool isMaster {false};
        int order {0};
        int chainLength {0};
        bool syncing {false};
        juce::Label orderLabel;
        juce::Label typeLabel;
        juce::ToggleButton bypassButton { "B" };
        juce::Slider parameter;
        juce::TextButton upButton { "^" };
        juce::TextButton downButton { "v" };
        juce::TextButton openButton { "Open" };
        juce::TextButton recoverButton { "Recover" };
        juce::TextButton removeButton { "x" };
        std::function<void()> onEdited;
        std::function<void(const core::EntityId&)> onOpenPlugin;
        std::function<void(const core::EntityId&)> onRecoverPlugin;
        std::function<bool(const core::EntityId&)> isPluginMissing;
        std::function<bool(const core::EntityId&)> pluginHasEditor;
        std::function<int(const core::EntityId&)> pluginLatency;
    };

    void rebuildStrips();
    void rebuildFxRack();
    void addInsert();
    void addFx();
    void selectInsert(const core::EntityId& channelId);
    void selectMaster();
    [[nodiscard]] const std::vector<core::MixerFxSlot>* selectedChain() const;

    core::ProjectDocument& document;
    core::ProjectHistory& history;
    juce::Viewport insertViewport;
    juce::Component insertBank;
    std::vector<std::unique_ptr<ChannelStrip>> inserts;
    std::unique_ptr<ChannelStrip> masterStrip;
    juce::TextButton addButton { "+ Insert" };
    juce::Component fxRack;
    juce::Label fxTitle;
    juce::Viewport fxViewport;
    juce::Component fxBank;
    std::vector<std::unique_ptr<FxSlotRow>> fxRows;
    juce::ComboBox addTypeBox;
    juce::TextButton addFxButton { "Add" };
    core::EntityId selectedChannelId;
    bool masterSelected {false};
};

} // namespace essekstudio::app

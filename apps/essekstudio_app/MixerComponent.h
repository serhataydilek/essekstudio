#pragma once

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace essekstudio::app {

class MixerComponent final : public juce::Component
{
public:
    explicit MixerComponent(core::ProjectDocument& document);
    ~MixerComponent() override = default;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    void refreshFromModel();

    std::function<void()> onEdited;

private:
    class ChannelStrip final : public juce::Component
    {
    public:
        ChannelStrip(core::ProjectDocument& document,
                     core::EntityId channelId,
                     bool master,
                     std::function<void()> onEdited,
                     std::function<void()> onDeleted);

        void resized() override;
        void paint(juce::Graphics& graphics) override;
        void refresh();
        [[nodiscard]] const core::EntityId& channel() const noexcept { return channelId; }

    private:
        void applyName();
        void applyVolume();
        void applyPan();
        void applyMute();
        void applySolo();

        core::ProjectDocument& document;
        core::EntityId channelId;
        bool isMaster {false};
        bool syncing {false};
        juce::TextEditor nameEditor;
        juce::Slider panSlider;
        juce::ToggleButton muteButton { "M" };
        juce::ToggleButton soloButton { "S" };
        juce::Slider fader;
        juce::TextButton deleteButton { "x" };
        std::function<void()> onEdited;
        std::function<void()> onDeleted;
    };

    void rebuildStrips();
    void addInsert();

    core::ProjectDocument& document;
    juce::Viewport insertViewport;
    juce::Component insertBank;
    std::vector<std::unique_ptr<ChannelStrip>> inserts;
    std::unique_ptr<ChannelStrip> masterStrip;
    juce::TextButton addButton { "+ Insert" };
};

} // namespace essekstudio::app

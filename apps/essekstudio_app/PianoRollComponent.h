#pragma once

#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace essekstudio::app {

class PianoRollComponent final : public juce::Component,
                                 public juce::DragAndDropTarget
{
public:
    PianoRollComponent(core::PianoRollEditor& editor,
                       core::ProjectDocument& document,
                       core::ProjectHistory& history);
    ~PianoRollComponent() override = default;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    void refreshFromModel();
    void refreshAssets();
    void deleteSelected();
    [[nodiscard]] bool hasSelectedNote() const;

    bool isInterestedInDragSource(const SourceDetails& details) override;
    void itemDragEnter(const SourceDetails& details) override;
    void itemDragExit(const SourceDetails& details) override;
    void itemDropped(const SourceDetails& details) override;

    std::function<void()> onInstrumentMenu;
    std::function<bool(const core::EntityId&)> onInstrumentMissing;
    std::function<void()> onEdited;
    std::function<void(bool ok, const std::string& message)> onImportStatus;

private:
    class KeyboardStrip final : public juce::Component
    {
    public:
        explicit KeyboardStrip(PianoRollComponent& owner);
        void paint(juce::Graphics& graphics) override;
        PianoRollComponent& owner;
    };

    class NoteGrid final : public juce::Component
    {
    public:
        explicit NoteGrid(PianoRollComponent& owner);
        void paint(juce::Graphics& graphics) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDoubleClick(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;
        bool keyPressed(const juce::KeyPress& key) override;
        PianoRollComponent& owner;

    private:
        enum class DragKind { none, move, resize };
        DragKind dragKind {DragKind::none};
        core::EntityId dragNoteId;
        core::MusicalTick dragStartTick {0};
        core::MusicalTick dragLength {0};
        int dragPitch {60};
        int dragGrabOffsetTicks {0};
        bool dragged {false};
    };

    class RulerStrip final : public juce::Component
    {
    public:
        explicit RulerStrip(PianoRollComponent& owner);
        void paint(juce::Graphics& graphics) override;
        PianoRollComponent& owner;
    };

    class SyncedViewport final : public juce::Viewport
    {
    public:
        explicit SyncedViewport(PianoRollComponent& owner);
        void visibleAreaChanged(const juce::Rectangle<int>& newVisibleArea) override;
        PianoRollComponent& owner;
        bool syncing {false};
    };

    juce::TextButton instrumentButton {"Instrument: Sampler"};
    void rebuildAssetChoices();
    void applyInspector();
    void syncInspector();
    void applySnapFromBox();
    void applyAssetFromBox();
    void applyMixerFromBox();
    void rebuildMixerChoices();
    void applyRootFromEditor();
    void rebuildSequenceSelector();
    void selectSequenceFromBox();
    void applySequenceRename();
    void createSequence();
    void duplicateSequence();
    void deleteSequence();
    void notifyEdited();
    void scrollToDefaultPitch();
    [[nodiscard]] juce::Rectangle<int> noteBounds(const core::PianoRollNote& note) const;
    [[nodiscard]] core::MusicalTick tickAtX(int x) const noexcept;
    [[nodiscard]] int pitchAtY(int y) const noexcept;
    [[nodiscard]] const core::PianoRollNote* noteAt(juce::Point<int> position) const;
    [[nodiscard]] bool nearResizeEdge(const core::PianoRollNote& note, int x) const noexcept;

    core::PianoRollEditor& editor;
    core::ProjectDocument& document;
    core::ProjectHistory& history;
    KeyboardStrip keyboard {*this};
    NoteGrid grid {*this};
    RulerStrip ruler {*this};
    SyncedViewport keyViewport {*this};
    SyncedViewport gridViewport {*this};
    juce::Label snapCaption;
    juce::ComboBox snapBox;
    juce::ComboBox sequenceBox;
    juce::TextEditor sequenceNameEditor;
    juce::TextButton newSequenceButton { "New" };
    juce::TextButton duplicateSequenceButton { "Duplicate" };
    juce::TextButton deleteSequenceButton { "Delete" };
    juce::Label sourceCaption;
    juce::ComboBox sourceBox;
    juce::Label mixerCaption;
    juce::ComboBox mixerBox;
    juce::Label rootCaption;
    juce::TextEditor rootEditor;
    juce::Label rootNameLabel;
    juce::TextButton deleteButton { "Delete" };
    juce::Label pitchCaption;
    juce::TextEditor pitchEditor;
    juce::Label startCaption;
    juce::TextEditor startEditor;
    juce::Label lengthCaption;
    juce::TextEditor lengthEditor;
    juce::Label velocityCaption;
    juce::TextEditor velocityEditor;
    juce::Label sourceHintLabel;
    std::vector<core::EntityId> selectableAssetIds;
    bool rebuildingAssets {false};
    bool rebuildingMixer {false};
    bool rebuildingSelector {false};
    bool scrolledToDefault {false};
    bool dropArmed {false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PianoRollComponent)
};

}

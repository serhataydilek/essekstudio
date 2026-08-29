#pragma once

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/AudioEngine.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace essekstudio::app {

class PlaylistComponent final : public juce::Component,
                                 public juce::DragAndDropTarget
{
public:
    PlaylistComponent(engine::AudioEngine& audioEngine,
                      core::ProjectDocument& projectDocument,
                      core::ProjectHistory& history);
    ~PlaylistComponent() override = default;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void refreshFromModel();
    void setPlayheadSeconds(double seconds);
    void deleteSelectedClip();
    [[nodiscard]] bool hasSelectedClip() const noexcept;

    bool isInterestedInDragSource(const SourceDetails& details) override;
    void itemDragEnter(const SourceDetails& details) override;
    void itemDragMove(const SourceDetails& details) override;
    void itemDragExit(const SourceDetails& details) override;
    void itemDropped(const SourceDetails& details) override;

    std::function<void()> onPlaylistEdited;
    std::function<void(bool ok, const std::string& message)> onImportStatus;

private:
    enum class ClipKind
    {
        None,
        Pattern,
        PianoRoll
    };

    void addSelectedPattern();
    void addSelectedPianoRoll();
    void removeSelectedClip();
    void applyPlacement();
    void syncEditors();
    [[nodiscard]] juce::Rectangle<int> patternLane() const;
    [[nodiscard]] juce::Rectangle<int> pianoRollLane() const;
    [[nodiscard]] double pixelsPerSecond() const noexcept;
    [[nodiscard]] double sampleRate() const noexcept;

    engine::AudioEngine& engine;
    core::ProjectDocument& document;
    core::ProjectHistory& history;
    core::EntityId selectedClipId;
    ClipKind selectedKind {ClipKind::None};
    double playheadSeconds {0.0};
    juce::Label headerLabel;
    juce::Label startCaption;
    juce::Label lengthCaption;
    juce::TextEditor startEditor;
    juce::TextEditor lengthEditor;
    juce::TextButton addPatternButton { "Add Pattern Clip" };
    juce::TextButton addPianoRollButton { "Add Piano Roll Clip" };
    juce::TextButton applyButton { "Apply" };
    juce::TextButton deleteButton { "Delete Clip" };
    bool dropArmed {false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PlaylistComponent)
};

} // namespace essekstudio::app

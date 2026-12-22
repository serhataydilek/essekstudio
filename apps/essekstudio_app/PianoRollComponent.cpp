#include "PianoRollComponent.h"
#include "SampleDrag.h"

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/engine/MidiImport.h>

namespace essekstudio::app {
namespace {

constexpr int keyWidth = 64;
constexpr int rowHeight = 16;
constexpr int visibleBars = 16;
constexpr float pixelsPerTick = 16.0f / static_cast<float>(core::ticksPerSixteenth);
constexpr int resizeHandle = 6;

const auto rollBackground = juce::Colour(0xff101214);
const auto whiteRow = juce::Colour(0xff17191c);
const auto blackRow = juce::Colour(0xff121416);
const auto barLine = juce::Colour(0xff4d5360);
const auto beatLine = juce::Colour(0xff2c3138);
const auto sixteenthLine = juce::Colour(0xff1d2126);
const auto noteFill = juce::Colour(0xff3a7d8c);
const auto noteSelected = juce::Colour(0xffc4a35a);
const auto noteBorder = juce::Colour(0xff5aa0b0);
const auto keyWhite = juce::Colour(0xffd5d7db);
const auto keyBlack = juce::Colour(0xff1a1c20);
const auto keyC = juce::Colour(0xff2a2d33);

[[nodiscard]] bool isBlackPitch(int pitch) noexcept
{
    switch (pitch % 12)
    {
        case 1:
        case 3:
        case 6:
        case 8:
        case 10:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] int gridWidth() noexcept
{
    return juce::roundToInt(static_cast<float>(visibleBars * core::ticksPerBarFourFour) * pixelsPerTick);
}

[[nodiscard]] int gridHeight() noexcept
{
    return (core::maxNotePitch + 1) * rowHeight;
}

} // namespace

PianoRollComponent::KeyboardStrip::KeyboardStrip(PianoRollComponent& roll)
    : owner(roll)
{
    setSize(keyWidth, gridHeight());
}

void PianoRollComponent::KeyboardStrip::paint(juce::Graphics& graphics)
{
    graphics.fillAll(keyBlack);
    for (int pitch = core::maxNotePitch; pitch >= core::minNotePitch; --pitch)
    {
        const auto row = core::gridRowFromPitch(pitch);
        auto bounds = juce::Rectangle<int>(0, row * rowHeight, keyWidth, rowHeight);
        const bool black = isBlackPitch(pitch);
        graphics.setColour(black ? keyBlack : keyWhite);
        graphics.fillRect(bounds);
        graphics.setColour(juce::Colour(0xff2a2c30));
        graphics.drawHorizontalLine(bounds.getBottom() - 1, 0.0f, static_cast<float>(keyWidth));
        if (pitch % 12 == 0)
        {
            graphics.setColour(keyC);
            graphics.fillRect(bounds.withWidth(4));
            graphics.setColour(black ? juce::Colours::lightgrey : juce::Colour(0xff202020));
            graphics.setFont(juce::FontOptions(11.0f));
            graphics.drawText(juce::String(core::midiPitchName(pitch)),
                              bounds.reduced(8, 0),
                              juce::Justification::centredLeft);
        }
    }
}

PianoRollComponent::NoteGrid::NoteGrid(PianoRollComponent& roll)
    : owner(roll)
{
    setSize(gridWidth(), gridHeight());
    setWantsKeyboardFocus(true);
}

void PianoRollComponent::NoteGrid::paint(juce::Graphics& graphics)
{
    graphics.fillAll(rollBackground);
    for (int pitch = core::maxNotePitch; pitch >= core::minNotePitch; --pitch)
    {
        const auto row = core::gridRowFromPitch(pitch);
        auto bounds = juce::Rectangle<int>(0, row * rowHeight, getWidth(), rowHeight);
        graphics.setColour(isBlackPitch(pitch) ? blackRow : whiteRow);
        graphics.fillRect(bounds);
    }

    const auto barTicks = core::ticksPerBarFourFour;
    const auto beatTicks = core::ticksPerQuarter;
    const auto stepTicks = core::ticksPerSixteenth;
    const auto totalTicks = static_cast<core::MusicalTick>(visibleBars) * barTicks;
    for (core::MusicalTick tick = 0; tick <= totalTicks; tick += stepTicks)
    {
        const float x = static_cast<float>(tick) * pixelsPerTick;
        if (tick % barTicks == 0)
            graphics.setColour(barLine);
        else if (tick % beatTicks == 0)
            graphics.setColour(beatLine);
        else
            graphics.setColour(sixteenthLine);
        graphics.drawVerticalLine(juce::roundToInt(x), 0.0f, static_cast<float>(getHeight()));
    }

    const auto ordered = owner.editor.sequence().notesInMusicalOrder();
    for (const auto& note : ordered)
    {
        auto bounds = owner.noteBounds(note).toFloat();
        const bool selected = note.id == owner.editor.selectedNoteId();
        graphics.setColour(selected ? noteSelected.withAlpha(0.88f) : noteFill.withAlpha(0.82f));
        graphics.fillRoundedRectangle(bounds, 2.0f);
        graphics.setColour(selected ? noteSelected : noteBorder);
        graphics.drawRoundedRectangle(bounds, 2.0f, 1.0f);
        graphics.setColour(juce::Colours::white);
        graphics.setFont(juce::FontOptions(11.0f));
        graphics.drawText(juce::String(core::midiPitchName(note.pitch)),
                          bounds.reduced(4.0f, 1.0f).toNearestInt(),
                          juce::Justification::centredLeft, false);
    }
}

void PianoRollComponent::NoteGrid::mouseDown(const juce::MouseEvent& event)
{
    grabKeyboardFocus();
    dragKind = DragKind::none;
    dragged = false;
    if (const auto* note = owner.noteAt(event.getPosition()))
    {
        owner.editor.selectNote(note->id);
        dragNoteId = note->id;
        dragStartTick = note->startTick;
        dragLength = note->lengthTicks;
        dragPitch = note->pitch;
        dragGrabOffsetTicks = juce::jmax(0, static_cast<int>(owner.tickAtX(event.x) - note->startTick));
        dragKind = owner.nearResizeEdge(*note, event.x) ? DragKind::resize : DragKind::move;
        owner.history.beginGesture(owner.document, dragKind == DragKind::resize ? "Resize Note" : "Move Note");
        owner.syncInspector();
        owner.repaint();
        return;
    }

    owner.editor.clearSelection();
    owner.syncInspector();
    owner.repaint();
}

void PianoRollComponent::NoteGrid::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (owner.noteAt(event.getPosition()) != nullptr)
        return;
    const bool added = owner.history.perform(owner.document, "Add Note", [&]
    {
        const auto id = owner.editor.addNoteAt(owner.tickAtX(event.x), owner.pitchAtY(event.y));
        return !id.empty();
    });
    if (!added)
        return;
    owner.syncInspector();
    owner.repaint();
    owner.notifyEdited();
}

void PianoRollComponent::NoteGrid::mouseDrag(const juce::MouseEvent& event)
{
    if (dragKind == DragKind::none || dragNoteId.empty())
        return;

    dragged = true;

    if (dragKind == DragKind::move)
    {
        auto start = owner.tickAtX(event.x) - static_cast<core::MusicalTick>(dragGrabOffsetTicks);
        if (start < 0)
            start = 0;
        start = core::snapMusicalTick(start, owner.editor.snapTicks());
        const auto pitch = owner.pitchAtY(event.y);
        owner.editor.selectNote(dragNoteId);
        owner.editor.moveSelected(start, pitch);
    }
    else
    {
        auto end = core::snapMusicalTick(owner.tickAtX(event.x), owner.editor.snapTicks());
        auto length = end - dragStartTick;
        if (length < owner.editor.snapTicks())
            length = owner.editor.snapTicks();
        owner.editor.selectNote(dragNoteId);
        owner.editor.resizeSelected(length);
    }
    owner.syncInspector();
    owner.repaint();
}

void PianoRollComponent::NoteGrid::mouseUp(const juce::MouseEvent&)
{
    const bool shouldNotify = dragged;
    if (owner.history.gestureActive())
    {
        if (dragged)
            owner.history.commitGesture(owner.document);
        else
            owner.history.cancelGesture(owner.document);
    }
    dragKind = DragKind::none;
    dragNoteId = {};
    dragged = false;
    if (shouldNotify)
        owner.notifyEdited();
}

bool PianoRollComponent::NoteGrid::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && owner.history.gestureActive())
    {
        owner.history.cancelGesture(owner.document);
        dragKind = DragKind::none;
        dragNoteId = {};
        dragged = false;
        owner.syncInspector();
        owner.repaint();
        owner.notifyEdited();
        return true;
    }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
    {
        owner.deleteSelected();
        return true;
    }
    return false;
}

PianoRollComponent::SyncedViewport::SyncedViewport(PianoRollComponent& roll)
    : owner(roll)
{
}

PianoRollComponent::RulerStrip::RulerStrip(PianoRollComponent& roll)
    : owner(roll)
{
}

void PianoRollComponent::RulerStrip::paint(juce::Graphics& graphics)
{
    graphics.fillAll(juce::Colour(0xff16181c));
    const int scrollX = owner.gridViewport.getViewPositionX();
    const auto barTicks = core::ticksPerBarFourFour;
    const auto beatTicks = core::ticksPerQuarter;
    const auto totalTicks = static_cast<core::MusicalTick>(visibleBars) * barTicks;
    graphics.setFont(juce::FontOptions(11.0f));
    for (core::MusicalTick tick = 0; tick <= totalTicks; tick += beatTicks)
    {
        const int x = juce::roundToInt(static_cast<float>(tick) * pixelsPerTick) - scrollX;
        if (x < -48 || x > getWidth() + 4)
            continue;
        const bool bar = (tick % barTicks) == 0;
        graphics.setColour(bar ? barLine : beatLine);
        graphics.drawVerticalLine(x, bar ? 0.0f : static_cast<float>(getHeight()) * 0.45f,
                                  static_cast<float>(getHeight()));
        if (bar)
        {
            const int barNumber = static_cast<int>(tick / barTicks) + 1;
            graphics.setColour(juce::Colours::lightgrey);
            graphics.drawText(juce::String(barNumber),
                              x + 4, 0, 36, getHeight(),
                              juce::Justification::centredLeft, false);
        }
    }
}

void PianoRollComponent::SyncedViewport::visibleAreaChanged(const juce::Rectangle<int>&)
{
    if (syncing)
        return;
    syncing = true;
    const auto y = getViewPositionY();
    if (&owner.keyViewport == this)
        owner.gridViewport.setViewPosition(owner.gridViewport.getViewPositionX(), y);
    else
        owner.keyViewport.setViewPosition(0, y);
    owner.ruler.repaint();
    syncing = false;
}

PianoRollComponent::PianoRollComponent(core::PianoRollEditor& rollEditor,
                                       core::ProjectDocument& projectDocument,
                                       core::ProjectHistory& projectHistory)
    : editor(rollEditor),
      document(projectDocument),
      history(projectHistory)
{
    snapCaption.setText("Snap", juce::dontSendNotification);
    sourceCaption.setText("Source", juce::dontSendNotification);
    mixerCaption.setText("Mixer", juce::dontSendNotification);
    rootCaption.setText("Root", juce::dontSendNotification);
    pitchCaption.setText("Pitch", juce::dontSendNotification);
    startCaption.setText("Start", juce::dontSendNotification);
    lengthCaption.setText("Length", juce::dontSendNotification);
    velocityCaption.setText("Vel", juce::dontSendNotification);
    for (auto* label : { &snapCaption, &sourceCaption, &mixerCaption, &rootCaption, &rootNameLabel,
                         &pitchCaption, &startCaption, &lengthCaption, &velocityCaption })
    {
        label->setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        addAndMakeVisible(*label);
    }

    sequenceBox.onChange = [this] { selectSequenceFromBox(); };
    sequenceNameEditor.setInputRestrictions(core::maxSequenceNameBytes);
    sequenceNameEditor.onReturnKey = [this] { applySequenceRename(); };
    sequenceNameEditor.onFocusLost = [this] { applySequenceRename(); };
    newSequenceButton.onClick = [this] { createSequence(); };
    duplicateSequenceButton.onClick = [this] { duplicateSequence(); };
    deleteSequenceButton.onClick = [this] { deleteSequence(); };
    snapBox.addItem("1/4", 4);
    snapBox.addItem("1/8", 8);
    snapBox.addItem("1/16", 16);
    snapBox.addItem("1/32", 32);
    snapBox.setSelectedId(16, juce::dontSendNotification);
    snapBox.onChange = [this] { applySnapFromBox(); };
    sourceBox.onChange = [this] { applyAssetFromBox(); };
    mixerBox.onChange = [this] { applyMixerFromBox(); };
    rootEditor.setInputRestrictions(3, "0123456789");
    rootEditor.onReturnKey = [this] { applyRootFromEditor(); };
    rootEditor.onFocusLost = [this] { applyRootFromEditor(); };
    deleteButton.onClick = [this] { deleteSelected(); };
    pitchEditor.setInputRestrictions(3, "0123456789");
    startEditor.setInputRestrictions(12, "0123456789");
    lengthEditor.setInputRestrictions(12, "0123456789");
    velocityEditor.setInputRestrictions(3, "0123456789");
    pitchEditor.onReturnKey = [this] { applyInspector(); };
    startEditor.onReturnKey = [this] { applyInspector(); };
    lengthEditor.onReturnKey = [this] { applyInspector(); };
    velocityEditor.onReturnKey = [this] { applyInspector(); };
    pitchEditor.onFocusLost = [this] { applyInspector(); };
    startEditor.onFocusLost = [this] { applyInspector(); };
    lengthEditor.onFocusLost = [this] { applyInspector(); };
    velocityEditor.onFocusLost = [this] { applyInspector(); };

    addAndMakeVisible(instrumentButton);
    instrumentButton.onClick = [this] { if (onInstrumentMenu) onInstrumentMenu(); };
    addAndMakeVisible(sequenceBox);
    addAndMakeVisible(sequenceNameEditor);
    addAndMakeVisible(newSequenceButton);
    addAndMakeVisible(duplicateSequenceButton);
    addAndMakeVisible(deleteSequenceButton);
    addAndMakeVisible(snapBox);
    addAndMakeVisible(sourceBox);
    addAndMakeVisible(mixerBox);
    addAndMakeVisible(rootEditor);
    addAndMakeVisible(rootNameLabel);
    addAndMakeVisible(deleteButton);
    addAndMakeVisible(pitchEditor);
    addAndMakeVisible(startEditor);
    addAndMakeVisible(lengthEditor);
    addAndMakeVisible(velocityEditor);
    sourceHintLabel.setColour(juce::Label::textColourId, juce::Colour(0xffc4a35a));
    sourceHintLabel.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(sourceHintLabel);

    keyViewport.setViewedComponent(&keyboard, false);
    gridViewport.setViewedComponent(&grid, false);
    keyViewport.setScrollBarsShown(false, false);
    addAndMakeVisible(ruler);
    addAndMakeVisible(keyViewport);
    addAndMakeVisible(gridViewport);
    refreshFromModel();
}

void PianoRollComponent::resized()
{
    auto bounds = getLocalBounds();
    auto instrumentBar = bounds.removeFromTop(24);
    instrumentButton.setBounds(instrumentBar);
    bounds.removeFromTop(2);
    auto sequenceBar = bounds.removeFromTop(26);
    sequenceBox.setBounds(sequenceBar.removeFromLeft(180));
    sequenceBar.removeFromLeft(6);
    sequenceNameEditor.setBounds(sequenceBar.removeFromLeft(140));
    sequenceBar.removeFromLeft(6);
    newSequenceButton.setBounds(sequenceBar.removeFromLeft(52));
    sequenceBar.removeFromLeft(4);
    duplicateSequenceButton.setBounds(sequenceBar.removeFromLeft(80));
    sequenceBar.removeFromLeft(4);
    deleteSequenceButton.setBounds(sequenceBar.removeFromLeft(64));

    bounds.removeFromTop(2);
    auto toolbar = bounds.removeFromTop(28);
    snapCaption.setBounds(toolbar.removeFromLeft(36));
    snapBox.setBounds(toolbar.removeFromLeft(72));
    toolbar.removeFromLeft(8);
    sourceCaption.setBounds(toolbar.removeFromLeft(52));
    sourceBox.setBounds(toolbar.removeFromLeft(140));
    toolbar.removeFromLeft(8);
    mixerCaption.setBounds(toolbar.removeFromLeft(44));
    mixerBox.setBounds(toolbar.removeFromLeft(110));
    toolbar.removeFromLeft(8);
    rootCaption.setBounds(toolbar.removeFromLeft(36));
    rootEditor.setBounds(toolbar.removeFromLeft(40));
    rootNameLabel.setBounds(toolbar.removeFromLeft(48));
    toolbar.removeFromLeft(8);
    deleteButton.setBounds(toolbar.removeFromLeft(72));
    toolbar.removeFromLeft(12);
    pitchCaption.setBounds(toolbar.removeFromLeft(40));
    pitchEditor.setBounds(toolbar.removeFromLeft(48));
    toolbar.removeFromLeft(6);
    startCaption.setBounds(toolbar.removeFromLeft(40));
    startEditor.setBounds(toolbar.removeFromLeft(72));
    toolbar.removeFromLeft(6);
    lengthCaption.setBounds(toolbar.removeFromLeft(48));
    lengthEditor.setBounds(toolbar.removeFromLeft(72));
    toolbar.removeFromLeft(6);
    velocityCaption.setBounds(toolbar.removeFromLeft(28));
    velocityEditor.setBounds(toolbar.removeFromLeft(48));
    toolbar.removeFromLeft(8);
    sourceHintLabel.setBounds(toolbar);

    bounds.removeFromTop(4);
    auto rulerRow = bounds.removeFromTop(18);
    rulerRow.removeFromLeft(keyWidth);
    ruler.setBounds(rulerRow);
    keyViewport.setBounds(bounds.removeFromLeft(keyWidth));
    gridViewport.setBounds(bounds);
    if (!scrolledToDefault)
        scrollToDefaultPitch();
}

void PianoRollComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(rollBackground);
    graphics.setColour(dropArmed ? juce::Colour(0xff5aa070) : juce::Colour(0xff2a2a2a));
    graphics.drawRect(getLocalBounds(), dropArmed ? 2 : 1);
}

void PianoRollComponent::refreshFromModel()
{
    const auto& instrument = editor.sequence().instrument();
    juce::String text = "Instrument: Sampler";
    if (instrument)
    {
        text = "Instrument: " + juce::String::fromUTF8(instrument->slot.plugin.name.c_str());
        if (onInstrumentMissing ? onInstrumentMissing(instrument->slot.id) : instrument->missing) text += " [Unavailable]";
        if (instrument->slot.bypass) text += " [Disabled]";
    }
    instrumentButton.setButtonText(text);
    sourceBox.setEnabled(!instrument);
    rootEditor.setEnabled(!instrument);
    rebuildSequenceSelector();
    rebuildAssetChoices();
    rebuildMixerChoices();
    syncInspector();
    grid.repaint();
    keyboard.repaint();
}

void PianoRollComponent::refreshAssets()
{
    rebuildAssetChoices();
}

void PianoRollComponent::rebuildAssetChoices()
{
    rebuildingAssets = true;
    sourceBox.clear(juce::dontSendNotification);
    selectableAssetIds.clear();
    sourceBox.addItem("(none)", 1);
    int selected = 1;
    int itemId = 2;
    for (const auto& asset : document.assets())
    {
        selectableAssetIds.push_back(asset.id);
        auto label = juce::String::fromUTF8(asset.originalFileName.c_str());
        if (label.isEmpty())
            label = juce::String::fromUTF8(asset.id.value.c_str());
        if (asset.missing)
            label += " (missing)";
        sourceBox.addItem(label, itemId);
        if (asset.id == editor.sequence().assetId())
            selected = itemId;
        ++itemId;
    }
    if (editor.sequence().assetId().empty())
        selected = 1;
    else if (selected == 1)
    {
        sourceBox.addItem("unresolved source", 1000);
        selected = 1000;
    }
    sourceBox.setSelectedId(selected, juce::dontSendNotification);
    rebuildingAssets = false;
}

void PianoRollComponent::rebuildMixerChoices()
{
    rebuildingMixer = true;
    mixerBox.clear(juce::dontSendNotification);
    int selected = 0;
    int itemId = 1;
    for (const auto& channel : document.mixerChannels())
    {
        mixerBox.addItem(channel.name, itemId);
        if (channel.id == editor.sequence().mixerChannelId())
            selected = itemId;
        ++itemId;
    }
    if (selected > 0)
        mixerBox.setSelectedId(selected, juce::dontSendNotification);
    rebuildingMixer = false;
}

void PianoRollComponent::applyMixerFromBox()
{
    if (rebuildingMixer)
        return;
    const auto index = mixerBox.getSelectedItemIndex();
    if (index < 0 || index >= static_cast<int>(document.mixerChannels().size()))
        return;
    const auto mixerId = document.mixerChannels()[static_cast<std::size_t>(index)].id;
    if (!history.perform(document, "Change Sequence Mixer Route", [&]
        {
            return document.setPianoRollSequenceMixerChannel(editor.sequence().id(), mixerId);
        }))
        return;
    notifyEdited();
}

void PianoRollComponent::applyInspector()
{
    const auto* selected = editor.selectedNote();
    if (selected == nullptr)
        return;
    const auto pitch = pitchEditor.getText().getIntValue();
    const auto start = static_cast<core::MusicalTick>(startEditor.getText().getLargeIntValue());
    const auto length = static_cast<core::MusicalTick>(lengthEditor.getText().getLargeIntValue());
    const auto velocity = velocityEditor.getText().getIntValue();
    if (!history.perform(document, "Edit Note", [&]
        {
            return editor.editSelected(start, length, pitch, velocity);
        }))
    {
        syncInspector();
        return;
    }
    syncInspector();
    grid.repaint();
    notifyEdited();
}

void PianoRollComponent::syncInspector()
{
    const auto hasSource = !editor.sequence().assetId().empty();
    sourceHintLabel.setText(hasSource ? juce::String()
                                      : juce::String::fromUTF8("No source — live MIDI and Piano Roll are silent"),
                            juce::dontSendNotification);
    rootEditor.setText(juce::String(editor.sequence().rootPitch()), juce::dontSendNotification);
    rootNameLabel.setText(juce::String(core::midiPitchName(editor.sequence().rootPitch())),
                          juce::dontSendNotification);
    if (const auto* note = editor.selectedNote())
    {
        pitchEditor.setText(juce::String(note->pitch), juce::dontSendNotification);
        startEditor.setText(juce::String(static_cast<juce::int64>(note->startTick)), juce::dontSendNotification);
        lengthEditor.setText(juce::String(static_cast<juce::int64>(note->lengthTicks)), juce::dontSendNotification);
        velocityEditor.setText(juce::String(note->velocity), juce::dontSendNotification);
        deleteButton.setEnabled(true);
        return;
    }

    pitchEditor.setText({}, juce::dontSendNotification);
    startEditor.setText({}, juce::dontSendNotification);
    lengthEditor.setText({}, juce::dontSendNotification);
    velocityEditor.setText({}, juce::dontSendNotification);
    deleteButton.setEnabled(false);
}

void PianoRollComponent::deleteSelected()
{
    if (!history.perform(document, "Delete Note", [&] { return editor.removeSelected(); }))
        return;
    syncInspector();
    grid.repaint();
    notifyEdited();
}

bool PianoRollComponent::hasSelectedNote() const
{
    return editor.selectedNote() != nullptr;
}

void PianoRollComponent::applySnapFromBox()
{
    const auto ticks = core::snapDivisionTicks(snapBox.getSelectedId());
    if (ticks > 0)
        editor.setSnapTicks(ticks);
}

void PianoRollComponent::applyAssetFromBox()
{
    if (rebuildingAssets)
        return;
    const auto id = sourceBox.getSelectedId();
    if (id <= 1)
    {
        history.perform(document, "Change Sequence Source", [&]
        {
            editor.setAssetId({});
            return true;
        });
        notifyEdited();
        return;
    }
    const auto index = id - 2;
    if (index < 0 || index >= static_cast<int>(selectableAssetIds.size()))
        return;
    history.perform(document, "Change Sequence Source", [&]
    {
        editor.setAssetId(selectableAssetIds[static_cast<std::size_t>(index)]);
        return true;
    });
    notifyEdited();
}

void PianoRollComponent::applyRootFromEditor()
{
    const auto pitch = rootEditor.getText().getIntValue();
    if (!history.perform(document, "Change Root Pitch", [&] { return editor.setRootPitch(pitch); }))
    {
        syncInspector();
        return;
    }
    syncInspector();
    notifyEdited();
}

void PianoRollComponent::notifyEdited()
{
    if (onEdited)
        onEdited();
}

bool PianoRollComponent::isInterestedInDragSource(const SourceDetails& details)
{
    std::string path;
    return parseMidiFileDragDescription(details.description, path);
}

void PianoRollComponent::itemDragEnter(const SourceDetails&)
{
    dropArmed = true;
    repaint();
}

void PianoRollComponent::itemDragExit(const SourceDetails&)
{
    dropArmed = false;
    repaint();
}

void PianoRollComponent::itemDropped(const SourceDetails& details)
{
    dropArmed = false;
    std::string path;
    if (!parseMidiFileDragDescription(details.description, path))
    {
        repaint();
        return;
    }

    engine::MidiImportApplyResult result;
    history.perform(document, "Import MIDI to Piano Roll", [&]
    {
        result = engine::importMidiToPianoRoll(document, path);
        return result.ok;
    });
    refreshFromModel();
    if (onImportStatus)
        onImportStatus(result.ok, result.ok ? result.message : result.error);
    if (result.ok)
        notifyEdited();
    repaint();
}

void PianoRollComponent::scrollToDefaultPitch()
{
    const auto row = core::gridRowFromPitch(60);
    const auto y = juce::jmax(0, row * rowHeight - gridViewport.getHeight() / 3);
    gridViewport.setViewPosition(0, y);
    keyViewport.setViewPosition(0, y);
    scrolledToDefault = true;
}

juce::Rectangle<int> PianoRollComponent::noteBounds(const core::PianoRollNote& note) const
{
    const int x = juce::roundToInt(static_cast<float>(note.startTick) * pixelsPerTick);
    const int width = juce::jmax(4, juce::roundToInt(static_cast<float>(note.lengthTicks) * pixelsPerTick));
    const int y = core::gridRowFromPitch(note.pitch) * rowHeight;
    return { x, y + 1, width, rowHeight - 2 };
}

core::MusicalTick PianoRollComponent::tickAtX(int x) const noexcept
{
    const auto tick = static_cast<core::MusicalTick>(juce::roundToInt(static_cast<float>(x) / pixelsPerTick));
    return tick < 0 ? 0 : tick;
}

int PianoRollComponent::pitchAtY(int y) const noexcept
{
    const auto row = juce::jlimit(0, core::maxNotePitch, y / rowHeight);
    return core::pitchFromGridRow(row);
}

const core::PianoRollNote* PianoRollComponent::noteAt(juce::Point<int> position) const
{
    const auto ordered = editor.sequence().notesInMusicalOrder();
    for (auto it = ordered.rbegin(); it != ordered.rend(); ++it)
    {
        if (noteBounds(*it).contains(position))
        {
            return editor.sequence().findNote(it->id);
        }
    }
    return nullptr;
}

bool PianoRollComponent::nearResizeEdge(const core::PianoRollNote& note, int x) const noexcept
{
    const auto bounds = noteBounds(note);
    return x >= bounds.getRight() - resizeHandle && x <= bounds.getRight() + 2;
}

void PianoRollComponent::rebuildSequenceSelector()
{
    rebuildingSelector = true;
    sequenceBox.clear(juce::dontSendNotification);
    int selectedItem = 0;
    for (int i = 0; i < static_cast<int>(document.pianoRollSequences().size()); ++i)
    {
        const auto& sequence = document.pianoRollSequences()[static_cast<std::size_t>(i)];
        sequenceBox.addItem(juce::String::fromUTF8(sequence.name().c_str()), i + 1);
        if (sequence.id() == document.selectedPianoRollSequenceId())
            selectedItem = i + 1;
    }
    if (selectedItem > 0)
        sequenceBox.setSelectedId(selectedItem, juce::dontSendNotification);
    if (const auto* sequence = document.selectedPianoRollSequence())
        sequenceNameEditor.setText(juce::String::fromUTF8(sequence->name().c_str()), juce::dontSendNotification);
    deleteSequenceButton.setEnabled(document.pianoRollSequences().size() > 1
                                     && !document.sequenceHasPianoRollClips(document.selectedPianoRollSequenceId()));
    rebuildingSelector = false;
}

void PianoRollComponent::selectSequenceFromBox()
{
    if (rebuildingSelector)
        return;
    const auto index = sequenceBox.getSelectedId() - 1;
    if (index < 0 || index >= static_cast<int>(document.pianoRollSequences().size()))
        return;
    if (!document.selectPianoRollSequence(document.pianoRollSequences()[static_cast<std::size_t>(index)].id()))
        return;
    editor.resetEditorState();
    refreshFromModel();
    notifyEdited();
}

void PianoRollComponent::applySequenceRename()
{
    const auto* sequence = document.selectedPianoRollSequence();
    if (sequence == nullptr)
        return;
    if (!history.perform(document, "Rename Sequence", [&]
        {
            return document.renamePianoRollSequence(sequence->id(), sequenceNameEditor.getText().toStdString());
        }))
    {
        sequenceNameEditor.setText(juce::String::fromUTF8(sequence->name().c_str()), juce::dontSendNotification);
        return;
    }
    rebuildSequenceSelector();
    notifyEdited();
}

void PianoRollComponent::createSequence()
{
    if (!history.perform(document, "Create Sequence", [&] { return !document.createPianoRollSequence().empty(); }))
        return;
    editor.resetEditorState();
    refreshFromModel();
    notifyEdited();
}

void PianoRollComponent::duplicateSequence()
{
    const auto source = document.selectedPianoRollSequenceId();
    if (!history.perform(document, "Duplicate Sequence", [&]
        {
            return !document.duplicatePianoRollSequence(source).empty();
        }))
        return;
    editor.resetEditorState();
    refreshFromModel();
    notifyEdited();
}

void PianoRollComponent::deleteSequence()
{
    if (!history.perform(document, "Delete Sequence", [&]
        {
            return document.removePianoRollSequence(document.selectedPianoRollSequenceId());
        }))
        return;
    editor.resetEditorState();
    refreshFromModel();
    notifyEdited();
}

}

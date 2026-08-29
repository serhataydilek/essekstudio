#include "PlaylistComponent.h"
#include "SampleDrag.h"

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/engine/MidiImport.h>
#include <essekstudio/engine/SampleWorkflow.h>

namespace essekstudio::app {
namespace {

const auto laneBackground = juce::Colour(0xff101010);
const auto patternFill = juce::Colour(0xff2a4a6a);
const auto patternBorder = juce::Colour(0xff4a7a9a);
const auto pianoFill = juce::Colour(0xff2a4a38);
const auto pianoBorder = juce::Colour(0xff4a8a5a);
const auto clipSelected = juce::Colour(0xffc4a35a);

} // namespace

PlaylistComponent::PlaylistComponent(engine::AudioEngine& audioEngine,
                                     core::ProjectDocument& projectDocument,
                                     core::ProjectHistory& projectHistory)
    : engine(audioEngine),
      document(projectDocument),
      history(projectHistory)
{
    headerLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    startCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    lengthCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    startCaption.setText("Start", juce::dontSendNotification);
    lengthCaption.setText("Length", juce::dontSendNotification);
    headerLabel.setText("Playlist", juce::dontSendNotification);

    startEditor.setInputRestrictions(12, "0123456789");
    lengthEditor.setInputRestrictions(12, "0123456789");
    startEditor.setText("0", juce::dontSendNotification);
    lengthEditor.setText("16", juce::dontSendNotification);
    startEditor.setJustification(juce::Justification::centred);
    lengthEditor.setJustification(juce::Justification::centred);

    addAndMakeVisible(headerLabel);
    addAndMakeVisible(startCaption);
    addAndMakeVisible(startEditor);
    addAndMakeVisible(lengthCaption);
    addAndMakeVisible(lengthEditor);
    addAndMakeVisible(addPatternButton);
    addAndMakeVisible(addPianoRollButton);
    addAndMakeVisible(applyButton);
    addAndMakeVisible(deleteButton);

    addPatternButton.onClick = [this] { addSelectedPattern(); };
    addPianoRollButton.onClick = [this] { addSelectedPianoRoll(); };
    applyButton.onClick = [this] { applyPlacement(); };
    deleteButton.onClick = [this] { removeSelectedClip(); };
    refreshFromModel();
}

double PlaylistComponent::pixelsPerSecond() const noexcept
{
    return 80.0;
}

double PlaylistComponent::sampleRate() const noexcept
{
    const auto rate = engine.snapshotStatus().sampleRate;
    return rate > 0.0 ? rate : 48000.0;
}

void PlaylistComponent::setPlayheadSeconds(double seconds)
{
    playheadSeconds = seconds > 0.0 ? seconds : 0.0;
    repaint();
}

juce::Rectangle<int> PlaylistComponent::patternLane() const
{
    auto lane = getLocalBounds().reduced(8, 6);
    lane.removeFromTop(28);
    return lane.removeFromTop(lane.getHeight() / 2).reduced(0, 1);
}

juce::Rectangle<int> PlaylistComponent::pianoRollLane() const
{
    auto lane = getLocalBounds().reduced(8, 6);
    lane.removeFromTop(28);
    lane.removeFromTop(lane.getHeight() / 2);
    return lane.reduced(0, 1);
}

void PlaylistComponent::resized()
{
    auto bounds = getLocalBounds().reduced(8, 6);
    auto row = bounds.removeFromTop(24);
    headerLabel.setBounds(row.removeFromLeft(64));
    row.removeFromLeft(6);
    startCaption.setBounds(row.removeFromLeft(40));
    startEditor.setBounds(row.removeFromLeft(56));
    row.removeFromLeft(6);
    lengthCaption.setBounds(row.removeFromLeft(48));
    lengthEditor.setBounds(row.removeFromLeft(56));
    row.removeFromLeft(6);
    addPatternButton.setBounds(row.removeFromLeft(120));
    row.removeFromLeft(6);
    addPianoRollButton.setBounds(row.removeFromLeft(140));
    row.removeFromLeft(6);
    applyButton.setBounds(row.removeFromLeft(56));
    row.removeFromLeft(6);
    deleteButton.setBounds(row.removeFromLeft(90));
}

void PlaylistComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(laneBackground);
    graphics.setColour(dropArmed ? juce::Colour(0xff5aa070) : juce::Colour(0xff2a2a2a));
    graphics.drawRect(getLocalBounds(), dropArmed ? 2 : 1);

    const auto rate = static_cast<std::int64_t>(sampleRate());
    const auto milliBpm = document.tempo().milliBpm();
    const auto milliPercent = document.swing().milliPercent();
    const auto pps = pixelsPerSecond();
    const auto patternBounds = patternLane();
    const auto pianoBounds = pianoRollLane();

    graphics.setColour(juce::Colour(0xff1a1a1a));
    graphics.fillRect(patternBounds);
    graphics.fillRect(pianoBounds);
    if (dropArmed)
    {
        graphics.setColour(juce::Colour(0x335aa070));
        graphics.fillRect(pianoBounds);
    }
    graphics.setColour(juce::Colour(0xff888888));
    graphics.setFont(11.0f);
    graphics.drawText("Pattern", patternBounds.withWidth(52).reduced(2, 0), juce::Justification::centredLeft);
    graphics.drawText("Piano Roll", pianoBounds.withWidth(64).reduced(2, 0), juce::Justification::centredLeft);

    auto drawClip = [&](float x, float width, juce::Rectangle<int> lane, bool selected,
                         juce::Colour fill, juce::Colour border, const juce::String& label)
    {
        auto bounds = juce::Rectangle<float>(x, static_cast<float>(lane.getY()), width,
                                             static_cast<float>(lane.getHeight()));
        graphics.setColour(selected ? clipSelected.withAlpha(0.35f) : fill);
        graphics.fillRoundedRectangle(bounds, 3.0f);
        graphics.setColour(selected ? clipSelected : border);
        graphics.drawRoundedRectangle(bounds, 3.0f, 1.0f);
        graphics.setColour(juce::Colours::white);
        graphics.drawText(label, bounds.reduced(4.0f, 2.0f).toNearestInt(), juce::Justification::centredLeft);
    };

    for (const auto& clip : document.patternClips())
    {
        const auto startSample = core::sampleForPatternStep(clip.startStep, rate, milliBpm, milliPercent);
        const auto endSample = core::sampleForPatternStep(clip.startStep + clip.lengthSteps, rate, milliBpm, milliPercent);
        const float x = 8.0f + static_cast<float>(static_cast<double>(startSample) / static_cast<double>(rate) * pps);
        const float width = juce::jmax(8.0f,
            static_cast<float>(static_cast<double>(endSample - startSample) / static_cast<double>(rate) * pps));
        juce::String label = "Pattern";
        if (const auto* pattern = document.findPattern(clip.patternId))
            label = juce::String::fromUTF8(pattern->name().c_str());
        const bool selected = selectedKind == ClipKind::Pattern && clip.id == selectedClipId;
        drawClip(x, width, patternBounds, selected, patternFill, patternBorder, label);
    }

    for (const auto& clip : document.pianoRollClips())
    {
        const auto startSample = core::sampleForMusicalTick(clip.startTick, rate, milliBpm);
        const auto endSample = core::sampleForMusicalTick(clip.startTick + clip.lengthTicks, rate, milliBpm);
        const float x = 8.0f + static_cast<float>(static_cast<double>(startSample) / static_cast<double>(rate) * pps);
        const float width = juce::jmax(8.0f,
            static_cast<float>(static_cast<double>(endSample - startSample) / static_cast<double>(rate) * pps));
        juce::String label = "Piano Roll";
        if (const auto* sequence = document.findPianoRollSequence(clip.sequenceId))
            label = juce::String::fromUTF8(sequence->name().c_str());
        const bool selected = selectedKind == ClipKind::PianoRoll && clip.id == selectedClipId;
        drawClip(x, width, pianoBounds, selected, pianoFill, pianoBorder, label);
    }

    const float playX = 8.0f + static_cast<float>(playheadSeconds * pps);
    graphics.setColour(juce::Colours::white);
    graphics.drawLine(playX, static_cast<float>(patternBounds.getY()), playX,
                       static_cast<float>(pianoBounds.getBottom()), 1.2f);
}

void PlaylistComponent::mouseDown(const juce::MouseEvent& event)
{
    const auto rate = static_cast<std::int64_t>(sampleRate());
    const auto milliBpm = document.tempo().milliBpm();
    const auto milliPercent = document.swing().milliPercent();
    const auto pps = pixelsPerSecond();
    const auto x = static_cast<float>(event.x);
    selectedClipId = {};
    selectedKind = ClipKind::None;

    auto hit = [&](std::int64_t startSample, std::int64_t endSample) -> bool
    {
        const float clipX = 8.0f + static_cast<float>(static_cast<double>(startSample) / static_cast<double>(rate) * pps);
        const float width = juce::jmax(8.0f,
            static_cast<float>(static_cast<double>(endSample - startSample) / static_cast<double>(rate) * pps));
        return x >= clipX && x < clipX + width;
    };

    if (patternLane().contains(event.getPosition()))
    {
        for (const auto& clip : document.patternClips())
        {
            const auto startSample = core::sampleForPatternStep(clip.startStep, rate, milliBpm, milliPercent);
            const auto endSample = core::sampleForPatternStep(clip.startStep + clip.lengthSteps, rate, milliBpm, milliPercent);
            if (hit(startSample, endSample))
            {
                selectedClipId = clip.id;
                selectedKind = ClipKind::Pattern;
            }
        }
    }
    else if (pianoRollLane().contains(event.getPosition()))
    {
        for (const auto& clip : document.pianoRollClips())
        {
            const auto startSample = core::sampleForMusicalTick(clip.startTick, rate, milliBpm);
            const auto endSample = core::sampleForMusicalTick(clip.startTick + clip.lengthTicks, rate, milliBpm);
            if (hit(startSample, endSample))
            {
                selectedClipId = clip.id;
                selectedKind = ClipKind::PianoRoll;
            }
        }
    }

    syncEditors();
    repaint();
}

void PlaylistComponent::refreshFromModel()
{
    if (selectedKind == ClipKind::Pattern && document.findPatternClip(selectedClipId) == nullptr)
    {
        selectedClipId = {};
        selectedKind = ClipKind::None;
    }
    if (selectedKind == ClipKind::PianoRoll && document.findPianoRollClip(selectedClipId) == nullptr)
    {
        selectedClipId = {};
        selectedKind = ClipKind::None;
    }
    deleteButton.setEnabled(selectedKind != ClipKind::None);
    syncEditors();
    repaint();
}

void PlaylistComponent::syncEditors()
{
    if (selectedKind == ClipKind::Pattern)
    {
        if (const auto* clip = document.findPatternClip(selectedClipId))
        {
            startCaption.setText("Start Step", juce::dontSendNotification);
            startEditor.setText(juce::String(static_cast<juce::int64>(clip->startStep)), juce::dontSendNotification);
            lengthEditor.setText(juce::String(static_cast<juce::int64>(clip->lengthSteps)), juce::dontSendNotification);
            return;
        }
    }
    if (selectedKind == ClipKind::PianoRoll)
    {
        if (const auto* clip = document.findPianoRollClip(selectedClipId))
        {
            startCaption.setText("Start Tick", juce::dontSendNotification);
            startEditor.setText(juce::String(static_cast<juce::int64>(clip->startTick)), juce::dontSendNotification);
            lengthEditor.setText(juce::String(static_cast<juce::int64>(clip->lengthTicks)), juce::dontSendNotification);
            return;
        }
    }

    startCaption.setText("Start", juce::dontSendNotification);
    if (const auto* pattern = document.selectedPattern())
        lengthEditor.setText(juce::String(pattern->stepCount()), juce::dontSendNotification);
}

void PlaylistComponent::addSelectedPattern()
{
    const auto* pattern = document.selectedPattern();
    if (pattern == nullptr)
        return;
    const auto start = juce::jmax(static_cast<std::int64_t>(0),
                                   static_cast<std::int64_t>(startEditor.getText().getLargeIntValue()));
    const auto length = pattern->stepCount();
    core::EntityId created;
    if (!history.perform(document, "Add Pattern Clip", [&]
        {
            created = document.addPatternClip(pattern->id(), start, length);
            return !created.empty();
        }))
        return;
    const auto id = created;
    selectedClipId = id;
    selectedKind = ClipKind::Pattern;
    refreshFromModel();
    if (onPlaylistEdited)
        onPlaylistEdited();
}

void PlaylistComponent::addSelectedPianoRoll()
{
    const auto* sequence = document.selectedPianoRollSequence();
    if (sequence == nullptr)
        return;
    const auto start = juce::jmax(static_cast<core::MusicalTick>(0),
                                   static_cast<core::MusicalTick>(startEditor.getText().getLargeIntValue()));
    const auto length = juce::jmax(sequence->endTick(), core::ticksPerSixteenth);
    core::EntityId created;
    if (!history.perform(document, "Add Piano Roll Clip", [&]
        {
            created = document.addPianoRollClip(sequence->id(), start, length);
            return !created.empty();
        }))
        return;
    const auto id = created;
    selectedClipId = id;
    selectedKind = ClipKind::PianoRoll;
    refreshFromModel();
    if (onPlaylistEdited)
        onPlaylistEdited();
}

void PlaylistComponent::deleteSelectedClip()
{
    removeSelectedClip();
}

bool PlaylistComponent::hasSelectedClip() const noexcept
{
    return selectedKind != ClipKind::None && !selectedClipId.empty();
}

void PlaylistComponent::removeSelectedClip()
{
    const auto label = selectedKind == ClipKind::PianoRoll ? "Delete Piano Roll Clip" : "Delete Pattern Clip";
    bool removed = false;
    if (!history.perform(document, label, [&]
        {
            if (selectedKind == ClipKind::Pattern)
                removed = document.removePatternClip(selectedClipId);
            else if (selectedKind == ClipKind::PianoRoll)
                removed = document.removePianoRollClip(selectedClipId);
            return removed;
        }))
        return;
    selectedClipId = {};
    selectedKind = ClipKind::None;
    refreshFromModel();
    if (onPlaylistEdited)
        onPlaylistEdited();
}

void PlaylistComponent::applyPlacement()
{
    const auto start = static_cast<std::int64_t>(startEditor.getText().getLargeIntValue());
    const auto length = static_cast<std::int64_t>(lengthEditor.getText().getLargeIntValue());
    const auto label = selectedKind == ClipKind::PianoRoll ? "Move Piano Roll Clip" : "Move Pattern Clip";
    if (!history.perform(document, label, [&]
        {
            if (selectedKind == ClipKind::Pattern)
                return document.setPatternClipPlacement(selectedClipId, start, length);
            if (selectedKind == ClipKind::PianoRoll)
                return document.setPianoRollClipPlacement(selectedClipId, start, length);
            return false;
        }))
    {
        syncEditors();
        return;
    }
    refreshFromModel();
    if (onPlaylistEdited)
        onPlaylistEdited();
}

bool PlaylistComponent::isInterestedInDragSource(const SourceDetails& details)
{
    std::string path;
    return parseMidiFileDragDescription(details.description, path);
}

void PlaylistComponent::itemDragEnter(const SourceDetails&)
{
    dropArmed = true;
    repaint();
}

void PlaylistComponent::itemDragMove(const SourceDetails&)
{
    dropArmed = true;
    repaint();
}

void PlaylistComponent::itemDragExit(const SourceDetails&)
{
    dropArmed = false;
    repaint();
}

void PlaylistComponent::itemDropped(const SourceDetails& details)
{
    dropArmed = false;
    std::string path;
    if (!parseMidiFileDragDescription(details.description, path))
    {
        repaint();
        return;
    }
    if (!pianoRollLane().contains(details.localPosition))
    {
        if (onImportStatus)
            onImportStatus(false, "Drop MIDI on the Piano Roll lane");
        repaint();
        return;
    }

    const auto startTick = essekstudio::engine::musicalTicksFromArrangementX(details.localPosition.x,
                                                                essekstudio::engine::playlistLaneOriginX,
                                                                pixelsPerSecond(),
                                                                document.tempo().milliBpm());
    essekstudio::engine::MidiImportApplyResult result;
    history.perform(document, "Import MIDI to Arrangement", [&]
    {
        result = essekstudio::engine::importMidiToArrangement(document, path, startTick);
        return result.ok;
    });
    if (result.ok && !result.clipIds.empty())
    {
        selectedClipId = result.clipIds.front();
        selectedKind = ClipKind::PianoRoll;
    }
    refreshFromModel();
    if (onImportStatus)
        onImportStatus(result.ok, result.ok ? result.message : result.error);
    if (result.ok && onPlaylistEdited)
        onPlaylistEdited();
    repaint();
}

} // namespace essekstudio::app

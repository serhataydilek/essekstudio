#include "PlaylistComponent.h"

#include <essekstudio/core/Swing.h>

namespace essekstudio::app {
namespace {

const auto laneBackground = juce::Colour(0xff101010);
const auto clipFill = juce::Colour(0xff2a4a6a);
const auto clipSelected = juce::Colour(0xffc4a35a);
const auto clipBorder = juce::Colour(0xff4a7a9a);

} // namespace

PlaylistComponent::PlaylistComponent(engine::AudioEngine& audioEngine, core::ProjectDocument& projectDocument)
    : engine(audioEngine),
      document(projectDocument)
{
    headerLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    startCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    lengthCaption.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    startCaption.setText("Start Step", juce::dontSendNotification);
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
    addAndMakeVisible(addButton);
    addAndMakeVisible(applyButton);
    addAndMakeVisible(deleteButton);

    addButton.onClick = [this] { addSelectedPattern(); };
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

void PlaylistComponent::resized()
{
    auto bounds = getLocalBounds().reduced(8, 6);
    auto row = bounds.removeFromTop(24);
    headerLabel.setBounds(row.removeFromLeft(80));
    row.removeFromLeft(8);
    startCaption.setBounds(row.removeFromLeft(72));
    startEditor.setBounds(row.removeFromLeft(64));
    row.removeFromLeft(8);
    lengthCaption.setBounds(row.removeFromLeft(52));
    lengthEditor.setBounds(row.removeFromLeft(64));
    row.removeFromLeft(8);
    addButton.setBounds(row.removeFromLeft(130));
    row.removeFromLeft(6);
    applyButton.setBounds(row.removeFromLeft(64));
    row.removeFromLeft(6);
    deleteButton.setBounds(row.removeFromLeft(90));
}

void PlaylistComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(laneBackground);
    graphics.setColour(juce::Colour(0xff2a2a2a));
    graphics.drawRect(getLocalBounds());

    auto lane = getLocalBounds().reduced(8, 6);
    lane.removeFromTop(28);
    const auto rate = static_cast<std::int64_t>(sampleRate());
    const auto milliBpm = document.tempo().milliBpm();
    const auto milliPercent = document.swing().milliPercent();
    const auto pps = pixelsPerSecond();

    for (const auto& clip : document.patternClips())
    {
        const auto startSample = core::sampleForPatternStep(clip.startStep, rate, milliBpm, milliPercent);
        const auto endSample = core::sampleForPatternStep(clip.startStep + clip.lengthSteps, rate, milliBpm, milliPercent);
        const float x = 8.0f + static_cast<float>(static_cast<double>(startSample) / static_cast<double>(rate) * pps);
        const float width = juce::jmax(8.0f,
            static_cast<float>(static_cast<double>(endSample - startSample) / static_cast<double>(rate) * pps));
        auto bounds = juce::Rectangle<float>(x, static_cast<float>(lane.getY()), width,
                                             static_cast<float>(lane.getHeight()));
        const bool selected = clip.id == selectedClipId;
        graphics.setColour(selected ? clipSelected.withAlpha(0.35f) : clipFill);
        graphics.fillRoundedRectangle(bounds, 3.0f);
        graphics.setColour(selected ? clipSelected : clipBorder);
        graphics.drawRoundedRectangle(bounds, 3.0f, 1.0f);

        juce::String label = "Pattern";
        if (const auto* pattern = document.findPattern(clip.patternId))
            label = juce::String::fromUTF8(pattern->name().c_str());
        graphics.setColour(juce::Colours::white);
        graphics.drawText(label, bounds.reduced(4.0f, 2.0f).toNearestInt(), juce::Justification::centredLeft);
    }

    const float playX = 8.0f + static_cast<float>(playheadSeconds * pps);
    graphics.setColour(juce::Colours::white);
    graphics.drawLine(playX, static_cast<float>(lane.getY()), playX, static_cast<float>(lane.getBottom()), 1.2f);
}

void PlaylistComponent::mouseDown(const juce::MouseEvent& event)
{
    auto lane = getLocalBounds().reduced(8, 6);
    lane.removeFromTop(28);
    if (!lane.contains(event.getPosition()))
        return;

    const auto rate = static_cast<std::int64_t>(sampleRate());
    const auto milliBpm = document.tempo().milliBpm();
    const auto milliPercent = document.swing().milliPercent();
    const auto pps = pixelsPerSecond();
    const auto x = static_cast<float>(event.x);
    selectedClipId = {};
    for (const auto& clip : document.patternClips())
    {
        const auto startSample = core::sampleForPatternStep(clip.startStep, rate, milliBpm, milliPercent);
        const auto endSample = core::sampleForPatternStep(clip.startStep + clip.lengthSteps, rate, milliBpm, milliPercent);
        const float clipX = 8.0f + static_cast<float>(static_cast<double>(startSample) / static_cast<double>(rate) * pps);
        const float width = juce::jmax(8.0f,
            static_cast<float>(static_cast<double>(endSample - startSample) / static_cast<double>(rate) * pps));
        if (x >= clipX && x < clipX + width)
            selectedClipId = clip.id;
    }
    syncEditors();
    repaint();
}

void PlaylistComponent::refreshFromModel()
{
    if (document.findPatternClip(selectedClipId) == nullptr)
        selectedClipId = {};
    deleteButton.setEnabled(document.findPatternClip(selectedClipId) != nullptr);
    syncEditors();
    repaint();
}

void PlaylistComponent::syncEditors()
{
    if (const auto* clip = document.findPatternClip(selectedClipId))
    {
        startEditor.setText(juce::String(static_cast<juce::int64>(clip->startStep)), juce::dontSendNotification);
        lengthEditor.setText(juce::String(static_cast<juce::int64>(clip->lengthSteps)), juce::dontSendNotification);
        return;
    }

    if (const auto* pattern = document.selectedPattern())
        lengthEditor.setText(juce::String(pattern->stepCount()), juce::dontSendNotification);
}

void PlaylistComponent::addSelectedPattern()
{
    const auto* pattern = document.selectedPattern();
    if (pattern == nullptr)
        return;
    const auto start = juce::jmax(static_cast<std::int64_t>(0), static_cast<std::int64_t>(startEditor.getText().getLargeIntValue()));
    const auto length = pattern->stepCount();
    const auto id = document.addPatternClip(pattern->id(), start, length);
    if (id.empty())
        return;
    selectedClipId = id;
    refreshFromModel();
    if (onPlaylistEdited)
        onPlaylistEdited();
}

void PlaylistComponent::removeSelectedClip()
{
    if (!document.removePatternClip(selectedClipId))
        return;
    selectedClipId = {};
    refreshFromModel();
    if (onPlaylistEdited)
        onPlaylistEdited();
}

void PlaylistComponent::applyPlacement()
{
    auto* clip = document.findPatternClip(selectedClipId);
    if (clip == nullptr)
        return;
    const auto start = static_cast<std::int64_t>(startEditor.getText().getLargeIntValue());
    const auto length = static_cast<std::int64_t>(lengthEditor.getText().getLargeIntValue());
    if (!document.setPatternClipPlacement(clip->id, start, length))
    {
        syncEditors();
        return;
    }
    refreshFromModel();
    if (onPlaylistEdited)
        onPlaylistEdited();
}

} // namespace essekstudio::app

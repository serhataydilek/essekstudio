#include "AudioFoundationComponent.h"
#include "SampleDrag.h"

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/SampleWorkflow.h>
#include <essekstudio/engine/TestToneRenderer.h>
#include <essekstudio/engine/Vst3HostedProcessor.h>

#include <algorithm>
#include <cmath>

namespace essekstudio::app {
namespace {

const auto background = juce::Colour(0xff121212);
const auto panel = juce::Colour(0xff1c1c1c);
const auto accent = juce::Colour(0xff3d9a6a);

juce::String makeLine(const juce::String& key, const juce::String& value)
{
    return key + ": " + value;
}

juce::String formatTransportTime(double seconds)
{
    if (!(seconds > 0.0) || !std::isfinite(seconds))
        seconds = 0.0;

    const auto totalMs = juce::jmax(0, static_cast<int>(std::llround(seconds * 1000.0)));
    const auto minutes = totalMs / 60000;
    const auto secs = (totalMs / 1000) % 60;
    const auto millis = totalMs % 1000;
    return juce::String::formatted("%02d:%02d.%03d", minutes, secs, millis);
}

} // namespace

TimelineLaneComponent::TimelineLaneComponent(engine::AudioEngine& audioEngine,
                                           core::ProjectDocument& projectDocument,
                                           core::ProjectHistory& projectHistory)
    : engine(audioEngine),
      document(projectDocument),
      history(projectHistory)
{
}

void TimelineLaneComponent::setPlayheadSeconds(double seconds)
{
    playheadSeconds = seconds > 0.0 ? seconds : 0.0;
}

void TimelineLaneComponent::setPixelsPerSecond(double pixels)
{
    pixelsPerSecond = pixels > 1.0 ? pixels : 1.0;
}

void TimelineLaneComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(juce::Colour(0xff101010));
    graphics.setColour(dropArmed ? juce::Colour(0xff5aa070) : juce::Colour(0xff2a2a2a));
    graphics.drawRect(getLocalBounds(), dropArmed ? 2 : 1);

    for (const auto& track : document.tracks())
    {
        for (const auto& clip : track.clips)
        {
            const auto startSeconds = core::ticksToSeconds(clip.timelineStartTicks);
            const auto durationSeconds = juce::jmax(0.05, core::ticksToSeconds(clip.durationTicks));
            const float x = static_cast<float>(startSeconds * pixelsPerSecond);
            const float width = static_cast<float>(durationSeconds * pixelsPerSecond);
            auto clipBounds = juce::Rectangle<float>(x + 4.0f, 10.0f, width, static_cast<float>(getHeight() - 20));
            graphics.setColour(juce::Colour(0xff244a38));
            graphics.fillRoundedRectangle(clipBounds, 4.0f);
            graphics.setColour(accent);
            graphics.drawRoundedRectangle(clipBounds, 4.0f, 1.0f);

            if (const auto* prepared = engine.preparedAsset(clip.assetId))
            {
                const auto& envelope = prepared->waveform;
                if (envelope.bucketCount > 1 && envelope.minima.size() == envelope.maxima.size())
                {
                    juce::Path path;
                    const float mid = clipBounds.getCentreY();
                    const float amp = clipBounds.getHeight() * 0.42f;
                    for (int i = 0; i < envelope.bucketCount; ++i)
                    {
                        const float px = clipBounds.getX()
                                         + clipBounds.getWidth() * static_cast<float>(i)
                                               / static_cast<float>(envelope.bucketCount - 1);
                        const float py = mid - envelope.maxima[static_cast<std::size_t>(i)] * amp;
                        if (i == 0)
                            path.startNewSubPath(px, py);
                        else
                            path.lineTo(px, py);
                    }
                    graphics.setColour(juce::Colour(0xff8fd5b0));
                    graphics.strokePath(path, juce::PathStrokeType(1.2f));
                }
            }

            graphics.setColour(juce::Colours::white);
            graphics.setFont(12.0f);
            auto name = juce::String("clip");
            if (const auto* asset = document.findAsset(clip.assetId))
                name = asset->originalFileName;
            graphics.drawText(name, clipBounds.reduced(6.0f, 4.0f).toNearestInt(), juce::Justification::topLeft);
        }
    }

    if (dropArmed && dropPreviewX >= 0)
    {
        const float x = static_cast<float>(dropPreviewX);
        graphics.setColour(juce::Colour(0x665aa070));
        graphics.fillRect(x, 8.0f, 48.0f, static_cast<float>(getHeight() - 16));
        graphics.setColour(juce::Colour(0xff8fd5b0));
        graphics.drawRect(x, 8.0f, 48.0f, static_cast<float>(getHeight() - 16), 1.0f);
    }

    const float playX = 4.0f + static_cast<float>(playheadSeconds * pixelsPerSecond);
    graphics.setColour(juce::Colours::white);
    graphics.drawLine(playX, 0.0f, playX, static_cast<float>(getHeight()), 1.2f);
}

bool TimelineLaneComponent::isInterestedInDragSource(const SourceDetails& details)
{
    engine::SampleSource source;
    return parseSampleDragDescription(details.description, source);
}

void TimelineLaneComponent::itemDragEnter(const SourceDetails& details)
{
    dropArmed = true;
    dropPreviewX = details.localPosition.x;
    repaint();
}

void TimelineLaneComponent::itemDragMove(const SourceDetails& details)
{
    dropPreviewX = details.localPosition.x;
    repaint();
}

void TimelineLaneComponent::itemDragExit(const SourceDetails&)
{
    dropArmed = false;
    dropPreviewX = -1;
    repaint();
}

void TimelineLaneComponent::itemDropped(const SourceDetails& details)
{
    dropArmed = false;
    dropPreviewX = -1;
    engine::SampleSource source;
    if (!parseSampleDragDescription(details.description, source))
    {
        repaint();
        return;
    }
    const auto ticks = engine::timelineTicksFromArrangementX(details.localPosition.x,
                                                          engine::arrangementLaneOriginX,
                                                          pixelsPerSecond);
    engine::SampleDropResult result;
    const auto label = source.kind == engine::SampleSource::Kind::ProjectAsset
                            ? "Drop Sample to Arrangement"
                            : "Import Sample to Arrangement";
    history.perform(document, label, [&]
    {
        result = engine::dropSampleToArrangement(document, source, ticks);
        return result.ok;
    });
    if (result.ok && onClipDropped)
        onClipDropped(result.assetId);
    repaint();
}

AudioFoundationComponent::AudioFoundationComponent(engine::AudioEngine& audioEngine)
    : engine(audioEngine),
      timeline(audioEngine, document, history),
      playlist(audioEngine, document, history),
      channelRack(document, history),
      pianoRoll(pianoRollEditor, document, history),
      mixer(document, history),
      browser(document, audioEngine.pluginCatalog()),
      deviceSelector(audioEngine.deviceManager(), 0, 0, 1, 2, false, false, true, false)
{
    pianoRollEditor.bind(document);
    setWantsKeyboardFocus(true);
    pianoRoll.refreshFromModel();
    title.setText("essekstudio audio foundation", juce::dontSendNotification);
    title.setColour(juce::Label::textColourId, juce::Colours::white);
    title.setFont(juce::FontOptions(22.0f, juce::Font::bold));

    for (auto* label : { &deviceLabel, &typeLabel, &sampleRateLabel, &bufferLabel,
                         &statusLabel, &cpuLabel, &xrunLabel, &availableTypesLabel,
                         &preferencesLabel, &transportStateLabel, &transportTimeLabel,
                         &transportSamplesLabel, &errorLabel,                          &projectStatusLabel,
                         &projectPathLabel,                          &persistenceLabel, &importStatusLabel, &assetLabel, &samplerLabel, &meterCaption,
                         &startCaption, &offsetCaption, &durationCaption, &gainCaption,
                         &panCaption, &mixerCaption, &loopLengthCaption, &exportRateCaption, &exportStatusLabel,
                         &bpmCaption, &swingCaption, &modeCaption, &midiCaption, &midiSourceLabel })
    {
        label->setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        addAndMakeVisible(*label);
    }

    meterCaption.setText("Output peak", juce::dontSendNotification);
    startCaption.setText("Clip start (s)", juce::dontSendNotification);
    offsetCaption.setText("Source offset (s)", juce::dontSendNotification);
    durationCaption.setText("Duration (s)", juce::dontSendNotification);
    gainCaption.setText("Gain (dB)", juce::dontSendNotification);
    panCaption.setText("Pan L/C/R", juce::dontSendNotification);
    mixerCaption.setText("Mixer", juce::dontSendNotification);
    loopLengthCaption.setText("Loop length (s)", juce::dontSendNotification);
    exportRateCaption.setText("Export Hz", juce::dontSendNotification);
    bpmCaption.setText("BPM", juce::dontSendNotification);
    swingCaption.setText("Swing%", juce::dontSendNotification);
    modeCaption.setText("Mode", juce::dontSendNotification);
    midiCaption.setText("MIDI Input", juce::dontSendNotification);
    errorLabel.setColour(juce::Label::textColourId, juce::Colour(0xffd08080));
    addAndMakeVisible(title);
    addAndMakeVisible(recordButton);
    addAndMakeVisible(recordArmButton);
    addAndMakeVisible(recordingLabel);
    recordButton.setWantsKeyboardFocus(false);
    recordArmButton.setWantsKeyboardFocus(false);
    recordArmButton.setColour(juce::ToggleButton::textColourId, juce::Colours::white);
    recordingLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    recordButton.onClick = [this] { toggleRecording(); };
    recordArmButton.onClick = [this]
    {
        if (recordArmButton.getToggleState())
        {
            if (!engine.armRecording(document.selectedPianoRollSequenceId()))
                setPersistenceMessage("Cannot arm this sequence while a take is unfinished");
        }
        else { engine.recording().disarm(); engine.panicLiveMidi(); }
        refreshRecording();
    };
    addAndMakeVisible(playButton);
    addAndMakeVisible(stopButton);
    addAndMakeVisible(returnButton);
    addAndMakeVisible(triggerSamplerButton);
    addAndMakeVisible(bpmEditor);
    addAndMakeVisible(swingEditor);
    addAndMakeVisible(modeBox);
    addAndMakeVisible(midiBox);
    addAndMakeVisible(midiRefreshButton);
    addAndMakeVisible(midiPanicButton);
    addAndMakeVisible(midiActivity);
    addAndMakeVisible(toneButton);
    addAndMakeVisible(restartButton);
    addAndMakeVisible(closeAudioButton);
    addAndMakeVisible(reopenButton);
    addAndMakeVisible(settingsButton);
    addAndMakeVisible(importButton);
    addAndMakeVisible(saveProjectButton);
    addAndMakeVisible(openProjectButton);
    addAndMakeVisible(undoButton);
    addAndMakeVisible(redoButton);
    addAndMakeVisible(exportWavButton);
    addAndMakeVisible(exportRateBox);
    addAndMakeVisible(startEditor);
    addAndMakeVisible(offsetEditor);
    addAndMakeVisible(durationEditor);
    addAndMakeVisible(gainEditor);
    addAndMakeVisible(panSlider);
    addAndMakeVisible(mixerBox);
    addAndMakeVisible(loopButton);
    addAndMakeVisible(loopLengthEditor);
    addAndMakeVisible(applyClipButton);
    addAndMakeVisible(meterBar);
    addAndMakeVisible(timeline);
    addAndMakeVisible(playlist);
    addAndMakeVisible(channelRack);
    addAndMakeVisible(pianoRoll);
    addAndMakeVisible(mixer);
    addAndMakeVisible(browser);
    addAndMakeVisible(showBrowserButton);
    showBrowserButton.setVisible(false);
    addAndMakeVisible(arrangementTab);
    addAndMakeVisible(pianoRollTab);
    addAndMakeVisible(mixerTab);
    addChildComponent(deviceSelector);

    toneButton.setColour(juce::ToggleButton::textColourId, juce::Colours::white);
    startEditor.setText("0.000");
    offsetEditor.setText("0.000");
    durationEditor.setText("0.000");
    gainEditor.setText("0.0");
    loopLengthEditor.setText("0.000");
    startEditor.setInputRestrictions(16, "0123456789.");
    offsetEditor.setInputRestrictions(16, "0123456789.");
    durationEditor.setInputRestrictions(16, "0123456789.");
    gainEditor.setInputRestrictions(16, "-0123456789.");
    loopLengthEditor.setInputRestrictions(16, "0123456789.");
    bpmEditor.setInputRestrictions(12, "0123456789.");
    bpmEditor.setText("120", juce::dontSendNotification);
    bpmEditor.setJustification(juce::Justification::centred);
    swingEditor.setInputRestrictions(12, "0123456789.");
    swingEditor.setText("50", juce::dontSendNotification);
    swingEditor.setJustification(juce::Justification::centred);
    panSlider.setRange(core::minClipPan, core::maxClipPan, 0.01);
    panSlider.setValue(0.0, juce::dontSendNotification);
    panSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    panSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 20);
    loopButton.setColour(juce::ToggleButton::textColourId, juce::Colours::white);
    exportRateBox.addItem("44100", 44100);
    exportRateBox.addItem("48000", 48000);
    exportRateBox.addItem("96000", 96000);
    exportRateBox.setSelectedId(48000, juce::dontSendNotification);

    playButton.onClick = [this] { engine.play(); };
    stopButton.onClick = [this] { engine.stop(); };
    returnButton.onClick = [this] { engine.returnToStart(); };
    triggerSamplerButton.onClick = [this] { engine.triggerSamplerNow(); };
    bpmEditor.onReturnKey = [this] { applyTempo(); };
    bpmEditor.onFocusLost = [this] { applyTempo(); };
    swingEditor.onReturnKey = [this] { applySwing(); };
    swingEditor.onFocusLost = [this] { applySwing(); };
    modeBox.addItem("Pattern", 1);
    modeBox.addItem("Song", 2);
    modeBox.addItem("Piano Roll", 3);
    modeBox.setSelectedId(1, juce::dontSendNotification);
    modeBox.onChange = [this]
    {
        const auto id = modeBox.getSelectedId();
        engine.setPlaybackMode(id == 2 ? engine::PlaybackMode::Song
                                       : (id == 3 ? engine::PlaybackMode::PianoRoll
                                                  : engine::PlaybackMode::Pattern));
    };
    midiRefreshButton.onClick = [this]
    {
        engine.refreshMidiInputs();
        rebuildMidiDeviceChoices();
    };
    midiPanicButton.onClick = [this] { engine.panicLiveMidi(); };
    midiBox.onChange = [this] { applyMidiFromBox(); };
    midiActivity.setText(juce::CharPointer_UTF8("\xe2\x97\x8f"), juce::dontSendNotification);
    midiActivity.setJustificationType(juce::Justification::centred);
    midiActivity.setColour(juce::Label::textColourId, juce::Colour(0xff3a3a3a));
    rebuildMidiDeviceChoices();
    restartButton.onClick = [this] { engine.restartAudio(); };
    closeAudioButton.onClick = [this] { engine.closeAudioOutput(); };
    reopenButton.onClick = [this] { engine.reopenAudioOutput(); };
    applyClipButton.onClick = [this] { applyClipEdits(); };
    importButton.onClick = [this] { importWav(); };
    saveProjectButton.onClick = [this] { saveProject(); };
    openProjectButton.onClick = [this] { openProject(); };
    undoButton.onClick = [this] { undoEdit(); };
    redoButton.onClick = [this] { redoEdit(); };
    exportWavButton.onClick = [this] { exportWav(); };
    toneButton.onClick = [this]
    {
        engine.setToneEnabled(toneButton.getToggleState());
    };
    settingsButton.onClick = [this]
    {
        settingsVisible = !settingsVisible;
        deviceSelector.setVisible(settingsVisible);
        const auto settingsText = settingsVisible ? "Hide Settings" : "Audio Settings";
        settingsButton.setButtonText(settingsText);
        settingsButton.setTitle(settingsText);
        resized();
    };

    engine.setAssetPreparedCallback([this](core::EntityId assetId, bool ok, std::string error)
    {
        if (auto* asset = document.findAsset(assetId))
        {
            if (ok)
            {
                if (const auto* prepared = engine.preparedAsset(assetId))
                {
                    asset->sourceSampleRate = prepared->sourceSampleRate;
                    asset->sourceChannelCount = prepared->channelCount;
                    asset->sourceFrameCount = prepared->frameCount;
                    asset->missing = false;
                    const auto duration = core::samplesToTicks(prepared->frameCount,
                                                              std::llround(prepared->sourceSampleRate));
                    for (const auto& track : document.tracks())
                    {
                        for (const auto& clip : track.clips)
                        {
                            if (clip.assetId == assetId && clip.durationTicks == 0)
                                document.setClipDuration(clip.id, duration);
                        }
                    }
                }
            }
            else
            {
                asset->missing = true;
                projectStatusLabel.setText(makeLine("Project", error), juce::dontSendNotification);
            }
        }
        engine.setProject(document);
        syncEditorsFromDocument();
        timeline.repaint();
        channelRack.refreshFromModel();
        playlist.refreshFromModel();
        browser.refreshFromModel();
    });

    engine.setProject(document);
    channelRack.onPatternEdited = [this]
    {
        publishDocument();
        playlist.refreshFromModel();
        refreshUndoRedo();
    };
    channelRack.onSampleDropped = [this](core::EntityId assetId)
    {
        prepareImportedAsset(assetId);
        refreshUndoRedo();
    };
    timeline.onClipDropped = [this](core::EntityId assetId)
    {
        prepareImportedAsset(assetId);
        publishDocument();
        syncEditorsFromDocument();
        refreshUndoRedo();
    };
    playlist.onPlaylistEdited = [this]
    {
        publishDocument();
        channelRack.refreshFromModel();
        pianoRoll.refreshFromModel();
        refreshUndoRedo();
    };
    playlist.onImportStatus = [this](bool, const std::string& message)
    {
        importStatusLabel.setText(makeLine("Import", message.empty() ? "-" : juce::String::fromUTF8(message.c_str())),
                                  juce::dontSendNotification);
        pianoRoll.refreshFromModel();
        playlist.refreshFromModel();
        refreshUndoRedo();
    };
    pianoRoll.onInstrumentMenu = [this]
    {
        auto* sequence = document.selectedPianoRollSequence();
        if (!sequence) return;
        juce::PopupMenu menu;
        menu.addItem(1, "Assign VST3 instrument...");
        if (sequence->instrument())
        {
            const auto& slot = sequence->instrument()->slot;
            menu.addItem(2, "Open editor", !engine.hostedPlugins().isMissing(slot.id));
            menu.addItem(3, "Enabled", true, !slot.bypass);
            menu.addItem(4, "Remove instrument");
            menu.addItem(5, "Retry unavailable instrument");
        }
        const auto sequenceId = sequence->id();
        menu.showMenuAsync(juce::PopupMenu::Options(), [safe = juce::Component::SafePointer<AudioFoundationComponent>(this), sequenceId](int choice)
        {
            if (!safe) return;
            auto* sequence = safe->document.findPianoRollSequence(sequenceId);
            if (!sequence) return;
            if (choice == 1) { safe->showPluginChooser(true); return; }
            if (!sequence->instrument()) return;
            const auto id = sequence->instrument()->slot.id;
            if (choice == 2) { safe->openPluginEditor(id); return; }
            if (choice == 5) { safe->recoverPlugin(id); return; }
            if (choice != 3 && choice != 4) return;
            safe->closePluginEditor(id);
            safe->history.perform(safe->document, "Change instrument", [&]
            {
                if (choice == 4) sequence->clearInstrument();
                else sequence->instrument()->slot.bypass = !sequence->instrument()->slot.bypass;
                return true;
            });
            safe->publishDocument();
            safe->pianoRoll.refreshFromModel();
            safe->refreshUndoRedo();
        });
    };
    pianoRoll.onInstrumentMissing = [this](const core::EntityId& id) { return engine.hostedPlugins().isMissing(id); };
    pianoRoll.onEdited = [this]
    {
        publishDocument();
        refreshUndoRedo();
    };
    pianoRoll.onImportStatus = [this](bool, const std::string& message)
    {
        importStatusLabel.setText(makeLine("Import", message.empty() ? "-" : juce::String::fromUTF8(message.c_str())),
                                  juce::dontSendNotification);
        pianoRoll.refreshFromModel();
        playlist.refreshFromModel();
        channelRack.refreshFromModel();
        refreshUndoRedo();
    };
    mixer.onEdited = [this]
    {
        refreshPluginEditors();
        publishDocument();
        syncClipMixerChoices();
        channelRack.refreshFromModel();
        pianoRoll.refreshFromModel();
        refreshUndoRedo();
    };
    mixer.onChooseVst3 = [this] { showPluginChooser(); };
    mixer.onOpenPlugin = [this](const core::EntityId& id) { openPluginEditor(id); };
    mixer.onRecoverPlugin = [this](const core::EntityId& id) { recoverPlugin(id); };
    mixer.isPluginMissing = [this](const core::EntityId& id)
    {
        return engine.hostedPlugins().isMissing(id);
    };
    mixer.pluginHasEditor = [this](const core::EntityId& id)
    {
        auto* processor = engine.hostedPlugins().controlProcessor(id);
        return processor != nullptr && processor->hasEditor();
    };
    mixer.pluginLatency = [this](const core::EntityId& id)
    {
        return engine.hostedPlugins().latencySamples(id);
    };
    engine.setPluginDirtyCallback({});
    mixerBox.onChange = [this]
    {
        if (rebuildingClipMixer)
            return;
        auto* clip = document.firstClip();
        const auto index = mixerBox.getSelectedItemIndex();
        if (clip == nullptr || index < 0 || index >= static_cast<int>(document.mixerChannels().size()))
            return;
        const auto mixerId = document.mixerChannels()[static_cast<std::size_t>(index)].id;
        if (!history.perform(document, "Change Audio Clip Mixer Route", [&]
            {
                return document.setAudioClipMixerChannel(clip->id, mixerId);
            }))
            return;
        publishDocument();
        refreshUndoRedo();
    };
    arrangementTab.onClick = [this] { showWorkspace(0); };
    pianoRollTab.onClick = [this] { showWorkspace(1); };
    mixerTab.onClick = [this] { showWorkspace(2); };
    browser.onWidthChanged = [this](int width)
    {
        browserWidth = width;
        resized();
    };
    browser.onCollapsedChanged = [this](bool collapsed)
    {
        browserCollapsed = collapsed;
        showBrowserButton.setVisible(collapsed);
        resized();
    };
    showBrowserButton.onClick = [this]
    {
        browserCollapsed = false;
        browser.setCollapsed(false);
        showBrowserButton.setVisible(false);
        resized();
    };
    projectPathLabel.setText(makeLine("Project file", "-"), juce::dontSendNotification);
    setPersistenceMessage("No project file");
    suppressChromeKeyboardFocus();
    refreshUndoRedo();
    refreshStatus();
    startTimerHz(15);
    setSize(1280, 1520);
    showWorkspace(0);
}

AudioFoundationComponent::~AudioFoundationComponent()
{
    closeAllPluginEditors();
    engine.setPluginDirtyCallback({});
    engine.setAssetPreparedCallback({});
    stopTimer();
    if (exportCancel != nullptr)
        exportCancel->store(true, std::memory_order_release);
    if (exportThread.joinable())
        exportThread.join();
}

void AudioFoundationComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(background);
    graphics.setColour(panel);
    graphics.fillRoundedRectangle(getLocalBounds().reduced(18, 18).toFloat(), 8.0f);

    auto meterBounds = meterBar.getBounds().toFloat();
    graphics.setColour(juce::Colour(0xff101010));
    graphics.fillRoundedRectangle(meterBounds, 3.0f);
    graphics.setColour(accent);
    const float width = meterBounds.getWidth() * juce::jlimit(0.0f, 1.0f, displayedPeak / engine::TestToneRenderer::defaultGain);
    graphics.fillRoundedRectangle(meterBounds.withWidth(width), 3.0f);
}

void AudioFoundationComponent::resized()
{
    auto bounds = getLocalBounds().reduced(32, 28);
    title.setBounds(bounds.removeFromTop(32));
    bounds.removeFromTop(8);

    auto row = [&bounds]()
    {
        return bounds.removeFromTop(22);
    };

    deviceLabel.setBounds(row());
    typeLabel.setBounds(row());
    sampleRateLabel.setBounds(row());
    bufferLabel.setBounds(row());
    statusLabel.setBounds(row());
    cpuLabel.setBounds(row());
    xrunLabel.setBounds(row());
    availableTypesLabel.setBounds(row());
    preferencesLabel.setBounds(row());
    transportStateLabel.setBounds(row());
    transportTimeLabel.setBounds(row());
    transportSamplesLabel.setBounds(row());
    errorLabel.setBounds(row());
    projectStatusLabel.setBounds(row());
    projectPathLabel.setBounds(row());
    persistenceLabel.setBounds(row());
    importStatusLabel.setBounds(row());
    assetLabel.setBounds(row());
    samplerLabel.setBounds(row());
    bounds.removeFromTop(6);
    meterCaption.setBounds(row());
    meterBar.setBounds(bounds.removeFromTop(16));
    bounds.removeFromTop(12);

    auto transportRow = bounds.removeFromTop(28);
    playButton.setBounds(transportRow.removeFromLeft(90));
    transportRow.removeFromLeft(8);
    stopButton.setBounds(transportRow.removeFromLeft(90));
    transportRow.removeFromLeft(8);
    returnButton.setBounds(transportRow.removeFromLeft(140));
    transportRow.removeFromLeft(8);
    triggerSamplerButton.setBounds(transportRow.removeFromLeft(140));
    transportRow.removeFromLeft(8);
    bpmCaption.setBounds(transportRow.removeFromLeft(36));
    bpmEditor.setBounds(transportRow.removeFromLeft(72));
    transportRow.removeFromLeft(8);
    swingCaption.setBounds(transportRow.removeFromLeft(56));
    swingEditor.setBounds(transportRow.removeFromLeft(56));
    transportRow.removeFromLeft(8);
    modeCaption.setBounds(transportRow.removeFromLeft(40));
    modeBox.setBounds(transportRow.removeFromLeft(90));
    bounds.removeFromTop(8);

    auto recordingRow = bounds.removeFromTop(28);
    recordButton.setBounds(recordingRow.removeFromLeft(110));
    recordingRow.removeFromLeft(8);
    recordArmButton.setBounds(recordingRow.removeFromLeft(185));
    recordingLabel.setBounds(recordingRow);
    bounds.removeFromTop(4);
    auto midiRow = bounds.removeFromTop(28);
    midiCaption.setBounds(midiRow.removeFromLeft(72));
    midiBox.setBounds(midiRow.removeFromLeft(180));
    midiRow.removeFromLeft(8);
    midiRefreshButton.setBounds(midiRow.removeFromLeft(72));
    midiRow.removeFromLeft(8);
    midiPanicButton.setBounds(midiRow.removeFromLeft(64));
    midiRow.removeFromLeft(8);
    midiActivity.setBounds(midiRow.removeFromLeft(18));
    midiRow.removeFromLeft(8);
    midiSourceLabel.setBounds(midiRow);
    bounds.removeFromTop(8);

    auto deviceRow = bounds.removeFromTop(28);
    toneButton.setBounds(deviceRow.removeFromLeft(120));
    deviceRow.removeFromLeft(8);
    restartButton.setBounds(deviceRow.removeFromLeft(120));
    deviceRow.removeFromLeft(8);
    closeAudioButton.setBounds(deviceRow.removeFromLeft(110));
    deviceRow.removeFromLeft(8);
    reopenButton.setBounds(deviceRow.removeFromLeft(120));
    deviceRow.removeFromLeft(8);
    settingsButton.setBounds(deviceRow.removeFromLeft(130));
    bounds.removeFromTop(8);

    auto clipRow = bounds.removeFromTop(28);
    importButton.setBounds(clipRow.removeFromLeft(120));
    clipRow.removeFromLeft(8);
    startCaption.setBounds(clipRow.removeFromLeft(100));
    startEditor.setBounds(clipRow.removeFromLeft(80));
    clipRow.removeFromLeft(8);
    offsetCaption.setBounds(clipRow.removeFromLeft(120));
    offsetEditor.setBounds(clipRow.removeFromLeft(80));
    clipRow.removeFromLeft(8);
    applyClipButton.setBounds(clipRow.removeFromLeft(110));
    bounds.removeFromTop(8);

    auto mixRow = bounds.removeFromTop(28);
    durationCaption.setBounds(mixRow.removeFromLeft(90));
    durationEditor.setBounds(mixRow.removeFromLeft(70));
    mixRow.removeFromLeft(8);
    gainCaption.setBounds(mixRow.removeFromLeft(80));
    gainEditor.setBounds(mixRow.removeFromLeft(60));
    mixRow.removeFromLeft(8);
    panCaption.setBounds(mixRow.removeFromLeft(80));
    panSlider.setBounds(mixRow.removeFromLeft(180));
    mixRow.removeFromLeft(8);
    mixerCaption.setBounds(mixRow.removeFromLeft(48));
    mixerBox.setBounds(mixRow.removeFromLeft(120));
    bounds.removeFromTop(8);

    auto loopRow = bounds.removeFromTop(28);
    loopButton.setBounds(loopRow.removeFromLeft(80));
    loopRow.removeFromLeft(8);
    loopLengthCaption.setBounds(loopRow.removeFromLeft(120));
    loopLengthEditor.setBounds(loopRow.removeFromLeft(80));
    bounds.removeFromTop(8);

    auto projectRow = bounds.removeFromTop(28);
    saveProjectButton.setBounds(projectRow.removeFromLeft(130));
    projectRow.removeFromLeft(8);
    openProjectButton.setBounds(projectRow.removeFromLeft(130));
    projectRow.removeFromLeft(8);
    undoButton.setBounds(projectRow.removeFromLeft(72));
    projectRow.removeFromLeft(8);
    redoButton.setBounds(projectRow.removeFromLeft(72));
    projectRow.removeFromLeft(8);
    exportWavButton.setBounds(projectRow.removeFromLeft(120));
    projectRow.removeFromLeft(8);
    exportRateCaption.setBounds(projectRow.removeFromLeft(80));
    exportRateBox.setBounds(projectRow.removeFromLeft(90));
    bounds.removeFromTop(8);
    exportStatusLabel.setBounds(bounds.removeFromTop(22));
    bounds.removeFromTop(8);
    auto workspaceTabs = bounds.removeFromTop(26);
    arrangementTab.setBounds(workspaceTabs.removeFromLeft(110));
    workspaceTabs.removeFromLeft(4);
    pianoRollTab.setBounds(workspaceTabs.removeFromLeft(110));
    workspaceTabs.removeFromLeft(4);
    mixerTab.setBounds(workspaceTabs.removeFromLeft(80));
    bounds.removeFromTop(8);

    if (browserCollapsed)
    {
        showBrowserButton.setBounds(bounds.removeFromLeft(22));
        bounds.removeFromLeft(4);
        browser.setVisible(false);
    }
    else
    {
        showBrowserButton.setVisible(false);
        browser.setVisible(true);
        browser.setBounds(bounds.removeFromLeft(browserWidth));
        bounds.removeFromLeft(6);
    }

    if (pianoRoll.isVisible())
    {
        pianoRoll.setBounds(bounds);
    }
    else if (mixer.isVisible())
    {
        mixer.setBounds(bounds);
    }
    else
    {
        timeline.setBounds(bounds.removeFromTop(120));
        bounds.removeFromTop(10);
        playlist.setBounds(bounds.removeFromTop(168));
        bounds.removeFromTop(10);
        channelRack.setBounds(bounds.removeFromTop(280));
        bounds.removeFromTop(12);
        if (settingsVisible)
            deviceSelector.setBounds(bounds);
    }
}

void AudioFoundationComponent::timerCallback()
{
    refreshRecording();
    engine.drainHostedPlugins();
    if (engine.consumePluginDirty())
    {
        history.markUnsaved();
        refreshDirtyState();
    }
    browser.refreshPlugins();
    refreshStatus();
}

void AudioFoundationComponent::toggleRecording()
{
    if (!engine.recording().busy()) cancelActiveGesture();
    if (engine.recording().busy()) engine.panicLiveMidi();
    else if (!engine.beginRecording()) setPersistenceMessage("Arm the selected sequence and start an audio device before recording");
    refreshRecording();
}

void AudioFoundationComponent::refreshRecording()
{
    auto& recording = engine.recording();
    if (recording.state() == engine::RecordingState::TakeReady)
    {
        std::string error;
        if (engine.commitRecording(document, history, error))
        {
            publishDocument(); pianoRoll.refreshFromModel(); refreshUndoRedo();
            setPersistenceMessage("MIDI take committed");
        }
        else setPersistenceMessage(juce::String::fromUTF8(error.c_str()));
    }
    const bool busy = recording.busy();
    if (busy != recordingUiBusy)
    {
        recordingUiBusy = busy;
        for (auto* component : {static_cast<juce::Component*>(&pianoRoll), static_cast<juce::Component*>(&channelRack),
            static_cast<juce::Component*>(&playlist), static_cast<juce::Component*>(&timeline), static_cast<juce::Component*>(&browser),
            static_cast<juce::Component*>(&mixer), static_cast<juce::Component*>(&bpmEditor), static_cast<juce::Component*>(&swingEditor),
            static_cast<juce::Component*>(&modeBox)}) component->setEnabled(!busy);
    }
    recordArmButton.setToggleState(recording.isArmed(), juce::dontSendNotification);
    recordButton.setButtonText(busy ? "End take" : "Record");
    recordButton.setColour(juce::TextButton::buttonColourId, busy ? juce::Colour(0xff913c3c) : juce::Colour(0xff2a2a2a));
    const auto* target = document.findPianoRollSequence(recording.target());
    juce::String label = recording.isArmed() || busy
        ? "Target: " + juce::String::fromUTF8(target ? target->name().c_str() : "unavailable") : "Not armed";
    switch (recording.state())
    {
        case engine::RecordingState::Pending: label += " | Waiting for transport"; break;
        case engine::RecordingState::Recording: label += " | RECORDING"; break;
        case engine::RecordingState::TakeReady: label += " | Finalizing"; break;
        case engine::RecordingState::Armed: label += " | Armed"; break;
        case engine::RecordingState::Playing: label += " | Playing"; break;
        default: label += " | Stopped"; break;
    }
    if (recording.overflowed()) label += " | Take overflow";
    recordingLabel.setText(label, juce::dontSendNotification);
}

void AudioFoundationComponent::importWav()
{
    fileChooser = std::make_unique<juce::FileChooser>("Import WAV", juce::File{}, "*.wav");
    const auto browserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    fileChooser->launchAsync(browserFlags, [this](const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (!file.existsAsFile())
            return;

        core::AudioAsset asset;
        asset.sourcePath = file.getFullPathName().toStdString();
        asset.originalFileName = file.getFileName().toStdString();
        core::EntityId importedId;
        std::string importedPath;
        history.perform(document, "Import Audio", [&]
        {
            auto& storedAsset = document.addAsset(std::move(asset));
            importedId = storedAsset.id;
            importedPath = storedAsset.sourcePath;
            core::AudioClip clip;
            clip.assetId = storedAsset.id;
            document.addClip(clip);
            return true;
        });
        if (importedId.empty())
            return;
        engine.setProject(document);
        engine.prepareAsset(importedId, importedPath);
        syncEditorsFromDocument();
        timeline.repaint();
        channelRack.refreshFromModel();
        playlist.refreshFromModel();
        pianoRoll.refreshAssets();
        browser.refreshFromModel();
        refreshUndoRedo();
    });
}

void AudioFoundationComponent::exportWav()
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }
    if (exportRunning)
        return;

    const auto extent = core::projectEndTicks(document);
    const auto songTicks = core::arrangementEndTicks(document);
    const auto mode = engine.playbackMode();
    const auto* selectedPattern = document.selectedPattern();
    const bool patternMode = mode == engine::PlaybackMode::Pattern;
    const bool hasActivePattern = patternMode
                                  && selectedPattern != nullptr
                                  && !core::enumerateActiveSteps(*selectedPattern).empty();
    const auto patternTicks = hasActivePattern
        ? core::patternLengthTicks(selectedPattern->stepCount(), document.tempo().milliBpm(), 4)
        : 0;
    const auto pianoTicks = mode == engine::PlaybackMode::PianoRoll
        && document.selectedPianoRollSequence() != nullptr
        ? core::musicalTickToTimelineTicks(document.selectedPianoRollSequence()->endTick(), document.tempo().milliBpm())
        : 0;
    std::int64_t endTicks = 0;
    if (extent.ok)
        endTicks = extent.endTicks;
    if (patternTicks > endTicks)
        endTicks = patternTicks;
    if (songTicks > endTicks)
        endTicks = songTicks;
    if (pianoTicks > endTicks)
        endTicks = pianoTicks;
    if (endTicks <= 0)
    {
        setPersistenceMessage(juce::String::fromUTF8(extent.error.c_str()));
        exportStatusLabel.setText(makeLine("Export", extent.error), juce::dontSendNotification);
        return;
    }

    const auto start = lastProjectDirectory.exists() ? lastProjectDirectory.getParentDirectory() : juce::File{};
    fileChooser = std::make_unique<juce::FileChooser>("Export WAV", start, "*.wav");
    const auto browserFlags = juce::FileBrowserComponent::saveMode
                            | juce::FileBrowserComponent::canSelectFiles
                            | juce::FileBrowserComponent::warnAboutOverwriting;
    fileChooser->launchAsync(browserFlags, [this, endTicks](const juce::FileChooser& chooser)
    {
        auto destination = chooser.getResult();
        if (destination == juce::File{})
            return;

        if (!destination.hasFileExtension(".wav"))
            destination = destination.withFileExtension(".wav");

        std::string captureError;
        if (!engine.captureHostedPluginState(document, captureError))
        {
            setPersistenceMessage(juce::String::fromUTF8(captureError.c_str()));
            return;
        }
        engine::OfflineRenderConfig config;
        config.startTicks = 0;
        config.endTicks = endTicks;
        config.sampleRate = static_cast<double>(exportRateBox.getSelectedId());
        if (!engine::isSupportedExportSampleRate(config.sampleRate))
            config.sampleRate = 48000.0;
        config.milliBpm = document.tempo().milliBpm();
        config.milliPercent = document.swing().milliPercent();
        config.mode = engine.playbackMode();
        if (document.selectedPattern() != nullptr)
            config.pattern = *document.selectedPattern();
        if (config.mode == engine::PlaybackMode::PianoRoll && document.selectedPianoRollSequence() != nullptr)
            config.pianoRoll = *document.selectedPianoRollSequence();

        if (exportThread.joinable())
            exportThread.join();

        exportRunning = true;
        exportWavButton.setEnabled(false);
        exportStatusLabel.setText(makeLine("Export", "Rendering..."), juce::dontSendNotification);

        exportCancel = std::make_shared<std::atomic<bool>>(false);
        const auto frozen = document;
        const auto projectDirectory = lastProjectDirectory.getFullPathName().toStdString();
        const auto destinationPath = destination.getFullPathName().toStdString();
        auto* factory = &engine.hostedFactory();
        juce::Component::SafePointer<AudioFoundationComponent> safeThis(this);

        exportThread = std::thread([frozen, projectDirectory, destinationPath, config,
                                    cancel = exportCancel, safeThis, factory]()
        {
            const auto result = engine::exportOfflineWav(
                frozen,
                projectDirectory,
                config,
                destinationPath,
                cancel.get(),
                [safeThis](std::int64_t renderedFrames, std::int64_t totalFrames)
                {
                    juce::MessageManager::callAsync([safeThis, renderedFrames, totalFrames]
                    {
                        if (safeThis != nullptr)
                            safeThis->setExportProgress(renderedFrames, totalFrames);
                    });
                },
                engine::OfflineExportFault::none,
                factory);

            juce::MessageManager::callAsync([safeThis, result, path = juce::String::fromUTF8(destinationPath.c_str())]
            {
                if (safeThis != nullptr)
                    safeThis->finishExport(result, path);
            });
        });
    });
}

void AudioFoundationComponent::setExportProgress(std::int64_t renderedFrames, std::int64_t totalFrames)
{
    if (totalFrames <= 0)
        return;

    const auto percent = static_cast<int>((renderedFrames * 100) / totalFrames);
    exportStatusLabel.setText(makeLine("Export",
                                       juce::String(renderedFrames) + " / " + juce::String(totalFrames)
                                           + " (" + juce::String(percent) + "%)"),
                              juce::dontSendNotification);
}

void AudioFoundationComponent::finishExport(const engine::OfflineRenderResult& result, const juce::String& destinationPath)
{
    exportRunning = false;
    exportWavButton.setEnabled(true);

    if (result.cancelled)
    {
        exportStatusLabel.setText(makeLine("Export", "Cancelled"), juce::dontSendNotification);
        return;
    }

    if (!result.ok)
    {
        const auto message = result.error.empty() ? juce::String("Export failed")
                                                  : juce::String::fromUTF8(result.error.c_str());
        exportStatusLabel.setText(makeLine("Export", message), juce::dontSendNotification);
        setPersistenceMessage(message);
        return;
    }

    juce::String message = "Exported " + destinationPath;
    if (!result.warning.empty())
        message += " (" + juce::String::fromUTF8(result.warning.c_str()) + ")";
    exportStatusLabel.setText(makeLine("Export", message), juce::dontSendNotification);
    setPersistenceMessage("Exported WAV");
}

void AudioFoundationComponent::publishDocument()
{
    refreshPluginEditors();
    engine.setProject(document);
}

void AudioFoundationComponent::prepareImportedAsset(const core::EntityId& assetId)
{
    if (const auto* asset = document.findAsset(assetId); asset != nullptr && !asset->sourcePath.empty())
        engine.prepareAsset(assetId, asset->sourcePath);
    browser.refreshFromModel();
    channelRack.refreshFromModel();
    pianoRoll.refreshAssets();
    timeline.repaint();
}

void AudioFoundationComponent::showWorkspace(int page)
{
    workspacePage = page;
    const bool arrangement = page == 0;
    const bool piano = page == 1;
    const bool mixerPage = page == 2;
    timeline.setVisible(arrangement);
    playlist.setVisible(arrangement);
    channelRack.setVisible(arrangement);
    if (settingsVisible)
        deviceSelector.setVisible(arrangement);
    pianoRoll.setVisible(piano);
    mixer.setVisible(mixerPage);
    const auto active = juce::Colour(0xff2a4a3a);
    const auto idle = juce::Colour(0xff2a2a2a);
    arrangementTab.setColour(juce::TextButton::buttonColourId, arrangement ? active : idle);
    pianoRollTab.setColour(juce::TextButton::buttonColourId, piano ? active : idle);
    mixerTab.setColour(juce::TextButton::buttonColourId, mixerPage ? active : idle);
    resized();
}

void AudioFoundationComponent::applyTempo()
{
    const auto requested = bpmEditor.getText().getDoubleValue();
    if (!history.perform(document, "Change Tempo", [&] { return document.setBpm(requested); }))
    {
        bpmEditor.setText(juce::String(document.tempo().bpm(), 3), juce::dontSendNotification);
        setPersistenceMessage("BPM must be between 20 and 300");
        return;
    }

    publishDocument();
    bpmEditor.setText(juce::String(document.tempo().bpm(), 3), juce::dontSendNotification);
    playlist.repaint();
    refreshUndoRedo();
}

void AudioFoundationComponent::applySwing()
{
    const auto requested = swingEditor.getText().getDoubleValue();
    if (!history.perform(document, "Change Swing", [&] { return document.setSwingPercent(requested); }))
    {
        swingEditor.setText(juce::String(document.swing().percent(), 3), juce::dontSendNotification);
        setPersistenceMessage("Swing must be between 50 and 75 percent");
        return;
    }

    publishDocument();
    swingEditor.setText(juce::String(document.swing().percent(), 3), juce::dontSendNotification);
    playlist.repaint();
    refreshUndoRedo();
}

void AudioFoundationComponent::applyClipEdits()
{
    auto* clip = document.firstClip();
    if (clip == nullptr)
        return;

    const auto clipId = clip->id;
    const auto startTicks = core::secondsToTicks(startEditor.getText().getDoubleValue());
    const auto offsetTicks = core::secondsToTicks(offsetEditor.getText().getDoubleValue());
    const auto durationTicks = core::secondsToTicks(durationEditor.getText().getDoubleValue());
    const auto gainDb = gainEditor.getText().getDoubleValue();
    const auto pan = panSlider.getValue();
    const auto loopEnabled = loopButton.getToggleState();
    const auto loopLengthTicks = core::secondsToTicks(loopLengthEditor.getText().getDoubleValue());
    std::string error;
    if (!history.perform(document, "Edit Audio Clip", [&]
        {
            document.setClipTimelineStart(clipId, startTicks);
            document.setClipSourceOffset(clipId, offsetTicks);
            document.setClipDuration(clipId, durationTicks);
            if (!document.setClipGainDb(clipId, gainDb))
            {
                error = "Gain must be between -96 and +24 dB";
                return false;
            }
            if (!document.setClipPan(clipId, pan))
            {
                error = "Pan must be between -1 and +1";
                return false;
            }
            document.setClipLoopEnabled(clipId, loopEnabled);
            document.setClipLoopLength(clipId, loopLengthTicks);
            const auto validation = core::validateProjectContents(document.contents());
            if (!validation.empty())
            {
                error = validation;
                return false;
            }
            return true;
        }))
    {
        if (!error.empty())
            setPersistenceMessage(juce::String::fromUTF8(error.c_str()));
        return;
    }
    engine.setProject(document);
    timeline.repaint();
    refreshUndoRedo();
}

void AudioFoundationComponent::syncEditorsFromDocument()
{
    if (const auto* clip = document.firstClip())
    {
        startEditor.setText(juce::String(core::ticksToSeconds(clip->timelineStartTicks), 3), false);
        offsetEditor.setText(juce::String(core::ticksToSeconds(clip->sourceOffsetTicks), 3), false);
        durationEditor.setText(juce::String(core::ticksToSeconds(clip->durationTicks), 3), false);
        gainEditor.setText(juce::String(clip->gainDb, 1), false);
        panSlider.setValue(clip->pan, juce::dontSendNotification);
        loopButton.setToggleState(clip->loopEnabled, juce::dontSendNotification);
        loopLengthEditor.setText(juce::String(core::ticksToSeconds(clip->loopLengthTicks), 3), false);
        juce::String assetName = "-";
        if (const auto* asset = document.findAsset(clip->assetId))
            assetName = asset->originalFileName;
        assetLabel.setText(makeLine("Asset", assetName), juce::dontSendNotification);
    }
    else
    {
        startEditor.setText("0.000", false);
        offsetEditor.setText("0.000", false);
        durationEditor.setText("0.000", false);
        gainEditor.setText("0.0", false);
        panSlider.setValue(0.0, juce::dontSendNotification);
        loopButton.setToggleState(false, juce::dontSendNotification);
        loopLengthEditor.setText("0.000", false);
        assetLabel.setText(makeLine("Asset", "-"), juce::dontSendNotification);
    }

    bpmEditor.setText(juce::String(document.tempo().bpm(), 3), juce::dontSendNotification);
    swingEditor.setText(juce::String(document.swing().percent(), 3), juce::dontSendNotification);
    syncClipMixerChoices();
        mixer.refreshFromModel();
        browser.refreshFromModel();
}

void AudioFoundationComponent::syncClipMixerChoices()
{
    rebuildingClipMixer = true;
    mixerBox.clear(juce::dontSendNotification);
    int selected = 0;
    int itemId = 1;
    const auto* clip = document.firstClip();
    for (const auto& channel : document.mixerChannels())
    {
        mixerBox.addItem(channel.name, itemId);
        if (clip != nullptr && channel.id == clip->mixerChannelId)
            selected = itemId;
        ++itemId;
    }
    if (selected > 0)
        mixerBox.setSelectedId(selected, juce::dontSendNotification);
    rebuildingClipMixer = false;
}

void AudioFoundationComponent::setPersistenceMessage(const juce::String& message)
{
    persistenceMessage = message;
    persistenceLabel.setText(makeLine("Save/Open", persistenceMessage), juce::dontSendNotification);
}

void AudioFoundationComponent::saveProject()
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }
    if (lastProjectDirectory.isDirectory())
    {
        saveProjectTo(lastProjectDirectory);
        return;
    }

    const auto start = lastProjectDirectory.exists() ? lastProjectDirectory.getParentDirectory() : juce::File{};
    fileChooser = std::make_unique<juce::FileChooser>("Save Project", start, "*.essekstudio");
    const auto browserFlags = juce::FileBrowserComponent::saveMode
                            | juce::FileBrowserComponent::canSelectDirectories
                            | juce::FileBrowserComponent::warnAboutOverwriting;
    fileChooser->launchAsync(browserFlags, [this](const juce::FileChooser& chooser)
    {
        auto directory = chooser.getResult();
        if (directory == juce::File{})
            return;

        if (directory.existsAsFile() && directory.getFileName() == core::projectFileName)
            directory = directory.getParentDirectory();

        if (!directory.getFileName().endsWithIgnoreCase(core::projectDirectoryExtension))
        {
            juce::String folderName = juce::String::fromUTF8(document.name().c_str());
            if (folderName.isEmpty())
                folderName = "Untitled";
            const juce::String forbidden("<>:\"/\\|?*");
            for (int i = 0; i < forbidden.length(); ++i)
                folderName = folderName.replaceCharacter(forbidden[i], '_');
            directory = directory.getChildFile(folderName + core::projectDirectoryExtension);
        }

        saveProjectTo(directory);
    });
}

void AudioFoundationComponent::saveProjectTo(const juce::File& directory)
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }
    std::string captureError;
    if (!engine.captureHostedPluginState(document, captureError))
    {
        setPersistenceMessage(captureError.empty() ? "Save failed: plugin state capture"
                                                   : juce::String::fromUTF8(captureError.c_str()));
        refreshDirtyState();
        return;
    }

    const auto saved = engine::saveProject(directory.getFullPathName().toStdString(), document);
    if (!saved.ok)
    {
        setPersistenceMessage(saved.error.empty() ? "Save failed" : juce::String::fromUTF8(saved.error.c_str()));
        refreshDirtyState();
        return;
    }

    lastProjectDirectory = directory;
    history.markSaved();
    projectPathLabel.setText(makeLine("Project file", directory.getFullPathName()), juce::dontSendNotification);
    setPersistenceMessage("Saved");
    refreshUndoRedo();
}

void AudioFoundationComponent::openProject()
{
    const auto start = lastProjectDirectory.exists() ? lastProjectDirectory : juce::File{};
    fileChooser = std::make_unique<juce::FileChooser>("Open Project", start, "*.essekstudio");
    const auto browserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories;
    fileChooser->launchAsync(browserFlags, [this](const juce::FileChooser& chooser)
    {
        auto directory = chooser.getResult();
        if (directory == juce::File{})
            return;

        if (directory.existsAsFile() && directory.getFileName() == core::projectFileName)
            directory = directory.getParentDirectory();

        const auto loaded = engine::loadProject(directory.getFullPathName().toStdString());
        if (!loaded.ok)
        {
            setPersistenceMessage(loaded.error.empty() ? "Open failed" : juce::String::fromUTF8(loaded.error.c_str()));
            return;
        }

        document = loaded.document;
        pianoRollEditor.bind(document);
        history.clear();
        closeAllPluginEditors();
        const bool discardedTake = engine.recording().busy();
        engine.openProject(document, directory.getFullPathName().toStdString());
        lastProjectDirectory = directory;
        projectPathLabel.setText(makeLine("Project file", directory.getFullPathName()), juce::dontSendNotification);
        setPersistenceMessage(discardedTake ? "Opened; unfinished MIDI take discarded" : "Opened");
        modeBox.setSelectedId(1, juce::dontSendNotification);
        pianoRollEditor.resetEditorState();
        syncEditorsFromDocument();
        timeline.repaint();
        channelRack.refreshFromModel();
        playlist.refreshFromModel();
        pianoRoll.refreshFromModel();
        browser.refreshFromModel();
        refreshUndoRedo();
    });
}

void AudioFoundationComponent::refreshStatus()
{
    const auto status = engine.snapshotStatus();
    displayedPeak = juce::jmax(status.outputPeak, displayedPeak * 0.78f);
    if (status.state == engine::DeviceRuntimeState::stopped
        || status.state == engine::DeviceRuntimeState::noDevice
        || status.state == engine::DeviceRuntimeState::error)
    {
        displayedPeak *= 0.5f;
        if (displayedPeak < 0.0001f)
            displayedPeak = 0.0f;
    }

    deviceLabel.setText(makeLine("Device", status.deviceName), juce::dontSendNotification);
    typeLabel.setText(makeLine("Type", status.deviceType), juce::dontSendNotification);
    sampleRateLabel.setText(makeLine("Sample rate",
                                     status.sampleRate > 0.0 ? juce::String(status.sampleRate, 0) + " Hz" : "-"),
                            juce::dontSendNotification);
    bufferLabel.setText(makeLine("Buffer",
                                 status.bufferSize > 0 ? juce::String(status.bufferSize) + " samples" : "-"),
                            juce::dontSendNotification);
    statusLabel.setText(makeLine("Status", engine::toString(status.state)), juce::dontSendNotification);
    cpuLabel.setText(makeLine("CPU", juce::String(status.cpuUsage * 100.0, 2) + " %"), juce::dontSendNotification);
    xrunLabel.setText(makeLine("Xruns", juce::String(status.xrunCount)), juce::dontSendNotification);
    preferencesLabel.setText(makeLine("Preferences", status.preferencesPath.empty() ? "-" : status.preferencesPath),
                             juce::dontSendNotification);
    transportStateLabel.setText(makeLine("Transport", engine::toString(status.transport.state)),
                                juce::dontSendNotification);
    transportTimeLabel.setText(makeLine("Position", formatTransportTime(status.transport.elapsedSeconds)),
                               juce::dontSendNotification);
    transportSamplesLabel.setText(makeLine("Samples", juce::String(status.transport.samplePosition)),
                                  juce::dontSendNotification);
    juce::String samplerText = status.samplerSourceCount > 0 ? "source 0 ready" : "no source";
    samplerText += ", voices " + juce::String(status.samplerVoiceCount);
    samplerLabel.setText(makeLine("Sampler", samplerText), juce::dontSendNotification);
    errorLabel.setText(makeLine("Last error", status.errorMessage.empty() ? "-" : status.errorMessage),
                       juce::dontSendNotification);
    const auto projectText = !status.compileError.empty() ? status.compileError
                           : (!status.projectStatus.empty() ? status.projectStatus : "ready");
    projectStatusLabel.setText(makeLine("Project", projectText), juce::dontSendNotification);
    if (projectPathLabel.getText().isEmpty())
        projectPathLabel.setText(makeLine("Project file", "-"), juce::dontSendNotification);
    persistenceLabel.setText(makeLine("Save/Open", persistenceMessage.isEmpty() ? "-" : persistenceMessage),
                             juce::dontSendNotification);
    if (importStatusLabel.getText().isEmpty())
        importStatusLabel.setText(makeLine("Import", "-"), juce::dontSendNotification);
    if (!exportRateInitialised)
    {
        if (engine::isSupportedExportSampleRate(status.sampleRate))
        {
            const auto rateId = static_cast<int>(std::llround(status.sampleRate));
            if (exportRateBox.indexOfItemId(rateId) < 0)
                exportRateBox.addItem(juce::String(rateId), rateId);
            exportRateBox.setSelectedId(rateId, juce::dontSendNotification);
        }
        exportRateInitialised = true;
    }
    if (exportStatusLabel.getText().isEmpty())
        exportStatusLabel.setText(makeLine("Export", "-"), juce::dontSendNotification);
    toneButton.setToggleState(status.toneEnabled, juce::dontSendNotification);
    if (status.liveMidiActivity != lastMidiActivity)
    {
        lastMidiActivity = status.liveMidiActivity;
        midiActivityLevel = 1.0f;
    }
    else
    {
        midiActivityLevel *= 0.72f;
        if (midiActivityLevel < 0.04f)
            midiActivityLevel = 0.0f;
    }
    const auto activityColour = juce::Colour(0xff3a3a3a).interpolatedWith(juce::Colour(0xff6ee08a), midiActivityLevel);
    midiActivity.setColour(juce::Label::textColourId, activityColour);
    juce::String midiSource = "Live MIDI: selected Piano Roll sequence";
    if (status.liveMidiInputUnavailable)
        midiSource = "MIDI disconnected";
    else if (!status.liveMidiPlayable)
        midiSource = juce::String::fromUTF8("No source — live MIDI silent");
    midiSourceLabel.setText(midiSource, juce::dontSendNotification);
    timeline.setPlayheadSeconds(status.transport.elapsedSeconds);
    playlist.setPlayheadSeconds(status.transport.elapsedSeconds);
    timeline.repaint();

    juce::StringArray typeNames;
    for (auto* type : engine.deviceManager().getAvailableDeviceTypes())
        typeNames.add(type->getTypeName());
    availableTypesLabel.setText(makeLine("Available types",
                                         typeNames.isEmpty() ? juce::String("-") : typeNames.joinIntoString(", ")),
                                juce::dontSendNotification);

    repaint();
}

void AudioFoundationComponent::mouseDown(const juce::MouseEvent& event)
{
    if (!isTextInputFocused())
        grabKeyboardFocus();
    juce::Component::mouseDown(event);
}

bool AudioFoundationComponent::keyPressed(const juce::KeyPress& key)
{
    core::ShortcutPhysicalKey physical = core::ShortcutPhysicalKey::Unknown;
    if (key == juce::KeyPress::spaceKey)
        physical = core::ShortcutPhysicalKey::Space;
    else if (key == juce::KeyPress::deleteKey)
        physical = core::ShortcutPhysicalKey::Delete;
    else if (key == juce::KeyPress::backspaceKey)
        physical = core::ShortcutPhysicalKey::Backspace;
    else if (key == juce::KeyPress::escapeKey)
        physical = core::ShortcutPhysicalKey::Escape;
    else
    {
        const auto code = key.getKeyCode();
        if (code == 'z' || code == 'Z')
            physical = core::ShortcutPhysicalKey::LetterZ;
        else if (code == 'y' || code == 'Y')
            physical = core::ShortcutPhysicalKey::LetterY;
        else if (code == 's' || code == 'S')
            physical = core::ShortcutPhysicalKey::LetterS;
    }

    core::ShortcutModifiers modifiers;
    modifiers.control = key.getModifiers().isCommandDown();
    modifiers.shift = key.getModifiers().isShiftDown();
    modifiers.alt = key.getModifiers().isAltDown();
    const auto action = core::resolveShortcut(physical, modifiers, isTextInputFocused());
    if (action == core::ShortcutAction::None)
        return false;
    handleGlobalShortcut(action);
    return true;
}

void AudioFoundationComponent::handleGlobalShortcut(core::ShortcutAction action)
{
    switch (action)
    {
        case core::ShortcutAction::Undo:
            undoEdit();
            break;
        case core::ShortcutAction::Redo:
            redoEdit();
            break;
        case core::ShortcutAction::Save:
            saveProject();
            break;
        case core::ShortcutAction::ToggleTransport:
            if (engine.snapshotStatus().transport.state == engine::TransportState::playing)
                engine.stop();
            else
                engine.play();
            break;
        case core::ShortcutAction::Delete:
            deleteInFocusedEditor();
            break;
        case core::ShortcutAction::Cancel:
            cancelActiveGesture();
            break;
        default:
            break;
    }
}

void AudioFoundationComponent::undoEdit()
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }
    if (!history.undo(document))
        return;
    pianoRollEditor.bind(document);
    pianoRollEditor.resetEditorState();
    publishDocument();
    syncEditorsFromDocument();
    timeline.repaint();
    channelRack.refreshFromModel();
    playlist.refreshFromModel();
    pianoRoll.refreshFromModel();
    mixer.refreshFromModel();
    browser.refreshFromModel();
    refreshUndoRedo();
}

void AudioFoundationComponent::redoEdit()
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }
    if (!history.redo(document))
        return;
    pianoRollEditor.bind(document);
    pianoRollEditor.resetEditorState();
    publishDocument();
    syncEditorsFromDocument();
    timeline.repaint();
    channelRack.refreshFromModel();
    playlist.refreshFromModel();
    pianoRoll.refreshFromModel();
    mixer.refreshFromModel();
    browser.refreshFromModel();
    refreshUndoRedo();
}

void AudioFoundationComponent::refreshUndoRedo()
{
    undoButton.setEnabled(history.canUndo());
    redoButton.setEnabled(history.canRedo());
    undoButton.setTooltip(juce::String::fromUTF8(history.undoLabel().c_str()));
    redoButton.setTooltip(juce::String::fromUTF8(history.redoLabel().c_str()));
    refreshDirtyState();
}

void AudioFoundationComponent::refreshDirtyState()
{
    if (history.isDirty())
        persistenceLabel.setText(makeLine("Save/Open",
                                           persistenceMessage.isEmpty() ? juce::String("Unsaved changes")
                                                                         : persistenceMessage + " (unsaved)"),
                                juce::dontSendNotification);
    else
        persistenceLabel.setText(makeLine("Save/Open",
                                           persistenceMessage.isEmpty() ? juce::String("Saved")
                                                                         : persistenceMessage),
                                juce::dontSendNotification);
}

void AudioFoundationComponent::deleteInFocusedEditor()
{
    if (engine.recording().busy()) { setPersistenceMessage("End the MIDI take first"); return; }
    const auto action = core::resolveMusicalDelete(isTextInputFocused(),
                                                    currentEditorSurface(),
                                                    pianoRoll.hasSelectedNote(),
                                                    playlist.hasSelectedClip());
    if (action == core::MusicalDeleteAction::DeleteSelectedNote)
        pianoRoll.deleteSelected();
    else if (action == core::MusicalDeleteAction::DeleteSelectedPlaylistClip)
        playlist.deleteSelectedClip();
}

void AudioFoundationComponent::cancelActiveGesture()
{
    if (!history.gestureActive())
        return;
    history.cancelGesture(document);
    publishDocument();
    syncEditorsFromDocument();
    timeline.repaint();
    channelRack.refreshFromModel();
    playlist.refreshFromModel();
    pianoRoll.refreshFromModel();
    mixer.refreshFromModel();
    refreshUndoRedo();
}

bool AudioFoundationComponent::isTextInputFocused() const
{
    for (auto* component = juce::Component::getCurrentlyFocusedComponent();
         component != nullptr;
         component = component->getParentComponent())
    {
        if (dynamic_cast<juce::TextEditor*>(component) != nullptr)
            return true;
    }
    return false;
}

core::EditorSurface AudioFoundationComponent::currentEditorSurface() const noexcept
{
    if (workspacePage == 1)
        return core::EditorSurface::PianoRoll;
    if (workspacePage == 2)
        return core::EditorSurface::Mixer;
    return core::EditorSurface::Arrangement;
}

void AudioFoundationComponent::suppressChromeKeyboardFocus()
{
    for (auto* button : { static_cast<juce::Component*>(&playButton),
                          static_cast<juce::Component*>(&stopButton),
                          static_cast<juce::Component*>(&returnButton),
                          static_cast<juce::Component*>(&triggerSamplerButton),
                          static_cast<juce::Component*>(&toneButton),
                          static_cast<juce::Component*>(&restartButton),
                          static_cast<juce::Component*>(&closeAudioButton),
                          static_cast<juce::Component*>(&reopenButton),
                          static_cast<juce::Component*>(&settingsButton),
                          static_cast<juce::Component*>(&importButton),
                          static_cast<juce::Component*>(&saveProjectButton),
                          static_cast<juce::Component*>(&openProjectButton),
                          static_cast<juce::Component*>(&undoButton),
                          static_cast<juce::Component*>(&redoButton),
                          static_cast<juce::Component*>(&exportWavButton),
                          static_cast<juce::Component*>(&applyClipButton),
                          static_cast<juce::Component*>(&loopButton),
                          static_cast<juce::Component*>(&arrangementTab),
                          static_cast<juce::Component*>(&pianoRollTab),
                          static_cast<juce::Component*>(&midiRefreshButton),
                          static_cast<juce::Component*>(&midiPanicButton),
                          static_cast<juce::Component*>(&mixerTab),
                          static_cast<juce::Component*>(&showBrowserButton) })
    {
        button->setWantsKeyboardFocus(false);
    }
    midiBox.setWantsKeyboardFocus(false);
}

void AudioFoundationComponent::rebuildMidiDeviceChoices()
{
    rebuildingMidi = true;
    engine.refreshMidiInputs();
    const auto midi = engine.midiInputStatus();
    midiDeviceIdentifiers.clear();
    midiBox.clear(juce::dontSendNotification);
    midiBox.addItem("Off", 1);
    int selected = 1;
    int itemId = 2;
    for (const auto& device : midi.devices)
    {
        midiDeviceIdentifiers.push_back(device.identifier);
        auto label = juce::String::fromUTF8(device.name.c_str());
        if (label.isEmpty())
            label = juce::String::fromUTF8(device.identifier.c_str());
        midiBox.addItem(label, itemId);
        if (midi.enabled && device.identifier == midi.selectedIdentifier)
            selected = itemId;
        ++itemId;
    }
    if (midi.unavailable)
        selected = 1;
    midiBox.setSelectedId(selected, juce::dontSendNotification);
    rebuildingMidi = false;
}

void AudioFoundationComponent::applyMidiFromBox()
{
    if (rebuildingMidi)
        return;
    const auto id = midiBox.getSelectedId();
    if (id <= 1)
    {
        engine.disableMidiInput();
        return;
    }
    const auto index = static_cast<std::size_t>(id - 2);
    if (index >= midiDeviceIdentifiers.size())
        return;
    engine.selectMidiInput(midiDeviceIdentifiers[index]);
    rebuildMidiDeviceChoices();
}

class PluginEditorWindow final : public juce::DocumentWindow
{
public:
    PluginEditorWindow(const juce::String& title, std::function<void()> onClose)
        : juce::DocumentWindow(title, juce::Colour(0xff1a1d22), juce::DocumentWindow::closeButton),
          onClose(std::move(onClose))
    {
        setUsingNativeTitleBar(true);
        setResizable(true, false);
    }

    ~PluginEditorWindow() override { clearContentComponent(); }
    void setHostedEditor(juce::AudioProcessorEditor* editor)
    {
        hostedEditor.reset(editor);
        setContentNonOwned(editor, true);
    }
    void closeButtonPressed() override
    {
        if (onClose)
            juce::MessageManager::callAsync(onClose);
    }

private:
    std::function<void()> onClose;
    std::unique_ptr<juce::AudioProcessorEditor, engine::HostedEditorDeleter> hostedEditor;
};

class PluginChooserPanel final : public juce::Component,
                                 private juce::Timer
{
public:
    PluginChooserPanel(engine::PluginCatalog& catalogIn, std::function<void(core::MixerFxPluginDescriptor)> choose, bool instruments = false)
        : catalog(catalogIn),
          onChoose(std::move(choose)), instrumentMode(instruments)
    {
        search.setTextToShowWhenEmpty("Search plugins", juce::Colours::grey);
        search.onTextChange = [this] { rebuild(); };
        addAndMakeVisible(search);
        addAndMakeVisible(scanButton);
        scanButton.onClick = [this] { catalog.scanAsync(); };
        addAndMakeVisible(folderButton);
        folderButton.onClick = [this]
        {
            folderChooser = std::make_unique<juce::FileChooser>("VST3 folder", juce::File{});
            const auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories;
            folderChooser->launchAsync(flags, [this](const juce::FileChooser& chooser)
            {
                const auto folder = chooser.getResult();
                if (folder.isDirectory())
                {
                    catalog.addScanFolder(folder.getFullPathName().toStdString());
                    catalog.scanAsync();
                }
            });
        };
        addAndMakeVisible(status);
        addAndMakeVisible(list);
        list.setModel(&model);
        list.setRowHeight(22);
        list.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff1a1d22));
        rebuild();
        startTimerHz(8);
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(8);
        auto top = bounds.removeFromTop(24);
        folderButton.setBounds(top.removeFromRight(72));
        top.removeFromRight(6);
        scanButton.setBounds(top.removeFromRight(72));
        top.removeFromRight(6);
        search.setBounds(top);
        bounds.removeFromTop(6);
        status.setBounds(bounds.removeFromTop(18));
        list.setBounds(bounds);
    }

    void timerCallback() override { rebuild(); }

    void rebuild()
    {
        rows = instrumentMode ? catalog.all() : catalog.effects();
        if (instrumentMode)
            rows.erase(std::remove_if(rows.begin(), rows.end(), [](const auto& entry)
                { return !entry.instrument; }), rows.end());
        const auto query = search.getText().trim().toLowerCase();
        if (query.isNotEmpty())
        {
            rows.erase(std::remove_if(rows.begin(),
                                      rows.end(),
                                      [&](const engine::PluginCatalogEntry& entry)
                                      {
                                          const auto name = juce::String::fromUTF8(entry.descriptor.name.c_str()).toLowerCase();
                                          const auto maker = juce::String::fromUTF8(entry.descriptor.manufacturer.c_str()).toLowerCase();
                                          return !name.contains(query) && !maker.contains(query);
                                      }),
                       rows.end());
        }
        status.setText(juce::String::fromUTF8(catalog.status().c_str()), juce::dontSendNotification);
        list.updateContent();
    }

    int getNumRows() const { return static_cast<int>(rows.size()); }

    void paintRow(int row, juce::Graphics& graphics, int width, int height, bool selected)
    {
        if (row < 0 || row >= static_cast<int>(rows.size()))
            return;
        graphics.fillAll(selected ? juce::Colour(0xff2a4a3a) : juce::Colour(0xff1a1d22));
        graphics.setColour(juce::Colours::white);
        graphics.setFont(13.0f);
        const auto& entry = rows[static_cast<std::size_t>(row)];
        auto label = juce::String::fromUTF8(entry.descriptor.name.c_str());
        if (!entry.descriptor.manufacturer.empty())
            label += juce::String::fromUTF8("  —  ") + juce::String::fromUTF8(entry.descriptor.manufacturer.c_str());
        graphics.drawText(label, 8, 0, width - 16, height, juce::Justification::centredLeft);
    }

    void choose(int row)
    {
        if (row < 0 || row >= static_cast<int>(rows.size()) || !onChoose)
            return;
        onChoose(rows[static_cast<std::size_t>(row)].descriptor);
    }

    bool instrumentMode {false};
    engine::PluginCatalog& catalog;
    std::function<void(core::MixerFxPluginDescriptor)> onChoose;
    juce::TextEditor search;
    juce::TextButton scanButton { "Scan" };
    juce::TextButton folderButton { "Folder" };
    juce::Label status;
    juce::ListBox list;
    std::vector<engine::PluginCatalogEntry> rows;
    std::unique_ptr<juce::FileChooser> folderChooser;

    class Model final : public juce::ListBoxModel
    {
    public:
        explicit Model(PluginChooserPanel& owner) : owner(owner) {}
        int getNumRows() override { return owner.getNumRows(); }
        void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool sel) override
        {
            owner.paintRow(row, g, w, h, sel);
        }
        void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override { owner.choose(row); }
        PluginChooserPanel& owner;
    } model { *this };
};

void AudioFoundationComponent::showPluginChooser(bool instrument)
{
    auto content = std::make_unique<PluginChooserPanel>(engine.pluginCatalog(), [this, instrument](core::MixerFxPluginDescriptor descriptor)
    {
        if (instrument) addVst3Instrument(descriptor);
        else addVst3Effect(descriptor);
        if (auto* window = pluginChooser.getComponent())
            window->exitModalState(0);
    }, instrument);
    content->setSize(420, 320);
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned(content.release());
    options.dialogTitle = instrument ? "VST3 Instruments" : "VST3 Audio Effects";
    options.dialogBackgroundColour = juce::Colour(0xff14171b);
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = true;
    pluginChooser = options.launchAsync();
}

void AudioFoundationComponent::addVst3Instrument(const core::MixerFxPluginDescriptor& descriptor)
{
    auto* sequence = document.selectedPianoRollSequence();
    if (!sequence || descriptor.role != core::PluginRole::Instrument) return;
    std::string error;
    auto processor = engine.hostedFactory().create(descriptor, {}, 48000.0, engine::maxMixerScratchFrames, error);
    if (!processor) { setPersistenceMessage(juce::String::fromUTF8(error.c_str())); return; }
    std::vector<std::uint8_t> state;
    if (!processor->getState(state)) { setPersistenceMessage("Instrument state capture failed"); return; }
    if (sequence->instrument()) closePluginEditor(sequence->instrument()->slot.id);
    if (!history.perform(document, "Assign VST3 instrument", [&] { return sequence->assignInstrument(descriptor, state); })) return;
    const auto id = sequence->instrument()->slot.id;
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    processor->prepare(device ? device->getCurrentSampleRate() : 48000.0, engine::maxMixerScratchFrames);
    engine.hostedPlugins().activate(id, std::move(processor), false);
    publishDocument();
    pianoRoll.refreshFromModel();
    refreshUndoRedo();
}

void AudioFoundationComponent::addVst3Effect(const core::MixerFxPluginDescriptor& descriptor)
{
    const auto* chain = mixer.masterIsSelected() ? &document.mixerMaster().fxSlots
                                                 : (document.findMixerChannel(mixer.selectedInsert()) != nullptr
                                                        ? &document.findMixerChannel(mixer.selectedInsert())->fxSlots
                                                        : nullptr);
    if (chain == nullptr || static_cast<int>(chain->size()) >= core::maxMixerFxSlots)
        return;

    auto rate = engine.deviceManager().getCurrentAudioDevice() != nullptr
                    ? engine.deviceManager().getCurrentAudioDevice()->getCurrentSampleRate()
                    : 48000.0;
    if (!(rate > 0.0))
        rate = 48000.0;
    std::string error;
    auto processor = engine.hostedFactory().create(descriptor, {}, rate, engine::maxMixerScratchFrames, error);
    if (processor == nullptr)
    {
        setPersistenceMessage(error.empty() ? "Failed to load VST3" : juce::String::fromUTF8(error.c_str()));
        return;
    }

    std::vector<std::uint8_t> state;
    processor->getState(state);
    auto slot = core::makeExternalPluginFxSlot(descriptor, std::move(state));
    const auto id = slot.id;
    const bool master = mixer.masterIsSelected();
    const auto channelId = mixer.selectedInsert();
    if (!history.perform(document, "Add VST3 Effect", [&]
        {
            const auto created = master ? document.addMasterFxSlot(slot)
                                        : document.addMixerFxSlot(channelId, slot);
            return !created.empty();
        }))
    {
        return;
    }

    engine.hostedPlugins().activate(id, std::move(processor), false);
    publishDocument();
    mixer.refreshFromModel();
    refreshUndoRedo();
}

void AudioFoundationComponent::openPluginEditor(const core::EntityId& slotId)
{
    history.markUnsaved();
    refreshDirtyState();
    if (pluginEditors.find(slotId.value) != pluginEditors.end())
    {
        pluginEditors[slotId.value]->toFront(true);
        return;
    }
    auto* processor = engine.hostedPlugins().controlProcessor(slotId);
    auto* vst = dynamic_cast<engine::Vst3HostedProcessor*>(processor);
    if (vst == nullptr || vst->instance() == nullptr)
        return;
    auto* editor = vst->hasEditor() ? vst->instance()->createEditorAndMakeActive()
                                    : new juce::GenericAudioProcessorEditor(*vst->instance());
    if (editor == nullptr)
        return;
    const auto windowTitle = juce::String::fromUTF8(document.findHostedPluginSlot(slotId) != nullptr
                                                        ? document.findHostedPluginSlot(slotId)->plugin.name.c_str()
                                                        : "Plugin");
    const auto key = slotId.value;
    auto window = std::make_unique<PluginEditorWindow>(windowTitle, [this, key]
    {
        closePluginEditor(core::EntityId {key});
    });
    window->setHostedEditor(editor);
    window->centreWithSize(editor->getWidth() > 0 ? editor->getWidth() : 400,
                            editor->getHeight() > 0 ? editor->getHeight() : 300);
    window->setVisible(true);
    pluginEditors[key] = std::move(window);
}

void AudioFoundationComponent::closePluginEditor(const core::EntityId& slotId)
{
    pluginEditors.erase(slotId.value);
}

void AudioFoundationComponent::closeAllPluginEditors()
{
    pluginEditors.clear();
}

void AudioFoundationComponent::recoverPlugin(const core::EntityId& slotId)
{
    publishDocument();
    std::string error;
    if (!engine.recoverMissingPlugin(slotId, error))
    {
        setPersistenceMessage(error.empty() ? "Recover failed" : juce::String::fromUTF8(error.c_str()));
        return;
    }
    mixer.refreshFromModel();
    pianoRoll.refreshFromModel();
}

void AudioFoundationComponent::refreshPluginEditors()
{
    std::vector<std::string> stale;
    for (const auto& entry : pluginEditors)
    {
        if (document.findHostedPluginSlot(core::EntityId {entry.first}) == nullptr)
            stale.push_back(entry.first);
    }
    for (const auto& id : stale)
        pluginEditors.erase(id);
}

}

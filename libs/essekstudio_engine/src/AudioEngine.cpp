#include <essekstudio/engine/AudioEngine.h>
#include <essekstudio/engine/DevicePreferences.h>
#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/HostPlayHead.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/WavDecoder.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <thread>

namespace essekstudio::engine {
namespace {

constexpr int desiredOutputChannels = 2;

void clearOutputs(float* const* outputChannelData, int numOutputChannels, int numSamples) noexcept
{
    for (int channel = 0; channel < numOutputChannels; ++channel)
    {
        if (outputChannelData != nullptr && outputChannelData[channel] != nullptr)
            juce::FloatVectorOperations::clear(outputChannelData[channel], numSamples);
    }
}

float measurePeak(float* const* outputChannelData, int numOutputChannels, int numSamples) noexcept
{
    float peak = 0.0f;
    for (int channel = 0; channel < numOutputChannels; ++channel)
    {
        if (outputChannelData == nullptr || outputChannelData[channel] == nullptr)
            continue;

        const auto range = juce::FloatVectorOperations::findMinAndMax(outputChannelData[channel], numSamples);
        peak = juce::jmax(peak, range.getEnd());
        peak = juce::jmax(peak, -range.getStart());
    }
    return peak;
}

} // namespace

AudioEngine::AudioEngine()
    : alive(std::make_shared<std::atomic<bool>>(true))
{
    vst3Factory.setDirtyCallback([this]
    {
        pluginDirtyFlag.store(true, std::memory_order_release);
        if (pluginDirtyCallback)
            pluginDirtyCallback();
    });
    prepareThread = std::thread([this] { workerLoop(); });
}

AudioEngine::~AudioEngine()
{
    shutdown();
    if (alive != nullptr)
        alive->store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(prepareMutex);
        prepareCv.notify_all();
    }
    if (prepareThread.joinable())
        prepareThread.join();
    mailbox.resetToEmpty();
    mailbox.reclaimRetired();
}

void AudioEngine::setRuntimeState(DeviceRuntimeState newState) noexcept
{
    runtimeState.store(newState, std::memory_order_relaxed);
}

void AudioEngine::initialise()
{
    shutdown();
    setRuntimeState(DeviceRuntimeState::starting);
    lastError.clear();
    devices.addChangeListener(this);

    if (!callbackRegistered)
    {
        devices.addAudioCallback(this);
        callbackRegistered = true;
    }

    openSavedOrDefaultDevice();
    adoptCurrentSetupAsChosen();
    persistEnabled.store(true, std::memory_order_relaxed);
    persistDeviceSettings();
    captureDeviceInfoOnMessageThread();
    applyOpenResult();
    compileAndPublish();
    midiInput.refreshMidiInputs();
}

void AudioEngine::shutdown()
{
    midiRecording.cancelForProject();
    midiInput.shutdown();
    persistDeviceSettings();
    persistEnabled.store(false, std::memory_order_relaxed);
    setRuntimeState(DeviceRuntimeState::stopping);

    if (callbackRegistered)
    {
        devices.removeAudioCallback(this);
        callbackRegistered = false;
    }

    devices.removeChangeListener(this);
    devices.closeAudioDevice();
    hosted.setAudioCallbackActive(false);
    hosted.applyPending();
    hosted.drainRetired();
    hosted.shutdown();
    running.store(false, std::memory_order_relaxed);
    sampleRate.store(0.0, std::memory_order_relaxed);
    bufferSize.store(0, std::memory_order_relaxed);
    outputPeak.store(0.0f, std::memory_order_relaxed);
    toneRenderer.reset();
    setRuntimeState(DeviceRuntimeState::stopped);
}

void AudioEngine::restartAudio()
{
    persistDeviceSettings();
    lastError.clear();
    setRuntimeState(DeviceRuntimeState::stopping);
    devices.closeAudioDevice();
    setRuntimeState(DeviceRuntimeState::starting);
    startCurrentSetup();
    persistDeviceSettings();
    captureDeviceInfoOnMessageThread();
    applyOpenResult();
}

void AudioEngine::closeAudioOutput()
{
    persistDeviceSettings();
    lastError.clear();
    setRuntimeState(DeviceRuntimeState::stopping);
    devices.closeAudioDevice();
    running.store(false, std::memory_order_relaxed);
    outputPeak.store(0.0f, std::memory_order_relaxed);
    captureDeviceInfoOnMessageThread();
    setRuntimeState(DeviceRuntimeState::noDevice);
}

void AudioEngine::reopenAudioOutput()
{
    lastError.clear();
    setRuntimeState(DeviceRuntimeState::starting);
    startCurrentSetup();
    persistEnabled.store(true, std::memory_order_relaxed);
    persistDeviceSettings();
    captureDeviceInfoOnMessageThread();
    applyOpenResult();
}

void AudioEngine::startCurrentSetup()
{
    auto setup = devices.getAudioDeviceSetup();
    if (setup.outputDeviceName.isEmpty() && devices.getCurrentAudioDevice() == nullptr)
    {
        openSavedOrDefaultDevice();
        adoptCurrentSetupAsChosen();
        return;
    }

    const auto error = devices.setAudioDeviceSetup(setup, true);
    if (error.isNotEmpty())
    {
        lastError = error;
        openSavedOrDefaultDevice();
        adoptCurrentSetupAsChosen();
    }
}

void AudioEngine::applyOpenResult()
{
    const bool open = devices.getCurrentAudioDevice() != nullptr;
    if (open)
    {
        lastError.clear();
        if (!running.load(std::memory_order_relaxed))
            setRuntimeState(DeviceRuntimeState::starting);
        return;
    }

    const bool hadError = lastError.isNotEmpty();
    if (!hadError)
        lastError = "No audio output device is available.";
    setRuntimeState(deviceStateAfterOpenAttempt(false, hadError));
}

void AudioEngine::setToneEnabled(bool shouldEnable) noexcept
{
    toneRenderer.setEnabled(shouldEnable);
}

bool AudioEngine::toneEnabled() const noexcept
{
    return toneRenderer.enabled();
}

bool AudioEngine::armRecording(const core::EntityId& id)
{
    // Monitoring already follows the selected sequence; do not silently choose another source.
    return id == projectDocument.selectedPianoRollSequenceId() && midiRecording.arm(projectDocument, id);
}
bool AudioEngine::beginRecording()
{
    if (!running.load() || midiRecording.target() != projectDocument.selectedPianoRollSequenceId()) return false;
    auto loop = core::MusicalTick{0};
    if (transportMode == PlaybackMode::Pattern && projectDocument.selectedPattern())
        loop = projectDocument.selectedPattern()->stepCount() * core::ticksPerSixteenth;
    if (!midiRecording.requestStart(static_cast<std::int64_t>(sampleRate.load()), projectDocument.tempo().milliBpm(), loop)) return false;
    transport.requestPlay(); return true;
}
bool AudioEngine::commitRecording(core::ProjectDocument& document, core::ProjectHistory& history, std::string& error)
{
    return midiRecording.commit(document, history, error);
}

void AudioEngine::play() noexcept
{
    transport.requestPlay();
}

void AudioEngine::stop() noexcept
{
    if (midiRecording.busy()) midiInput.requestPanic();
    midiRecording.requestFinish();
    transport.requestStop();
    mixerGraph.requestInstrumentReset();
}

void AudioEngine::returnToStart() noexcept
{
    midiRecording.requestFinish();
    transport.requestReturnToStart();
    mixerGraph.requestInstrumentReset();
}

void AudioEngine::triggerSamplerNow() noexcept
{
    sampler.requestLiveTrigger(0);
}

void AudioEngine::refreshMidiInputs()
{
    midiInput.refreshMidiInputs();
}

bool AudioEngine::selectMidiInput(const std::string& deviceIdentifier)
{
    return midiInput.selectMidiInput(juce::String::fromUTF8(deviceIdentifier.c_str()));
}

void AudioEngine::disableMidiInput()
{
    midiInput.disableMidiInput();
}

void AudioEngine::panicLiveMidi() noexcept
{
    midiInput.requestPanic();
}

LiveMidiSessionStatus AudioEngine::midiInputStatus() const
{
    return midiInput.status();
}

void AudioEngine::setPattern(const core::Pattern& pattern)
{
    if (auto* selected = projectDocument.selectedPattern())
        *selected = pattern;
    compileAndPublish();
}

const core::Pattern& AudioEngine::pattern() const noexcept
{
    if (const auto* selected = projectDocument.selectedPattern())
        return *selected;
    static const core::Pattern empty;
    return empty;
}

bool AudioEngine::setMilliBpm(std::int64_t milliBpm)
{
    if (midiRecording.busy()) return false;
    if (!projectDocument.setMilliBpm(milliBpm))
        return false;
    compileAndPublish();
    return true;
}

bool AudioEngine::setBpm(double bpm)
{
    if (midiRecording.busy()) return false;
    if (!projectDocument.setBpm(bpm))
        return false;
    compileAndPublish();
    return true;
}

bool AudioEngine::setMilliPercent(std::int64_t milliPercent)
{
    if (!projectDocument.setMilliPercent(milliPercent))
        return false;
    compileAndPublish();
    return true;
}

bool AudioEngine::setSwingPercent(double percent)
{
    if (!projectDocument.setSwingPercent(percent))
        return false;
    compileAndPublish();
    return true;
}

void AudioEngine::setPlaybackMode(PlaybackMode mode)
{
    if (mode != transportMode && midiRecording.busy()) midiRecording.disarm();
    transportMode = mode;
    compileAndPublish();
}

void AudioEngine::setProject(const core::ProjectDocument& document)
{
    if (document.id() != projectDocument.id()) midiRecording.cancelForProject();
    else if (document.selectedPianoRollSequenceId() != midiRecording.target()
        || document.tempo().milliBpm() != projectDocument.tempo().milliBpm()) midiRecording.disarm();
    projectDocument = document;
    compileAndPublish();
}

void AudioEngine::openProject(const core::ProjectDocument& document, const std::string& projectDirectory)
{
    midiRecording.cancelForProject();
    hosted.replaceProject();
    preparedAssets.clear();
    openProjectDirectory = projectDirectory;
    projectDocument = document;
    transportMode = PlaybackMode::Pattern;

    for (const auto& asset : projectDocument.assets())
    {
        const auto resolved = resolveAssetPath(openProjectDirectory, asset.sourcePath);
        const bool exists = !resolved.empty()
                            && juce::File(juce::String::fromUTF8(resolved.c_str())).existsAsFile();
        projectDocument.markAssetMissing(asset.id, !exists);
    }

    compileAndPublish();

    for (const auto& asset : projectDocument.assets())
    {
        if (asset.missing || asset.sourcePath.empty())
            continue;

        prepareAsset(asset.id, resolveAssetPath(openProjectDirectory, asset.sourcePath));
    }
}

void AudioEngine::setAssetPreparedCallback(AssetPreparedCallback callback)
{
    assetPreparedCallback = std::move(callback);
}

const PreparedAsset* AudioEngine::preparedAsset(const core::EntityId& assetId) const
{
    const auto it = preparedAssets.find(assetId.value);
    if (it == preparedAssets.end())
        return nullptr;
    return &it->second;
}

const EngineSnapshot* AudioEngine::currentSnapshot() const noexcept
{
    return mailbox.peekPublished();
}

void AudioEngine::prepareAsset(const core::EntityId& assetId, const std::string& path)
{
    {
        std::lock_guard<std::mutex> lock(prepareMutex);
        prepareJobs.push_back(PrepareJob {assetId, path});
    }
    prepareCv.notify_one();
}

void AudioEngine::compileAndPublish()
{
    mailbox.reclaimRetired();
    hosted.drainRetired();
    auto rate = sampleRate.load(std::memory_order_relaxed);
    if (!(rate > 0.0))
        rate = 48000.0;

    hosted.reconcile(projectDocument, vst3Factory, rate, maxMixerScratchFrames);
    if (std::abs(lastHostedRate - rate) > 0.5 || lastHostedBlock != maxMixerScratchFrames)
    {
        hosted.reprepareAll(rate, maxMixerScratchFrames);
        lastHostedRate = rate;
        lastHostedBlock = maxMixerScratchFrames;
    }

    SamplerCompileInput samplerInput;
    for (const auto& asset : projectDocument.assets())
    {
        const auto preparedIt = preparedAssets.find(asset.id.value);
        if (preparedIt != preparedAssets.end() && preparedIt->second.available)
        {
            samplerInput.sourceAssetIds.push_back(asset.id);
            break;
        }
    }
    if (!retainedLiveMidiAssetId.empty())
        samplerInput.sourceAssetIds.push_back(retainedLiveMidiAssetId);
    if (const auto* liveSequence = projectDocument.selectedPianoRollSequence())
    {
        if (!liveSequence->assetId().empty())
        {
            samplerInput.sourceAssetIds.push_back(liveSequence->assetId());
            retainedLiveMidiAssetId = liveSequence->assetId();
        }
    }

    PatternCompileInput patternInput;
    patternInput.pattern = projectDocument.selectedPattern();
    patternInput.milliBpm = projectDocument.tempo().milliBpm();
    patternInput.milliPercent = projectDocument.swing().milliPercent();
    patternInput.mode = transportMode;
    patternInput.pianoRoll = projectDocument.selectedPianoRollSequence();

    auto compiled = compileSnapshot(projectDocument, preparedAssets, rate, snapshotGeneration++, samplerInput, patternInput, &hosted);
    if (!compiled.ok)
    {
        compileError = compiled.error;
        return;
    }

    compileError.clear();
    compileWarning = compiled.warning;
    liveMidiPlayable = compiled.snapshot.liveMidi.playable;
    mailbox.publish(std::make_unique<EngineSnapshot>(std::move(compiled.snapshot)));
}

void AudioEngine::setPluginDirtyCallback(std::function<void()> callback)
{
    pluginDirtyCallback = std::move(callback);
}

bool AudioEngine::consumePluginDirty() noexcept
{
    return pluginDirtyFlag.exchange(false, std::memory_order_acq_rel);
}

void AudioEngine::drainHostedPlugins()
{
    hosted.drainRetired();
}

bool AudioEngine::captureHostedPluginState(core::ProjectDocument& document, std::string& error)
{
    for (const auto& sequence : document.pianoRollSequences())
        if (sequence.instrument())
            document.findPianoRollSequence(sequence.id())->instrument()->missing = hosted.isMissing(sequence.instrument()->slot.id);
    const auto ids = externalPluginSlotIds(document);
    if (ids.empty())
        return true;
    std::unordered_map<std::string, std::vector<std::uint8_t>> captured;
    const bool allCaptured = hosted.captureAll(ids, captured, error);
    for (const auto& id : ids)
    {
        const auto it = captured.find(id.value);
        if (it == captured.end())
            continue;
        if (!document.setMixerFxPluginState(id, it->second))
        {
            error = "failed to store captured plugin state";
            return false;
        }
    }
    return allCaptured;
}

bool AudioEngine::recoverMissingPlugin(const core::EntityId& slotId, std::string& error)
{
    const auto* slot = projectDocument.findHostedPluginSlot(slotId);
    if (slot == nullptr || slot->type != core::MixerFxType::ExternalPlugin)
    {
        error = "slot is not an external plugin";
        return false;
    }
    if (!vst3Factory.isAvailable(slot->plugin))
    {
        error = "plugin is still unavailable";
        return false;
    }
    auto rate = sampleRate.load(std::memory_order_relaxed);
    if (!(rate > 0.0))
        rate = 48000.0;
    auto processor = vst3Factory.create(slot->plugin, slot->pluginState, rate, maxMixerScratchFrames, error);
    if (processor == nullptr)
        return false;
    hosted.activate(slotId, std::move(processor), false);
    compileAndPublish();
    return true;
}

void AudioEngine::workerLoop()
{
    while (alive != nullptr && alive->load(std::memory_order_acquire))
    {
        PrepareJob job;
        {
            std::unique_lock<std::mutex> lock(prepareMutex);
            prepareCv.wait(lock, [this]
            {
                return !prepareJobs.empty() || alive == nullptr || !alive->load(std::memory_order_relaxed);
            });
            if (alive == nullptr || !alive->load(std::memory_order_relaxed))
                return;
            if (prepareJobs.empty())
                continue;
            job = std::move(prepareJobs.front());
            prepareJobs.erase(prepareJobs.begin());
        }

        auto decoded = decodeWavFile(job.path, job.assetId);
        auto flag = alive;
        juce::MessageManager::callAsync([this, flag, decoded = std::move(decoded), assetId = job.assetId]() mutable
        {
            if (flag == nullptr || !flag->load(std::memory_order_acquire))
                return;

            if (decoded.ok)
            {
                preparedAssets[assetId.value] = std::move(decoded.asset);
            }
            else
            {
                const auto existing = preparedAssets.find(assetId.value);
                if (existing == preparedAssets.end() || !existing->second.available)
                    preparedAssets[assetId.value] = std::move(decoded.asset);
            }
            prepareStatus = decoded.ok ? std::string() : decoded.error;
            compileAndPublish();
            if (assetPreparedCallback)
                assetPreparedCallback(assetId, decoded.ok, decoded.error);
        });
    }
}

void AudioEngine::handleAsyncUpdate()
{
    compileAndPublish();
}

juce::String AudioEngine::preferencesPath() const
{
    return DevicePreferences::file().getFullPathName();
}

AudioStatus AudioEngine::snapshotStatus() const
{
    AudioStatus status;
    status.state = runtimeState.load(std::memory_order_relaxed);
    status.toneEnabled = toneRenderer.enabled();
    status.deviceName = deviceName.toStdString();
    status.deviceType = deviceTypeName.toStdString();
    status.sampleRate = sampleRate.load(std::memory_order_relaxed);
    status.bufferSize = bufferSize.load(std::memory_order_relaxed);
    status.cpuUsage = devices.getCpuUsage();
    status.xrunCount = juce::jmax(0, devices.getXRunCount());
    status.outputPeak = outputPeak.load(std::memory_order_relaxed);
    status.errorMessage = lastError.toStdString();
    status.preferencesPath = DevicePreferences::file().getFullPathName().toStdString();
    status.compileError = compileError;
    status.projectStatus = prepareStatus.empty() ? compileWarning : prepareStatus;
    status.snapshotGeneration = snapshotGeneration;
    if (const auto* snapshot = mailbox.peekPublished())
    {
        status.preparedClipCount = static_cast<int>(snapshot->clips.size());
        status.samplerSourceCount = static_cast<int>(snapshot->samplerSources.size());
    }
    status.samplerVoiceCount = sampler.activeVoiceCount();
    status.liveMidiPlayable = liveMidiPlayable;
    const auto midi = midiInput.status();
    status.liveMidiInputEnabled = midi.enabled;
    status.liveMidiInputUnavailable = midi.unavailable;
    status.liveMidiActivity = sampler.liveMidiQueue().activityCount();
    status.liveMidiDeviceName = midi.unavailable
                                    ? std::string("Disconnected")
                                    : (midi.enabled ? midi.selectedName : std::string("Off"));
    status.transport = transport.snapshot();
    return status;
}

void AudioEngine::persistDeviceSettings()
{
    if (!persistEnabled.load(std::memory_order_relaxed))
        return;

    const auto xml = devices.createStateXml();
    if (xml == nullptr)
        return;

    if (xml->getStringAttribute("audioOutputDeviceName").isEmpty())
        return;

    DevicePreferences::save(*xml);
}

void AudioEngine::openSavedOrDefaultDevice()
{
    auto savedState = DevicePreferences::load();
    auto error = devices.initialise(0, desiredOutputChannels, savedState.get(), true);

    if (error.isNotEmpty() && savedState != nullptr)
        error = devices.initialise(0, desiredOutputChannels, nullptr, true);

    if (error.isNotEmpty())
        lastError = error;
}

void AudioEngine::adoptCurrentSetupAsChosen()
{
    auto setup = devices.getAudioDeviceSetup();
    if (setup.outputDeviceName.isEmpty() && devices.getCurrentAudioDevice() == nullptr)
        return;

    devices.closeAudioDevice();
    const auto error = devices.setAudioDeviceSetup(setup, true);
    if (error.isNotEmpty())
        lastError = error;
}

void AudioEngine::captureDeviceInfoOnMessageThread()
{
    if (auto* device = devices.getCurrentAudioDevice())
    {
        deviceName = device->getName();
        deviceTypeName = devices.getCurrentAudioDeviceType();
        sampleRate.store(device->getCurrentSampleRate(), std::memory_order_relaxed);
        bufferSize.store(device->getCurrentBufferSizeSamples(), std::memory_order_relaxed);
        if (runtimeState.load(std::memory_order_relaxed) != DeviceRuntimeState::error)
            setRuntimeState(running.load(std::memory_order_relaxed) ? DeviceRuntimeState::running
                                                                    : DeviceRuntimeState::starting);
    }
    else
    {
        deviceName = "None";
        deviceTypeName = devices.getCurrentAudioDeviceType();
        if (deviceTypeName.isEmpty())
            deviceTypeName = "None";
        sampleRate.store(0.0, std::memory_order_relaxed);
        bufferSize.store(0, std::memory_order_relaxed);
    }
}

void AudioEngine::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    const auto newRate = device != nullptr ? device->getCurrentSampleRate() : 44100.0;
    const auto newBuffer = device != nullptr ? device->getCurrentBufferSizeSamples() : 0;
    toneRenderer.setSampleRate(newRate);
    transport.setSampleRate(newRate);
    sampleRate.store(newRate, std::memory_order_relaxed);
    bufferSize.store(newBuffer, std::memory_order_relaxed);
    running.store(true, std::memory_order_relaxed);
    hosted.setAudioCallbackActive(true);
    setRuntimeState(DeviceRuntimeState::running);
    triggerAsyncUpdate();
}

void AudioEngine::audioDeviceStopped()
{
    midiRecording.requestFinish();
    midiRecording.processTransport(transport.samplePosition(), 0, false, 0.0);
    hosted.setAudioCallbackActive(false);
    running.store(false, std::memory_order_relaxed);
    outputPeak.store(0.0f, std::memory_order_relaxed);
    const auto state = runtimeState.load(std::memory_order_relaxed);
    if (state != DeviceRuntimeState::error && state != DeviceRuntimeState::starting)
        setRuntimeState(DeviceRuntimeState::stopped);
}

void AudioEngine::audioDeviceIOCallbackWithContext(const float* const*,
                                                   int,
                                                   float* const* outputChannelData,
                                                   int numOutputChannels,
                                                   int numSamples,
                                                   const juce::AudioIODeviceCallbackContext&)
{
    transport.applyPendingCommands();
    hosted.applyPending();
    hosted.setAudioThreadId(std::this_thread::get_id());
    const auto blockStart = transport.samplePosition();
    const bool playing = transport.isPlaying();
    midiRecording.processTransport(blockStart, numSamples, playing, juce::Time::getMillisecondCounterHiRes() / 1000.0);

    clearOutputs(outputChannelData, numOutputChannels, numSamples);

    const auto* snapshot = mailbox.loadForAudio();
    const auto deviceRate = sampleRate.load(std::memory_order_relaxed);
    if (snapshot != nullptr
        && snapshot->renderSampleRate > 0.0
        && std::abs(snapshot->renderSampleRate - deviceRate) < 0.5)
    {
        const auto playhead = makeHostPlayHead(playing, blockStart, snapshot->renderSampleRate, snapshot->milliBpm);
        mixerGraph.mix(*snapshot,
                       sampler,
                       blockStart,
                       numSamples,
                       outputChannelData,
                       numOutputChannels,
                       playing,
                       &hosted,
                       &playhead);
    }

    transport.advance(numSamples);
    toneRenderer.mix(outputChannelData, numOutputChannels, numSamples);
    outputPeak.store(measurePeak(outputChannelData, numOutputChannels, numSamples), std::memory_order_relaxed);
}

void AudioEngine::audioDeviceError(const juce::String&)
{
    running.store(false, std::memory_order_relaxed);
    setRuntimeState(DeviceRuntimeState::error);
}

void AudioEngine::changeListenerCallback(juce::ChangeBroadcaster*)
{
    captureDeviceInfoOnMessageThread();
    persistDeviceSettings();
}

}

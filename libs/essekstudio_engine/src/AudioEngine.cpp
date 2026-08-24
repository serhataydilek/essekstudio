#include <essekstudio/engine/AudioEngine.h>
#include <essekstudio/engine/DevicePreferences.h>

namespace essekstudio::engine {
namespace {

constexpr int desiredOutputChannels = 2;

} // namespace

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine()
{
    shutdown();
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
}

void AudioEngine::shutdown()
{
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

void AudioEngine::play() noexcept
{
    transport.requestPlay();
}

void AudioEngine::stop() noexcept
{
    transport.requestStop();
}

void AudioEngine::returnToStart() noexcept
{
    transport.requestReturnToStart();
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
    setRuntimeState(DeviceRuntimeState::running);
}

void AudioEngine::audioDeviceStopped()
{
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
    transport.processBlock(numSamples);
    toneRenderer.render(outputChannelData, numOutputChannels, numSamples);
    outputPeak.store(toneRenderer.lastPeak(), std::memory_order_relaxed);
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

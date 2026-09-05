#include <essekstudio/engine/Vst3HostedProcessor.h>

namespace essekstudio::engine {
namespace {

bool configureStereoLayout(juce::AudioPluginInstance& instance, bool instrument)
{
    if (instrument)
    {
        auto layout = instance.getBusesLayout();
        for (auto& input : layout.inputBuses) input = juce::AudioChannelSet::disabled();
        for (auto& output : layout.outputBuses) output = juce::AudioChannelSet::disabled();
        if (layout.outputBuses.isEmpty()) return false;
        layout.outputBuses.getReference(0) = juce::AudioChannelSet::stereo();
        return instance.setBusesLayout(layout) && instance.acceptsMidi();
    }
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add(juce::AudioChannelSet::stereo());
    layout.outputBuses.add(juce::AudioChannelSet::stereo());
    if (instance.setBusesLayout(layout))
        return true;

    auto current = instance.getBusesLayout();
    if (current.inputBuses.isEmpty())
        current.inputBuses.add(juce::AudioChannelSet::stereo());
    else
        current.inputBuses.getReference(0) = juce::AudioChannelSet::stereo();
    if (current.outputBuses.isEmpty())
        current.outputBuses.add(juce::AudioChannelSet::stereo());
    else
        current.outputBuses.getReference(0) = juce::AudioChannelSet::stereo();
    return instance.setBusesLayout(current);
}

} // namespace

Vst3HostedProcessor::Vst3HostedProcessor(std::unique_ptr<juce::AudioPluginInstance> instance, DirtyCallback dirty)
    : plugin(std::move(instance)),
      onDirty(std::move(dirty))
{
    if (plugin != nullptr)
    {
        plugin->setPlayHead(this);
        plugin->addListener(this);
    }
}

Vst3HostedProcessor::~Vst3HostedProcessor()
{
    if (plugin != nullptr)
    {
        plugin->removeListener(this);
        plugin->setPlayHead(nullptr);
        plugin->releaseResources();
    }
}

void Vst3HostedProcessor::prepare(double sampleRate, int maxBlockSize)
{
    if (plugin == nullptr)
        return;
    if (plugin->getPluginDescription().isInstrument)
        midi.ensureSize(16 * (core::maxNotesPerSequence * 2 + 1024 + 16));
    preparedRate = sampleRate;
    preparedBlock = maxBlockSize;
    plugin->setRateAndBufferSizeDetails(sampleRate, maxBlockSize);
    plugin->prepareToPlay(sampleRate, maxBlockSize);
}

void Vst3HostedProcessor::releaseResources()
{
    if (plugin != nullptr)
        plugin->releaseResources();
}

void Vst3HostedProcessor::processStereo(float* left, float* right, int frames, const HostPlayHeadState& playhead) noexcept
{
    if (plugin == nullptr || left == nullptr || right == nullptr || frames <= 0)
        return;
    lastHead = playhead;
    playheadCopy = playhead;
    processCalls.fetch_add(1, std::memory_order_relaxed);
    float* channels[2] = { left, right };
    juce::AudioBuffer<float> buffer(channels, 2, frames);
    midi.clear();
    plugin->processBlock(buffer, midi);
}

void Vst3HostedProcessor::processInstrument(float* left, float* right, int frames,
    const HostPlayHeadState& head, std::span<const HostedNoteEvent> events, std::span<const HostedNoteEvent> liveEvents) noexcept
{
    if (!plugin || !left || !right || frames <= 0) return;
    midi.clear();
    if (notesResetPending)
    {
        for (int channel = 1; channel <= 16; ++channel)
            midi.addEvent(juce::MidiMessage::allSoundOff(channel), 0);
        notesResetPending = false;
    }
    auto append = [&](std::span<const HostedNoteEvent> batch)
    {
    for (const auto& event : batch)
    {
        const auto offset = event.sample - head.samplePosition;
        if (offset < 0 || offset >= frames || event.pitch < 0 || event.pitch > 127) continue;
        const auto message = event.velocity > 0
            ? juce::MidiMessage::noteOn(1, event.pitch, static_cast<juce::uint8>(event.velocity))
            : juce::MidiMessage::noteOff(1, event.pitch);
        midi.addEvent(message, static_cast<int>(offset));
    }
    };
    append(events);
    append(liveEvents);
    lastHead = playheadCopy = head;
    float* channels[] {left, right};
    juce::AudioBuffer<float> buffer(channels, 2, frames);
    processCalls.fetch_add(1, std::memory_order_relaxed);
    plugin->processBlock(buffer, midi);
}

bool Vst3HostedProcessor::getState(std::vector<std::uint8_t>& out)
{
    if (plugin == nullptr)
        return false;
    juce::MemoryBlock block;
    plugin->getStateInformation(block);
    if (block.getSize() > core::maxPluginStateBytes)
        return false;
    if (block.getSize() == 0) { out.clear(); return true; }
    const auto* data = static_cast<const std::uint8_t*>(block.getData());
    out.assign(data, data + block.getSize());
    return true;
}

bool Vst3HostedProcessor::setState(const std::vector<std::uint8_t>& in)
{
    if (plugin == nullptr)
        return false;
    if (in.size() > core::maxPluginStateBytes) return false;
    if (in.empty())
        return true;
    plugin->setStateInformation(in.data(), static_cast<int>(in.size()));
    return true;
}

int Vst3HostedProcessor::latencySamples() const noexcept
{
    return plugin != nullptr ? plugin->getLatencySamples() : 0;
}

bool Vst3HostedProcessor::hasEditor() const noexcept
{
    return plugin != nullptr && plugin->hasEditor();
}

juce::Optional<juce::AudioPlayHead::PositionInfo> Vst3HostedProcessor::getPosition() const
{
    juce::AudioPlayHead::PositionInfo info;
    info.setIsPlaying(playheadCopy.playing);
    info.setIsRecording(false);
    info.setTimeInSamples(playheadCopy.samplePosition);
    info.setBpm(playheadCopy.bpm);
    juce::AudioPlayHead::TimeSignature signature;
    signature.numerator = playheadCopy.timeSigNumerator;
    signature.denominator = playheadCopy.timeSigDenominator;
    info.setTimeSignature(signature);
    info.setPpqPosition(playheadCopy.ppqPosition);
    return info;
}

void Vst3HostedProcessor::audioProcessorParameterChanged(juce::AudioProcessor*, int, float)
{
    if (onDirty)
        onDirty();
}

void Vst3HostedProcessor::audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails&)
{
    if (onDirty)
        onDirty();
}

std::unique_ptr<Vst3HostedProcessor> Vst3HostedProcessor::create(juce::AudioPluginFormatManager& formats,
                                                                const juce::PluginDescription& description,
                                                                const std::vector<std::uint8_t>& state,
                                                                double sampleRate,
                                                                int maxBlockSize,
                                                                DirtyCallback onDirty,
                                                                std::string& error)
{
    if (description.pluginFormatName != juce::VST3PluginFormat::getFormatName())
    {
        error = "plugin is not VST3";
        return nullptr;
    }

    juce::String message;
    auto instance = formats.createPluginInstance(description, sampleRate, maxBlockSize, message);
    if (instance == nullptr)
    {
        error = message.toStdString();
        if (error.empty())
            error = "failed to instantiate VST3 plugin";
        return nullptr;
    }

    if (!configureStereoLayout(*instance, description.isInstrument))
    {
        error = "plugin does not support the required stereo layout";
        return nullptr;
    }

    auto hosted = std::make_unique<Vst3HostedProcessor>(std::move(instance), std::move(onDirty));
    hosted->prepare(sampleRate, maxBlockSize);
    if (!state.empty() && !hosted->setState(state))
    {
        error = "failed to apply plugin state";
        return nullptr;
    }
    return hosted;
}

Vst3HostedProcessorFactory::Vst3HostedProcessorFactory(PluginCatalog& pluginCatalog)
    : catalog(pluginCatalog)
{
}

std::unique_ptr<HostedProcessor> Vst3HostedProcessorFactory::create(const core::MixerFxPluginDescriptor& descriptor,
                                                                    const std::vector<std::uint8_t>& state,
                                                                    double sampleRate,
                                                                    int maxBlockSize,
                                                                    std::string& error)
{
    juce::PluginDescription description;
    if (!catalog.findExact(descriptor, description))
    {
        error = "plugin unavailable";
        return nullptr;
    }
    return Vst3HostedProcessor::create(catalog.formats(),
                                       description,
                                       state,
                                       sampleRate,
                                       maxBlockSize,
                                       onDirty,
                                       error);
}

bool Vst3HostedProcessorFactory::isAvailable(const core::MixerFxPluginDescriptor& descriptor) const
{
    juce::PluginDescription description;
    return catalog.findExact(descriptor, description);
}

} // namespace essekstudio::engine

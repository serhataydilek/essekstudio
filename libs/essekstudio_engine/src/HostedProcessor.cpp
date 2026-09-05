#include <essekstudio/engine/HostedProcessor.h>

#include <algorithm>
#include <cstring>

namespace essekstudio::engine {
namespace {

void writeFloat(std::vector<std::uint8_t>& out, float value)
{
    out.resize(sizeof(float));
    std::memcpy(out.data(), &value, sizeof(float));
}

bool readFloat(const std::vector<std::uint8_t>& in, float& value)
{
    if (in.size() < sizeof(float))
        return false;
    std::memcpy(&value, in.data(), sizeof(float));
    return true;
}

} // namespace

core::MixerFxPluginDescriptor makeMockPluginDescriptor(std::string uniqueId, std::string name)
{
    core::MixerFxPluginDescriptor descriptor;
    descriptor.format = core::pluginFormatVst3;
    descriptor.name = std::move(name);
    descriptor.manufacturer = "EssekStudio";
    descriptor.uniqueId = std::move(uniqueId);
    descriptor.fileOrIdentifier = "mock://" + descriptor.uniqueId;
    descriptor.identifierString = "VST3-" + descriptor.uniqueId;
    descriptor.version = "1.0";
    descriptor.descriptiveName = descriptor.name;
    return descriptor;
}

MockGainProcessor::MockGainProcessor(float initialGain, std::shared_ptr<HostedDestructionProbe> destructionProbe)
    : probe(std::move(destructionProbe))
{
    gain.store(initialGain);
}

MockGainProcessor::~MockGainProcessor()
{
    if (probe != nullptr)
    {
        probe->destructorThread.store(std::this_thread::get_id());
        probe->destroyed.store(true);
    }
}

void MockGainProcessor::prepare(double sampleRate, int maxBlockSize)
{
    preparing.store(true, std::memory_order_release);
    preparedRate = sampleRate;
    preparedBlock = maxBlockSize;
    preparing.store(false, std::memory_order_release);
}

void MockGainProcessor::releaseResources()
{
}

void MockGainProcessor::processStereo(float* left, float* right, int frames, const HostPlayHeadState& playhead) noexcept
{
    if (preparing.load(std::memory_order_acquire))
        concurrentPrepare.store(true, std::memory_order_relaxed);
    lastHead = playhead;
    processCalls.fetch_add(1, std::memory_order_relaxed);
    const float g = gain.load(std::memory_order_relaxed);
    for (int i = 0; i < frames; ++i)
    {
        left[i] *= g;
        right[i] *= g;
    }
}

bool MockGainProcessor::getState(std::vector<std::uint8_t>& out)
{
    if (captureFails)
        return false;
    writeFloat(out, gain.load());
    return true;
}

bool MockGainProcessor::setState(const std::vector<std::uint8_t>& in)
{
    float next = 1.0f;
    if (!readFloat(in, next))
        return false;
    gain.store(next);
    return true;
}

std::unique_ptr<HostedProcessor> MockHostedProcessorFactory::create(const core::MixerFxPluginDescriptor& descriptor,
                                                                   const std::vector<std::uint8_t>& state,
                                                                   double sampleRate,
                                                                   int maxBlockSize,
                                                                   std::string& error)
{
    if (!isAvailable(descriptor))
    {
        error = "plugin unavailable";
        lastCreated = nullptr;
        return nullptr;
    }

    auto processor = std::make_unique<MockGainProcessor>(defaultGain, probe);
    processor->setLatency(latency);
    processor->setCaptureFails(captureFails);
    processor->prepare(sampleRate, maxBlockSize);
    if (!state.empty() && !processor->setState(state))
    {
        error = "failed to apply plugin state";
        lastCreated = nullptr;
        return nullptr;
    }
    lastCreated = processor.get();
    return processor;
}

bool MockHostedProcessorFactory::isAvailable(const core::MixerFxPluginDescriptor& descriptor) const
{
    for (const auto& entry : available)
    {
        if (core::pluginDescriptorsMatch(entry, descriptor))
            return true;
    }
    return false;
}

void MockHostedProcessorFactory::setAvailable(const core::MixerFxPluginDescriptor& descriptor, bool shouldBeAvailable)
{
    available.erase(std::remove_if(available.begin(),
                                   available.end(),
                                   [&](const core::MixerFxPluginDescriptor& entry)
                                   {
                                       return core::pluginDescriptorsMatch(entry, descriptor);
                                   }),
                    available.end());
    if (shouldBeAvailable)
        available.push_back(descriptor);
}

std::vector<core::EntityId> externalPluginSlotIds(const core::ProjectDocument& document)
{
    std::vector<core::EntityId> ids;
    auto consider = [&](const core::MixerFxSlot& slot)
    {
        if (slot.type == core::MixerFxType::ExternalPlugin)
            ids.push_back(slot.id);
    };
    for (const auto& slot : document.mixerMaster().fxSlots)
        consider(slot);
    for (const auto& channel : document.mixerChannels())
    {
        for (const auto& slot : channel.fxSlots)
            consider(slot);
    }
    for (const auto& sequence : document.pianoRollSequences())
        if (sequence.instrument()) consider(sequence.instrument()->slot);
    return ids;
}

} // namespace essekstudio::engine

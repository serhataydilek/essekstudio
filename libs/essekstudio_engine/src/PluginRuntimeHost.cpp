#include <essekstudio/engine/PluginRuntimeHost.h>

namespace essekstudio::engine {
namespace {

[[nodiscard]] std::uint32_t nextIndex(std::uint32_t index, std::uint32_t capacity) noexcept
{
    return (index + 1u) % capacity;
}

} // namespace

PluginRuntimeHost::PluginRuntimeHost() = default;

PluginRuntimeHost::~PluginRuntimeHost()
{
    shutdown();
}

int PluginRuntimeHost::allocateIndex()
{
    for (int i = 0; i < maxHostedRuntimeSlots; ++i)
    {
        if (!slots[i].allocated)
        {
            slots[i].allocated = true;
            slots[i].id = {};
            slots[i].owned.reset();
            slots[i].active.store(nullptr, std::memory_order_relaxed);
            slots[i].missing.store(true, std::memory_order_relaxed);
            slots[i].latency.store(0, std::memory_order_relaxed);
            return i;
        }
    }
    return -1;
}

bool PluginRuntimeHost::pushCommand(const HostedCommand& command)
{
    drainRetired();
    const auto write = commandWrite.load(std::memory_order_relaxed);
    const auto next = nextIndex(write, hostedCommandCapacity);
    if (next == commandRead.load(std::memory_order_acquire))
        waitApplied(postedGeneration.load(std::memory_order_acquire));
    commands[write] = command;
    commandWrite.store(next, std::memory_order_release);
    postedGeneration.fetch_add(1, std::memory_order_release);
    return true;
}

bool PluginRuntimeHost::pushRetire(HostedProcessor* processor) noexcept
{
    if (processor == nullptr)
        return true;
    const auto write = retireWrite.load(std::memory_order_relaxed);
    const auto next = nextIndex(write, hostedRetireCapacity);
    if (next == retireRead.load(std::memory_order_acquire))
        return false;
    retire[write] = processor;
    retireWrite.store(next, std::memory_order_release);
    return true;
}

std::uint64_t PluginRuntimeHost::tokenAt(int index) const noexcept
{
    return index >= 0 && index < maxHostedRuntimeSlots ? slots[index].controlToken : 0;
}

bool PluginRuntimeHost::audioMatches(int index, std::uint64_t token) const noexcept
{
    return index >= 0 && index < maxHostedRuntimeSlots && token != 0
        && slots[index].audioToken.load(std::memory_order_acquire) == token;
}

int PluginRuntimeHost::indexOf(const core::EntityId& slotId) const
{
    const auto it = indexById.find(slotId.value);
    return it == indexById.end() ? -1 : it->second;
}

bool PluginRuntimeHost::isMissing(const core::EntityId& slotId) const
{
    const auto index = indexOf(slotId);
    if (index < 0)
        return true;
    return slots[index].missing.load(std::memory_order_acquire);
}

int PluginRuntimeHost::latencySamples(const core::EntityId& slotId) const
{
    const auto index = indexOf(slotId);
    if (index < 0)
        return 0;
    return slots[index].latency.load(std::memory_order_acquire);
}

HostedProcessor* PluginRuntimeHost::controlProcessor(const core::EntityId& slotId) noexcept
{
    const auto index = indexOf(slotId);
    return index < 0 ? nullptr : slots[index].owned.get();
}

HostedProcessor* PluginRuntimeHost::controlProcessorAt(int index) noexcept
{
    if (index < 0 || index >= maxHostedRuntimeSlots)
        return nullptr;
    return slots[index].owned.get();
}

void PluginRuntimeHost::waitApplied(std::uint64_t generation)
{
    while (appliedGeneration.load(std::memory_order_acquire) < generation)
    {
        drainRetired();
        if (!audioCallbackActive.load(std::memory_order_acquire)) applyPending();
        else std::this_thread::yield();
    }
}

int PluginRuntimeHost::activate(const core::EntityId& slotId,
                                std::unique_ptr<HostedProcessor> processor,
                                bool missing)
{
    if (slotId.empty())
        return -1;

    int index = indexOf(slotId);
    if (index < 0)
        index = allocateIndex();
    if (index < 0)
        return -1;

    slots[index].controlToken = nextToken++;
    slots[index].id = slotId;
    indexById[slotId.value] = index;

    if (slots[index].owned != nullptr)
        keepAlive.emplace(slots[index].owned.get(), std::move(slots[index].owned));

    HostedProcessor* incoming = nullptr;
    if (!missing && processor != nullptr)
    {
        slots[index].latency.store(processor->latencySamples(), std::memory_order_relaxed);
        slots[index].missing.store(false, std::memory_order_relaxed);
        slots[index].owned = std::move(processor);
        incoming = slots[index].owned.get();
        if (!pushCommand({HostedCommandType::Activate, index, incoming, slots[index].controlToken}))
            return -1;
    }
    else
    {
        slots[index].latency.store(0, std::memory_order_relaxed);
        slots[index].missing.store(true, std::memory_order_relaxed);
        slots[index].owned.reset();
        if (!pushCommand({HostedCommandType::Deactivate, index, nullptr}))
            return -1;
    }
    return index;
}

void PluginRuntimeHost::deactivate(const core::EntityId& slotId)
{
    const auto index = indexOf(slotId);
    if (index < 0)
        return;
    if (slots[index].owned != nullptr)
        keepAlive.emplace(slots[index].owned.get(), std::move(slots[index].owned));
    slots[index].missing.store(true, std::memory_order_relaxed);
    slots[index].latency.store(0, std::memory_order_relaxed);
    pushCommand({HostedCommandType::Deactivate, index, nullptr});
    indexById.erase(slotId.value);
    slots[index].allocated = false;
    slots[index].id = {};
}

void PluginRuntimeHost::markMissing(const core::EntityId& slotId)
{
    activate(slotId, nullptr, true);
}

void PluginRuntimeHost::retainExisting(const core::EntityId& slotId)
{
    (void)slotId;
}

bool PluginRuntimeHost::suspendForCapture()
{
    const auto target = postedGeneration.load(std::memory_order_relaxed) + 1;
    if (!pushCommand({HostedCommandType::Suspend, -1, nullptr}))
        return false;
    waitApplied(target);
    return true;
}

void PluginRuntimeHost::resumeAfterCapture()
{
    const auto target = postedGeneration.load(std::memory_order_relaxed) + 1;
    pushCommand({HostedCommandType::Resume, -1, nullptr});
    waitApplied(target);
}

bool PluginRuntimeHost::captureState(const core::EntityId& slotId, std::vector<std::uint8_t>& out)
{
    auto* processor = controlProcessor(slotId);
    if (processor == nullptr)
        return false;
    return processor->getState(out);
}

bool PluginRuntimeHost::captureAll(const std::vector<core::EntityId>& slotIds,
                                   std::unordered_map<std::string, std::vector<std::uint8_t>>& out,
                                   std::string& error)
{
    if (!suspendForCapture())
    {
        error = "failed to suspend hosted plugins for state capture";
        return false;
    }

    bool ok = true;
    for (const auto& slotId : slotIds)
    {
        if (isMissing(slotId))
            continue;
        std::vector<std::uint8_t> blob;
        if (!captureState(slotId, blob))
        {
            // Keep going, so one faulty plugin does not cost the others their current settings.
            error = "plugin state capture failed";
            ok = false;
            continue;
        }
        out[slotId.value] = std::move(blob);
    }

    resumeAfterCapture();
    return ok;
}

void PluginRuntimeHost::reprepareAll(double sampleRate, int maxBlockSize)
{
    if (!suspendForCapture())
        return;
    for (auto& slot : slots)
    {
        if (slot.owned != nullptr)
        {
            slot.owned->prepare(sampleRate, maxBlockSize);
            slot.latency.store(slot.owned->latencySamples(), std::memory_order_relaxed);
        }
    }
    resumeAfterCapture();
}

void PluginRuntimeHost::reconcile(const core::ProjectDocument& document,
                                  HostedProcessorFactory& factory,
                                  double sampleRate,
                                  int maxBlockSize)
{
    std::vector<core::EntityId> wanted;
    auto consider = [&](const core::MixerFxSlot& slot)
    {
        if (slot.type == core::MixerFxType::ExternalPlugin)
            wanted.push_back(slot.id);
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

    std::vector<core::EntityId> stale;
    for (int i = 0; i < maxHostedRuntimeSlots; ++i)
    {
        if (!slots[i].allocated)
            continue;
        bool found = false;
        for (const auto& id : wanted)
        {
            if (id.value == slots[i].id.value)
            {
                found = true;
                break;
            }
        }
        if (!found)
            stale.push_back(slots[i].id);
    }
    for (const auto& id : stale)
        deactivate(id);

    auto activateSlot = [&](const core::MixerFxSlot& slot)
    {
        if (slot.type != core::MixerFxType::ExternalPlugin)
            return;
        if (controlProcessor(slot.id) != nullptr)
            return;
        if (!factory.isAvailable(slot.plugin))
        {
            markMissing(slot.id);
            return;
        }
        std::string error;
        std::unique_ptr<HostedProcessor> processor;
        try { processor = factory.create(slot.plugin, slot.pluginState, sampleRate, maxBlockSize, error); }
        catch (...) { markMissing(slot.id); return; }
        if (processor == nullptr)
            markMissing(slot.id);
        else
            activate(slot.id, std::move(processor), false);
    };

    for (const auto& slot : document.mixerMaster().fxSlots)
        activateSlot(slot);
    for (const auto& channel : document.mixerChannels())
    {
        for (const auto& slot : channel.fxSlots)
            activateSlot(slot);
    }
    for (const auto& sequence : document.pianoRollSequences())
        if (sequence.instrument()) activateSlot(sequence.instrument()->slot);
    if (!audioCallbackActive.load(std::memory_order_acquire))
        waitApplied(postedGeneration.load(std::memory_order_acquire));
    drainRetired();
}

void PluginRuntimeHost::drainRetired()
{
    while (true)
    {
        const auto read = retireRead.load(std::memory_order_relaxed);
        if (read == retireWrite.load(std::memory_order_acquire))
            break;
        auto* processor = retire[read];
        retireRead.store(nextIndex(read, hostedRetireCapacity), std::memory_order_release);
        lastDtorThread = std::this_thread::get_id();
        keepAlive.erase(processor);
    }
}

void PluginRuntimeHost::shutdown()
{
    for (int i = 0; i < maxHostedRuntimeSlots; ++i)
    {
        slots[i].active.store(nullptr, std::memory_order_relaxed);
        slots[i].owned.reset();
        slots[i].allocated = false;
        slots[i].id = {};
    }
    indexById.clear();
    commandRead.store(commandWrite.load(std::memory_order_relaxed), std::memory_order_relaxed);
    retireRead.store(retireWrite.load(std::memory_order_relaxed), std::memory_order_relaxed);
    lastDtorThread = std::this_thread::get_id();
    keepAlive.clear();
}

void PluginRuntimeHost::applyPending() noexcept
{
    HostedCommand command;
    while (true)
    {
        const auto read = commandRead.load(std::memory_order_relaxed);
        if (read == commandWrite.load(std::memory_order_acquire))
            break;
        command = commands[read];
        if (command.index >= 0 && command.index < maxHostedRuntimeSlots)
        {
            auto* previous = slots[command.index].active.load(std::memory_order_relaxed);
            if (previous && previous != command.incoming
                && nextIndex(retireWrite.load(std::memory_order_relaxed), hostedRetireCapacity)
                    == retireRead.load(std::memory_order_acquire))
                break; // Control drains retirement; audio never waits or destroys a processor.
        }
        commandRead.store(nextIndex(read, hostedCommandCapacity), std::memory_order_release);

        if (command.type == HostedCommandType::Suspend)
        {
            suspended.store(true, std::memory_order_release);
        }
        else if (command.type == HostedCommandType::Resume)
        {
            suspended.store(false, std::memory_order_release);
            resetInstrumentNotes(); // Note-offs may have fallen inside the capture gap.
        }
        else if (command.index >= 0 && command.index < maxHostedRuntimeSlots)
        {
            slots[command.index].audioToken.store(command.token, std::memory_order_release);
            auto* previous = slots[command.index].active.exchange(command.incoming, std::memory_order_acq_rel);
            slots[command.index].missing.store(command.incoming == nullptr, std::memory_order_release);
            if (previous != nullptr && previous != command.incoming)
                pushRetire(previous);
        }
        appliedGeneration.fetch_add(1, std::memory_order_release);
    }
}

void PluginRuntimeHost::process(int hostedIndex,
                                float* left,
                                float* right,
                                int frames,
                                const HostPlayHeadState& playhead) noexcept
{
    if (hostedIndex < 0 || hostedIndex >= maxHostedRuntimeSlots || left == nullptr || right == nullptr || frames <= 0)
        return;
    if (suspended.load(std::memory_order_acquire))
        return;
    auto* processor = slots[hostedIndex].active.load(std::memory_order_acquire);
    if (processor == nullptr)
        return;
    processor->processStereo(left, right, frames, playhead);
}

void PluginRuntimeHost::processInstrument(int index, float* left, float* right, int frames,
    const HostPlayHeadState& head, std::span<const HostedNoteEvent> events, std::span<const HostedNoteEvent> liveEvents) noexcept
{
    if (index < 0 || index >= maxHostedRuntimeSlots || suspended.load(std::memory_order_acquire)) return;
    if (auto* processor = slots[index].active.load(std::memory_order_acquire))
        processor->processInstrument(left, right, frames, head, events, liveEvents);
}

void PluginRuntimeHost::resetInstrumentNotes() noexcept
{
    if (suspended.load(std::memory_order_acquire)) return;
    for (auto& slot : slots)
        if (auto* processor = slot.active.load(std::memory_order_acquire)) processor->resetNotes();
}

void PluginRuntimeHost::replaceProject()
{
    // Drain each replacement before reusing indices. Destruction stays on control thread.
    std::vector<core::EntityId> ids;
    for (const auto& [id, index] : indexById) { (void)index; ids.push_back({id}); }
    for (const auto& id : ids)
    {
        deactivate(id);
        waitApplied(postedGeneration.load(std::memory_order_acquire));
        drainRetired();
    }
}

int PluginRuntimeHost::audioLatency(int hostedIndex) const noexcept
{
    if (hostedIndex < 0 || hostedIndex >= maxHostedRuntimeSlots)
        return 0;
    return slots[hostedIndex].latency.load(std::memory_order_relaxed);
}

bool PluginRuntimeHost::audioMissing(int hostedIndex) const noexcept
{
    if (hostedIndex < 0 || hostedIndex >= maxHostedRuntimeSlots)
        return true;
    return slots[hostedIndex].missing.load(std::memory_order_relaxed);
}

bool PluginRuntimeHost::destructorRanOnAudioThread() const noexcept
{
    return lastDtorThread == audioThreadId && audioThreadId != std::thread::id {};
}

} // namespace essekstudio::engine

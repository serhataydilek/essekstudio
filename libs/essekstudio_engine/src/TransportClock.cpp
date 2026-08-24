#include <essekstudio/engine/TransportClock.h>

#include <cmath>

namespace essekstudio::engine {
namespace {

constexpr std::uint32_t queueMask = TransportClock::commandQueueCapacity - 1;

static_assert((TransportClock::commandQueueCapacity & queueMask) == 0,
              "command queue capacity must be a power of two");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
static_assert(std::atomic<std::int64_t>::is_always_lock_free);
static_assert(std::atomic<double>::is_always_lock_free);

} // namespace

void TransportClock::pushCommand(TransportCommand command) noexcept
{
    const auto write = writeIndex.load(std::memory_order_relaxed);
    const auto read = readIndex.load(std::memory_order_acquire);
    if ((write - read) >= commandQueueCapacity)
    {
        readIndex.store(write - commandQueueCapacity + 1, std::memory_order_release);
    }

    commands[write & queueMask].store(static_cast<std::uint32_t>(command), std::memory_order_relaxed);
    writeIndex.store(write + 1, std::memory_order_release);
}

void TransportClock::applyCommand(TransportCommand command) noexcept
{
    switch (command)
    {
        case TransportCommand::play:
            playing.store(1, std::memory_order_relaxed);
            break;
        case TransportCommand::stop:
            playing.store(0, std::memory_order_relaxed);
            break;
        case TransportCommand::returnToStart:
            position.store(0, std::memory_order_relaxed);
            break;
        case TransportCommand::none:
            break;
    }
}

void TransportClock::drainCommands() noexcept
{
    auto read = readIndex.load(std::memory_order_relaxed);
    const auto write = writeIndex.load(std::memory_order_acquire);

    while (read != write)
    {
        const auto raw = commands[read & queueMask].load(std::memory_order_relaxed);
        applyCommand(static_cast<TransportCommand>(raw));
        ++read;
    }

    readIndex.store(read, std::memory_order_release);
}

void TransportClock::requestPlay() noexcept
{
    pushCommand(TransportCommand::play);
}

void TransportClock::requestStop() noexcept
{
    pushCommand(TransportCommand::stop);
}

void TransportClock::requestReturnToStart() noexcept
{
    pushCommand(TransportCommand::returnToStart);
}

void TransportClock::applyPendingCommands() noexcept
{
    drainCommands();
}

void TransportClock::advance(int sampleCount) noexcept
{
    if (sampleCount <= 0)
        return;

    if (playing.load(std::memory_order_relaxed) != 0)
        position.fetch_add(static_cast<std::int64_t>(sampleCount), std::memory_order_relaxed);
}

void TransportClock::processBlock(int sampleCount) noexcept
{
    applyPendingCommands();
    advance(sampleCount);
}

void TransportClock::setSampleRate(double newSampleRate) noexcept
{
    if (!(newSampleRate > 0.0))
        return;

    const auto previousRate = rate.load(std::memory_order_relaxed);
    const auto previousPosition = position.load(std::memory_order_relaxed);

    if (previousRate > 0.0 && previousPosition != 0 && previousRate != newSampleRate)
    {
        const auto converted = std::llround(static_cast<double>(previousPosition) * (newSampleRate / previousRate));
        position.store(converted < 0 ? 0 : converted, std::memory_order_relaxed);
    }

    rate.store(newSampleRate, std::memory_order_relaxed);
}

TransportSnapshot TransportClock::snapshot() const noexcept
{
    TransportSnapshot snap;
    snap.state = playing.load(std::memory_order_relaxed) != 0 ? TransportState::playing : TransportState::stopped;
    snap.samplePosition = position.load(std::memory_order_relaxed);
    if (snap.samplePosition < 0)
        snap.samplePosition = 0;
    snap.sampleRate = rate.load(std::memory_order_relaxed);
    snap.elapsedSeconds = snap.sampleRate > 0.0
        ? static_cast<double>(snap.samplePosition) / snap.sampleRate
        : 0.0;
    return snap;
}

bool TransportClock::isPlaying() const noexcept
{
    return playing.load(std::memory_order_relaxed) != 0;
}

std::int64_t TransportClock::samplePosition() const noexcept
{
    const auto value = position.load(std::memory_order_relaxed);
    return value < 0 ? 0 : value;
}

double TransportClock::sampleRate() const noexcept
{
    return rate.load(std::memory_order_relaxed);
}

bool TransportClock::commandQueueIsLockFree() noexcept
{
    return std::atomic<std::uint32_t>::is_always_lock_free
        && std::atomic<std::int64_t>::is_always_lock_free
        && std::atomic<double>::is_always_lock_free;
}

const char* toString(TransportState state) noexcept
{
    switch (state)
    {
        case TransportState::stopped: return "Stopped";
        case TransportState::playing: return "Playing";
    }

    return "Unknown";
}

}

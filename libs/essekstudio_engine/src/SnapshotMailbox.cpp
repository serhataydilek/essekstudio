#include <essekstudio/engine/SnapshotMailbox.h>

namespace essekstudio::engine {

SnapshotMailbox::SnapshotMailbox()
{
    published.store(&empty, std::memory_order_relaxed);
    audioEpoch.store(0, std::memory_order_relaxed);
    epoch.store(0, std::memory_order_relaxed);
}

SnapshotMailbox::~SnapshotMailbox()
{
    published.store(&empty, std::memory_order_relaxed);
    liveOwned.reset();
    retired.clear();
}

const EngineSnapshot* SnapshotMailbox::loadForAudio() const noexcept
{
    for (;;)
    {
        const auto firstEpoch = epoch.load(std::memory_order_acquire);
        const auto* snapshot = published.load(std::memory_order_acquire);
        const auto secondEpoch = epoch.load(std::memory_order_acquire);
        if (firstEpoch != secondEpoch)
            continue;

        audioEpoch.store(firstEpoch, std::memory_order_release);
        return snapshot != nullptr ? snapshot : &empty;
    }
}

const EngineSnapshot* SnapshotMailbox::peekPublished() const noexcept
{
    const auto* snapshot = published.load(std::memory_order_acquire);
    return snapshot != nullptr ? snapshot : &empty;
}

void SnapshotMailbox::publish(std::unique_ptr<EngineSnapshot> snapshot)
{
    if (snapshot == nullptr)
        return;

    auto* raw = snapshot.get();
    published.store(raw, std::memory_order_release);
    epoch.fetch_add(1, std::memory_order_acq_rel);

    if (liveOwned != nullptr)
        retired.push_back(std::move(liveOwned));

    liveOwned = std::move(snapshot);
    reclaimRetired();
}

void SnapshotMailbox::reclaimRetired()
{
    const auto publishedPtr = published.load(std::memory_order_acquire);
    const auto currentEpoch = epoch.load(std::memory_order_acquire);
    const auto seenEpoch = audioEpoch.load(std::memory_order_acquire);

    if (seenEpoch != currentEpoch)
        return;

    auto it = retired.begin();
    while (it != retired.end())
    {
        if (it->get() == publishedPtr)
        {
            ++it;
            continue;
        }

        it = retired.erase(it);
    }
}

void SnapshotMailbox::resetToEmpty()
{
    published.store(&empty, std::memory_order_release);
    epoch.fetch_add(1, std::memory_order_acq_rel);
    if (liveOwned != nullptr)
        retired.push_back(std::move(liveOwned));
    reclaimRetired();
}

}

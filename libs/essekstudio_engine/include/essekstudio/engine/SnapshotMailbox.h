#pragma once

#include <essekstudio/engine/EngineSnapshot.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace essekstudio::engine {

class SnapshotMailbox final
{
public:
    SnapshotMailbox();
    ~SnapshotMailbox();

    SnapshotMailbox(const SnapshotMailbox&) = delete;
    SnapshotMailbox& operator=(const SnapshotMailbox&) = delete;

    void publish(std::unique_ptr<EngineSnapshot> snapshot);
    // Audio thread only: seqlock-retries until epoch and pointer are consistent, then claims that epoch.
    [[nodiscard]] const EngineSnapshot* loadForAudio() const noexcept;
    // Message/worker thread: read the published pointer without claiming the audio epoch.
    [[nodiscard]] const EngineSnapshot* peekPublished() const noexcept;
    void reclaimRetired();
    void resetToEmpty();
    [[nodiscard]] const EngineSnapshot& emptySnapshot() const noexcept { return empty; }

private:
    EngineSnapshot empty;
    std::atomic<const EngineSnapshot*> published {nullptr};
    std::atomic<std::uint64_t> epoch {0};
    mutable std::atomic<std::uint64_t> audioEpoch {0};
    std::unique_ptr<EngineSnapshot> liveOwned;
    std::vector<std::unique_ptr<EngineSnapshot>> retired;
};

}

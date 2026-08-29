#pragma once

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/HostPlayHead.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace essekstudio::engine {

inline constexpr std::uint32_t hostedCommandCapacity = 256;
inline constexpr std::uint32_t hostedRetireCapacity = 256;
inline constexpr int maxHostedRuntimeSlots = (core::maxMixerChannels * core::maxMixerFxSlots)
                                           + core::maxMixerFxSlots;

enum class HostedCommandType : std::uint8_t
{
    Activate = 1,
    Deactivate = 2,
    Suspend = 3,
    Resume = 4
};

struct HostedCommand
{
    HostedCommandType type {HostedCommandType::Activate};
    int index {-1};
    HostedProcessor* incoming {nullptr};
};

static_assert(std::is_trivially_copyable_v<HostedCommand>,
              "HostedCommand must be a POD-like SPSC slot type");

class PluginRuntimeHost final
{
public:
    PluginRuntimeHost();
    ~PluginRuntimeHost();

    PluginRuntimeHost(const PluginRuntimeHost&) = delete;
    PluginRuntimeHost& operator=(const PluginRuntimeHost&) = delete;

    // Control thread: instantiate/prepare then publish. Returns hosted index or -1.
    int activate(const core::EntityId& slotId,
                 std::unique_ptr<HostedProcessor> processor,
                 bool missing);
    void deactivate(const core::EntityId& slotId);
    void markMissing(const core::EntityId& slotId);
    void retainExisting(const core::EntityId& slotId);
    [[nodiscard]] int indexOf(const core::EntityId& slotId) const;
    [[nodiscard]] bool isMissing(const core::EntityId& slotId) const;
    [[nodiscard]] int latencySamples(const core::EntityId& slotId) const;
    [[nodiscard]] HostedProcessor* controlProcessor(const core::EntityId& slotId) noexcept;
    [[nodiscard]] HostedProcessor* controlProcessorAt(int index) noexcept;

    // Control waits; audio never waits. Suspends processBlock at the next mix boundary.
    bool suspendForCapture();
    void resumeAfterCapture();
    bool captureState(const core::EntityId& slotId, std::vector<std::uint8_t>& out);
    bool captureAll(const std::vector<core::EntityId>& slotIds,
                    std::unordered_map<std::string, std::vector<std::uint8_t>>& out,
                    std::string& error);

    void reprepareAll(double sampleRate, int maxBlockSize);
    void reconcile(const core::ProjectDocument& document,
                   HostedProcessorFactory& factory,
                   double sampleRate,
                   int maxBlockSize);
    void drainRetired();
    void shutdown();

    // Audio thread only.
    void applyPending() noexcept;
    void process(int hostedIndex,
                 float* left,
                 float* right,
                 int frames,
                 const HostPlayHeadState& playhead) noexcept;
    [[nodiscard]] int audioLatency(int hostedIndex) const noexcept;
    [[nodiscard]] bool audioMissing(int hostedIndex) const noexcept;
    [[nodiscard]] bool audioSuspended() const noexcept { return suspended.load(std::memory_order_acquire); }

    void setAudioThreadId(std::thread::id id) noexcept { audioThreadId = id; }
    void setAudioCallbackActive(bool active) noexcept { audioCallbackActive.store(active, std::memory_order_release); }
    [[nodiscard]] std::thread::id lastDestructorThread() const noexcept { return lastDtorThread; }
    [[nodiscard]] bool destructorRanOnAudioThread() const noexcept;

private:
    bool pushCommand(const HostedCommand& command);
    bool pushRetire(HostedProcessor* processor) noexcept;
    int allocateIndex();
    void waitApplied(std::uint64_t generation);

    struct Slot
    {
        core::EntityId id;
        std::atomic<HostedProcessor*> active {nullptr};
        std::atomic<bool> missing {true};
        std::atomic<int> latency {0};
        std::unique_ptr<HostedProcessor> owned;
        bool allocated {false};
    };

    Slot slots[maxHostedRuntimeSlots];
    std::unordered_map<std::string, int> indexById;

    HostedCommand commands[hostedCommandCapacity] {};
    std::atomic<std::uint32_t> commandWrite {0};
    std::atomic<std::uint32_t> commandRead {0};

    HostedProcessor* retire[hostedRetireCapacity] {};
    std::atomic<std::uint32_t> retireWrite {0};
    std::atomic<std::uint32_t> retireRead {0};

    std::atomic<bool> suspended {false};
    std::atomic<bool> audioCallbackActive {false};
    std::atomic<std::uint64_t> appliedGeneration {0};
    std::atomic<std::uint64_t> postedGeneration {0};
    std::thread::id audioThreadId {};
    std::thread::id lastDtorThread {};
    std::unordered_map<HostedProcessor*, std::unique_ptr<HostedProcessor>> keepAlive;
};

} // namespace essekstudio::engine

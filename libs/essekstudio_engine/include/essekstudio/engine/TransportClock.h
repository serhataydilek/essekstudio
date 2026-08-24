#pragma once

#include <atomic>
#include <cstdint>

namespace essekstudio::engine {

enum class TransportState : std::uint32_t
{
    stopped = 0,
    playing = 1
};

enum class TransportCommand : std::uint32_t
{
    none = 0,
    play = 1,
    stop = 2,
    returnToStart = 3
};

struct TransportSnapshot
{
    TransportState state {TransportState::stopped};
    std::int64_t samplePosition {0};
    double sampleRate {0.0};
    double elapsedSeconds {0.0};
};

// Real-time transport clock. Authoritative position is an int64 sample count
// advanced only by processBlock(). UI may request commands from the message
// thread; those commands are consumed on the audio thread in FIFO order.
class TransportClock final
{
public:
    static constexpr std::uint32_t commandQueueCapacity = 16;

    TransportClock() = default;

    void requestPlay() noexcept;
    void requestStop() noexcept;
    void requestReturnToStart() noexcept;

    // Audio thread (or tests): apply pending commands, then advance if playing.
    void processBlock(int sampleCount) noexcept;
    void applyPendingCommands() noexcept;
    void advance(int sampleCount) noexcept;

    // Device lifecycle, not the IO callback. Preserves logical elapsed time
    // across sample-rate changes: newPos = round(oldPos * newRate / oldRate).
    void setSampleRate(double newSampleRate) noexcept;

    [[nodiscard]] TransportSnapshot snapshot() const noexcept;
    [[nodiscard]] bool isPlaying() const noexcept;
    [[nodiscard]] std::int64_t samplePosition() const noexcept;
    [[nodiscard]] double sampleRate() const noexcept;
    [[nodiscard]] static bool commandQueueIsLockFree() noexcept;

private:
    void pushCommand(TransportCommand command) noexcept;
    void drainCommands() noexcept;
    void applyCommand(TransportCommand command) noexcept;

    std::atomic<std::uint32_t> writeIndex {0};
    std::atomic<std::uint32_t> readIndex {0};
    std::atomic<std::uint32_t> commands[commandQueueCapacity] {};

    std::atomic<std::uint32_t> playing {0};
    std::atomic<std::int64_t> position {0};
    std::atomic<double> rate {0.0};
};

[[nodiscard]] const char* toString(TransportState state) noexcept;

}

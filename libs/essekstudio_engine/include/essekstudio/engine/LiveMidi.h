#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace essekstudio::engine {

inline constexpr std::uint32_t liveMidiQueueCapacity = 1024;

enum class LiveMidiKind : std::uint8_t
{
    NoteOn = 1,
    NoteOff = 2
};

// Compact realtime event. No heap ownership. MIDI channel is 1..16.
struct LiveMidiEvent
{
    LiveMidiKind kind {LiveMidiKind::NoteOff};
    std::uint8_t channel {1};
    std::uint8_t pitch {0};
    std::uint8_t velocity {0};
    std::uint64_t sequenceNumber {0};
};

static_assert(std::is_trivially_copyable_v<LiveMidiEvent>,
              "LiveMidiEvent must be a POD-like SPSC slot type");

// Fixed-capacity SPSC queue. Producer: selected MIDI callback (or tests).
// Consumer: audio thread. Push/pop never allocate.
// Overflow sets panicRequested and rejects the event; the audio thread must
// panic-stop live MIDI voices and drain the queue at the next mix boundary.
class LiveMidiQueue final
{
public:
    LiveMidiQueue() = default;

    LiveMidiQueue(const LiveMidiQueue&) = delete;
    LiveMidiQueue& operator=(const LiveMidiQueue&) = delete;

    [[nodiscard]] bool push(LiveMidiEvent event) noexcept;
    [[nodiscard]] bool pop(LiveMidiEvent& out) noexcept;
    void drain() noexcept;
    void requestPanic() noexcept;
    [[nodiscard]] bool consumePanic() noexcept;
    [[nodiscard]] bool panicPending() const noexcept;
    [[nodiscard]] std::uint32_t size() const noexcept;
    [[nodiscard]] std::uint64_t activityCount() const noexcept;
    [[nodiscard]] static bool isLockFree() noexcept;
    [[nodiscard]] static constexpr std::uint32_t capacity() noexcept { return liveMidiQueueCapacity; }

private:
    LiveMidiEvent events[liveMidiQueueCapacity] {};
    std::atomic<std::uint32_t> writeIndex {0};
    std::atomic<std::uint32_t> readIndex {0};
    std::atomic<std::uint64_t> sequence {0};
    std::atomic<std::uint64_t> activity {0};
    std::atomic<bool> panicRequested {false};
};

[[nodiscard]] bool tryMakeLiveMidiEvent(const juce::MidiMessage& message, LiveMidiEvent& out) noexcept;

struct LiveMidiDeviceInfo
{
    std::string identifier;
    std::string name;
};

struct LiveMidiSessionStatus
{
    std::vector<LiveMidiDeviceInfo> devices;
    std::string selectedIdentifier;
    std::string selectedName;
    bool enabled {false};
    bool unavailable {false};
};

// Message-thread device owner. Exactly 0 or 1 MidiInput callback at a time.
// Identifiers are authoritative; names are labels. Session-only; not persisted.
class MidiRecording;

class LiveMidiInputController final : private juce::MidiInputCallback
{
public:
    explicit LiveMidiInputController(LiveMidiQueue& queue, MidiRecording* recording = nullptr);
    ~LiveMidiInputController() override;

    LiveMidiInputController(const LiveMidiInputController&) = delete;
    LiveMidiInputController& operator=(const LiveMidiInputController&) = delete;

    void refreshMidiInputs();
    bool selectMidiInput(const juce::String& deviceIdentifier);
    void disableMidiInput();
    void shutdown();
    void requestPanic() noexcept;
    void injectMidiMessage(const juce::MidiMessage& message) noexcept;
    // Test producer only, permitted when no physical input is open.
    bool injectNoteAtSample(LiveMidiEvent event, std::int64_t sample) noexcept;

    [[nodiscard]] LiveMidiSessionStatus status() const;
    [[nodiscard]] const std::vector<LiveMidiDeviceInfo>& devices() const noexcept { return available; }

private:
    void handleIncomingMidiMessage(juce::MidiInput* source, const juce::MidiMessage& message) override;
    void stopInput();
    void markUnavailableAndPanic();

    LiveMidiQueue& queue;
    MidiRecording* recording = nullptr;
    std::unique_ptr<juce::MidiInput> input;
    std::atomic<bool> accepting {false};
    juce::String selectedIdentifier;
    juce::String selectedName;
    bool unavailable {false};
    std::vector<LiveMidiDeviceInfo> available;
};

} // namespace essekstudio::engine

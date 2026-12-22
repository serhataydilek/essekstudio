#include <essekstudio/engine/LiveMidi.h>
#include <essekstudio/engine/MidiRecording.h>

namespace essekstudio::engine {
namespace {

constexpr std::uint32_t liveMidiQueueMask = liveMidiQueueCapacity - 1;

static_assert((liveMidiQueueCapacity & liveMidiQueueMask) == 0,
              "live MIDI queue capacity must be a power of two");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

} // namespace

bool LiveMidiQueue::push(LiveMidiEvent event) noexcept
{
    const auto write = writeIndex.load(std::memory_order_relaxed);
    const auto read = readIndex.load(std::memory_order_acquire);
    if ((write - read) >= liveMidiQueueCapacity)
    {
        panicRequested.store(true, std::memory_order_release);
        return false;
    }

    event.sequenceNumber = sequence.fetch_add(1, std::memory_order_relaxed) + 1;
    events[write & liveMidiQueueMask] = event;
    writeIndex.store(write + 1, std::memory_order_release);
    activity.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool LiveMidiQueue::pop(LiveMidiEvent& out) noexcept
{
    const auto read = readIndex.load(std::memory_order_relaxed);
    const auto write = writeIndex.load(std::memory_order_acquire);
    if (read == write)
        return false;

    out = events[read & liveMidiQueueMask];
    readIndex.store(read + 1, std::memory_order_release);
    return true;
}

void LiveMidiQueue::drain() noexcept
{
    const auto write = writeIndex.load(std::memory_order_acquire);
    readIndex.store(write, std::memory_order_release);
}

void LiveMidiQueue::requestPanic() noexcept
{
    panicRequested.store(true, std::memory_order_release);
}

bool LiveMidiQueue::consumePanic() noexcept
{
    return panicRequested.exchange(false, std::memory_order_acq_rel);
}

bool LiveMidiQueue::panicPending() const noexcept
{
    return panicRequested.load(std::memory_order_acquire);
}

std::uint32_t LiveMidiQueue::size() const noexcept
{
    const auto write = writeIndex.load(std::memory_order_acquire);
    const auto read = readIndex.load(std::memory_order_relaxed);
    return write - read;
}

std::uint64_t LiveMidiQueue::activityCount() const noexcept
{
    return activity.load(std::memory_order_relaxed);
}

bool LiveMidiQueue::isLockFree() noexcept
{
    return std::atomic<std::uint32_t>::is_always_lock_free
        && std::atomic<std::uint64_t>::is_always_lock_free
        && std::atomic<bool>::is_always_lock_free;
}

bool tryMakeLiveMidiEvent(const juce::MidiMessage& message, LiveMidiEvent& out) noexcept
{
    out = LiveMidiEvent {};
    const int channel = message.getChannel();
    if (channel < 1 || channel > 16)
        return false;

    const int pitch = message.getNoteNumber();
    if (pitch < 0 || pitch > 127)
        return false;

    if (message.isNoteOn(true))
    {
        const int velocity = message.getVelocity();
        out.channel = static_cast<std::uint8_t>(channel);
        out.pitch = static_cast<std::uint8_t>(pitch);
        if (velocity <= 0)
        {
            out.kind = LiveMidiKind::NoteOff;
            out.velocity = 0;
            return true;
        }

        out.kind = LiveMidiKind::NoteOn;
        out.velocity = static_cast<std::uint8_t>(velocity > 127 ? 127 : velocity);
        return true;
    }

    if (message.isNoteOff())
    {
        out.kind = LiveMidiKind::NoteOff;
        out.channel = static_cast<std::uint8_t>(channel);
        out.pitch = static_cast<std::uint8_t>(pitch);
        out.velocity = 0;
        return true;
    }

    return false;
}

LiveMidiInputController::LiveMidiInputController(LiveMidiQueue& queueToUse, MidiRecording* recorder)
    : queue(queueToUse), recording(recorder)
{
}

LiveMidiInputController::~LiveMidiInputController()
{
    shutdown();
}

void LiveMidiInputController::refreshMidiInputs()
{
    available.clear();
    const auto listed = juce::MidiInput::getAvailableDevices();
    for (const auto& info : listed)
    {
        LiveMidiDeviceInfo device;
        device.identifier = info.identifier.toStdString();
        device.name = info.name.toStdString();
        available.push_back(std::move(device));
    }

    if (selectedIdentifier.isEmpty())
        return;

    bool found = false;
    for (const auto& device : available)
    {
        if (device.identifier == selectedIdentifier.toStdString())
        {
            found = true;
            selectedName = juce::String::fromUTF8(device.name.c_str());
            break;
        }
    }

    if (!found)
        markUnavailableAndPanic();
}

bool LiveMidiInputController::selectMidiInput(const juce::String& deviceIdentifier)
{
    if (deviceIdentifier.isEmpty())
    {
        disableMidiInput();
        return false;
    }

    stopInput();
    queue.requestPanic();
    if (recording) recording->requestFinish();
    selectedIdentifier = deviceIdentifier;
    selectedName.clear();
    unavailable = false;

    for (const auto& device : available)
    {
        if (device.identifier == deviceIdentifier.toStdString())
        {
            selectedName = juce::String::fromUTF8(device.name.c_str());
            break;
        }
    }

    auto opened = juce::MidiInput::openDevice(deviceIdentifier, this);
    if (opened == nullptr)
    {
        markUnavailableAndPanic();
        return false;
    }

    input = std::move(opened);
    accepting.store(true, std::memory_order_release);
    input->start();
    return true;
}

void LiveMidiInputController::disableMidiInput()
{
    stopInput();
    selectedIdentifier.clear();
    selectedName.clear();
    unavailable = false;
    queue.requestPanic();
    if (recording) recording->requestFinish();
}

void LiveMidiInputController::shutdown()
{
    accepting.store(false, std::memory_order_release);
    stopInput();
    selectedIdentifier.clear();
    selectedName.clear();
    unavailable = false;
    queue.requestPanic();
    if (recording) recording->requestFinish();
}

void LiveMidiInputController::requestPanic() noexcept
{
    queue.requestPanic();
    if (recording) recording->requestFinish();
}

void LiveMidiInputController::injectMidiMessage(const juce::MidiMessage& message) noexcept
{
    handleIncomingMidiMessage(nullptr, message);
}

LiveMidiSessionStatus LiveMidiInputController::status() const
{
    LiveMidiSessionStatus result;
    result.devices = available;
    result.selectedIdentifier = selectedIdentifier.toStdString();
    result.selectedName = selectedName.toStdString();
    result.enabled = input != nullptr && accepting.load(std::memory_order_relaxed);
    result.unavailable = unavailable;
    return result;
}

void LiveMidiInputController::handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& message)
{
    if (!accepting.load(std::memory_order_acquire))
        return;

    LiveMidiEvent event;
    if (!tryMakeLiveMidiEvent(message, event))
        return;

    const bool monitored = queue.push(event);
    if (recording)
    {
        if (!monitored) recording->signalOverflow();
        else (void) recording->captureAtTime(event, message.getTimeStamp());
    }
}

bool LiveMidiInputController::injectNoteAtSample(LiveMidiEvent event, std::int64_t sample) noexcept
{
    if (input || accepting.load() || sample < 0 || event.channel < 1 || event.channel > 16
        || event.pitch > 127 || event.velocity > 127
        || (event.kind != LiveMidiKind::NoteOn && event.kind != LiveMidiKind::NoteOff)) return false;
    if (event.velocity == 0) event.kind = LiveMidiKind::NoteOff;
    const bool monitored = queue.push(event);
    if (recording)
    {
        if (!monitored) recording->signalOverflow();
        else (void) recording->captureAtSample(event, sample);
    }
    return monitored;
}

void LiveMidiInputController::stopInput()
{
    accepting.store(false, std::memory_order_release);
    if (input != nullptr)
    {
        input->stop();
        input.reset();
    }
}

void LiveMidiInputController::markUnavailableAndPanic()
{
    stopInput();
    unavailable = true;
    queue.requestPanic();
    if (recording) recording->requestFinish();
}

} // namespace essekstudio::engine

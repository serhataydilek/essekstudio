#include <essekstudio/engine/Sampler.h>

namespace essekstudio::engine {
namespace {

constexpr std::uint32_t liveQueueMask = samplerLiveQueueCapacity - 1;

static_assert((samplerLiveQueueCapacity & liveQueueMask) == 0,
              "sampler live queue capacity must be a power of two");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
static_assert(std::atomic<int>::is_always_lock_free);

void mixVoiceSpan(const PreparedBuffer& buffer,
                  std::int64_t sourceOffset,
                  std::int64_t count,
                  float* const* channels,
                  int destOffset,
                  int channelCount) noexcept
{
    if (count <= 0 || destOffset < 0)
        return;

    const int mixChannels = channelCount < 2 ? channelCount : 2;

    for (int channel = 0; channel < mixChannels; ++channel)
    {
        if (channels == nullptr || channels[channel] == nullptr)
            continue;

        const float* source = snapshotChannel(buffer, channel);
        if (source == nullptr)
            continue;

        float* dest = channels[channel] + destOffset;
        const float* src = source + sourceOffset;
        for (std::int64_t i = 0; i < count; ++i)
            dest[i] += src[i];
    }
}

[[nodiscard]] const PreparedBuffer* sourceBuffer(const EngineSnapshot& snapshot, int sourceIndex) noexcept
{
    if (sourceIndex < 0 || sourceIndex >= static_cast<int>(snapshot.samplerSources.size()))
        return nullptr;

    const int bufferIndex = snapshot.samplerSources[static_cast<std::size_t>(sourceIndex)].bufferIndex;
    if (bufferIndex < 0 || bufferIndex >= static_cast<int>(snapshot.buffers.size()))
        return nullptr;

    return &snapshot.buffers[static_cast<std::size_t>(bufferIndex)];
}

} // namespace

void SamplerEngine::requestLiveTrigger(int sourceIndex) noexcept
{
    if (sourceIndex < 0)
        return;

    const auto write = writeIndex.load(std::memory_order_relaxed);
    const auto read = readIndex.load(std::memory_order_acquire);
    if ((write - read) >= samplerLiveQueueCapacity)
        readIndex.store(write - samplerLiveQueueCapacity + 1, std::memory_order_release);

    liveCommands[write & liveQueueMask].store(static_cast<std::uint32_t>(sourceIndex), std::memory_order_relaxed);
    writeIndex.store(write + 1, std::memory_order_release);
}

void SamplerEngine::reset() noexcept
{
    for (auto& voice : voices)
        voice = Voice {};
    activeCount = 0;
    hasPosition = false;
    nextSample = 0;
    snapshotGeneration = 0;
    publishActiveCount();
}

int SamplerEngine::activeVoiceCount() const noexcept
{
    return publishedActiveCount.load(std::memory_order_relaxed);
}

int SamplerEngine::pendingLiveTriggerCount() const noexcept
{
    const auto write = writeIndex.load(std::memory_order_acquire);
    const auto read = readIndex.load(std::memory_order_relaxed);
    return static_cast<int>(write - read);
}

bool SamplerEngine::liveQueueIsLockFree() noexcept
{
    return std::atomic<std::uint32_t>::is_always_lock_free
        && std::atomic<int>::is_always_lock_free;
}

void SamplerEngine::publishActiveCount() noexcept
{
    publishedActiveCount.store(activeCount, std::memory_order_relaxed);
}

int SamplerEngine::allocateVoice() noexcept
{
    for (int i = 0; i < maxSamplerVoices; ++i)
    {
        if (!voices[i].active)
            return i;
    }

    int steal = 0;
    for (int i = 1; i < maxSamplerVoices; ++i)
    {
        if (voices[i].startSample < voices[steal].startSample)
            steal = i;
    }

    voices[steal].active = false;
    --activeCount;
    return steal;
}

void SamplerEngine::startVoice(int sourceIndex, std::int64_t startSample, std::int64_t sourceFrame) noexcept
{
    if (sourceIndex < 0 || sourceFrame < 0)
        return;

    const int index = allocateVoice();
    auto& voice = voices[index];
    voice.active = true;
    voice.sourceIndex = sourceIndex;
    voice.sourceFrame = sourceFrame;
    voice.startSample = startSample;
    ++activeCount;
}

void SamplerEngine::drainLiveTriggers(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept
{
    auto read = readIndex.load(std::memory_order_relaxed);
    const auto write = writeIndex.load(std::memory_order_acquire);

    while (read != write)
    {
        const auto raw = liveCommands[read & liveQueueMask].load(std::memory_order_relaxed);
        const auto sourceIndex = static_cast<int>(raw);
        if (sourceBuffer(snapshot, sourceIndex) != nullptr)
            startVoice(sourceIndex, blockStart, 0);
        ++read;
    }

    readIndex.store(read, std::memory_order_release);
}

void SamplerEngine::reconstructLateVoices(const EngineSnapshot& snapshot, std::int64_t blockStart) noexcept
{
    for (const auto& trigger : snapshot.samplerTriggers)
    {
        if (trigger.startSample >= blockStart)
            continue;

        const auto* buffer = sourceBuffer(snapshot, trigger.sourceIndex);
        if (buffer == nullptr || buffer->frameCount <= 0)
            continue;

        const auto elapsed = blockStart - trigger.startSample;
        if (elapsed >= buffer->frameCount)
            continue;

        startVoice(trigger.sourceIndex, trigger.startSample, elapsed);
    }
}

void SamplerEngine::fireScheduledTriggers(const EngineSnapshot& snapshot,
                                          std::int64_t blockStart,
                                          std::int64_t blockEnd) noexcept
{
    for (const auto& trigger : snapshot.samplerTriggers)
    {
        if (trigger.startSample < blockStart || trigger.startSample >= blockEnd)
            continue;
        if (sourceBuffer(snapshot, trigger.sourceIndex) == nullptr)
            continue;

        startVoice(trigger.sourceIndex, trigger.startSample, 0);
    }
}

void SamplerEngine::mixVoices(const EngineSnapshot& snapshot,
                              std::int64_t blockStart,
                              int sampleCount,
                              float* const* channels,
                              int channelCount) noexcept
{
    const auto blockEnd = blockStart + static_cast<std::int64_t>(sampleCount);

    for (auto& voice : voices)
    {
        if (!voice.active)
            continue;

        const auto* buffer = sourceBuffer(snapshot, voice.sourceIndex);
        if (buffer == nullptr || buffer->frameCount <= 0 || voice.sourceFrame >= buffer->frameCount)
        {
            voice.active = false;
            --activeCount;
            continue;
        }

        int destOffset = 0;
        if (voice.startSample >= blockStart && voice.startSample < blockEnd && voice.sourceFrame == 0)
            destOffset = static_cast<int>(voice.startSample - blockStart);

        const auto destRemaining = static_cast<std::int64_t>(sampleCount) - static_cast<std::int64_t>(destOffset);
        if (destRemaining <= 0)
            continue;

        const auto sourceRemaining = buffer->frameCount - voice.sourceFrame;
        auto count = sourceRemaining < destRemaining ? sourceRemaining : destRemaining;
        if (count <= 0)
        {
            voice.active = false;
            --activeCount;
            continue;
        }

        mixVoiceSpan(*buffer, voice.sourceFrame, count, channels, destOffset, channelCount);
        voice.sourceFrame += count;
        if (voice.sourceFrame >= buffer->frameCount)
        {
            voice.active = false;
            --activeCount;
        }
    }
}

void SamplerEngine::mix(const EngineSnapshot& snapshot,
                        std::int64_t blockStart,
                        int sampleCount,
                        float* const* channels,
                        int channelCount) noexcept
{
    if (channels == nullptr || sampleCount <= 0 || channelCount <= 0 || blockStart < 0)
        return;

    const bool seekOrNewSnapshot = !hasPosition
                                   || nextSample != blockStart
                                   || snapshotGeneration != snapshot.generation;
    if (seekOrNewSnapshot)
    {
        for (auto& voice : voices)
            voice = Voice {};
        activeCount = 0;
        reconstructLateVoices(snapshot, blockStart);
        snapshotGeneration = snapshot.generation;
        hasPosition = true;
    }

    drainLiveTriggers(snapshot, blockStart);
    fireScheduledTriggers(snapshot, blockStart, blockStart + static_cast<std::int64_t>(sampleCount));
    mixVoices(snapshot, blockStart, sampleCount, channels, channelCount);

    nextSample = blockStart + static_cast<std::int64_t>(sampleCount);
    publishActiveCount();
}

} // namespace essekstudio::engine

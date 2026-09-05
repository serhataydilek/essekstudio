#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/HostPlayHead.h>

#include <algorithm>

namespace essekstudio::engine {
namespace {

void processFxChain(const PreparedMixerFxSlot* slots,
                    int count,
                    float* left,
                    float* right,
                    int frames,
                    PluginRuntimeHost* hosted,
                    const HostPlayHeadState* playhead) noexcept
{
    for (int s = 0; s < count; ++s)
    {
        const auto& slot = slots[s];
        if (slot.bypass)
            continue;
        if (slot.kind == PreparedFxKind::UtilityGain)
        {
            const float gain = slot.value;
            for (int i = 0; i < frames; ++i)
            {
                left[i] *= gain;
                right[i] *= gain;
            }
        }
        else if (slot.kind == PreparedFxKind::HardClip)
        {
            const float threshold = slot.value;
            const float negative = -threshold;
            for (int i = 0; i < frames; ++i)
            {
                if (left[i] > threshold)
                    left[i] = threshold;
                else if (left[i] < negative)
                    left[i] = negative;
                if (right[i] > threshold)
                    right[i] = threshold;
                else if (right[i] < negative)
                    right[i] = negative;
            }
        }
        else if (slot.kind == PreparedFxKind::ExternalPlugin)
        {
            if (slot.missing || hosted == nullptr || slot.hostedIndex < 0)
                continue;
            HostPlayHeadState head {};
            if (playhead != nullptr)
                head = *playhead;
            hosted->process(slot.hostedIndex, left, right, frames, head);
        }
    }
}

} // namespace

MixerEngine::MixerEngine()
{
    scratch.assign(static_cast<std::size_t>(maxPreparedMixerChannels) * 2u
                        * static_cast<std::size_t>(maxMixerScratchFrames)
                        + 2u * static_cast<std::size_t>(maxMixerScratchFrames),
                    0.0f);
}

void MixerEngine::mix(const EngineSnapshot& snapshot,
                        SamplerEngine& sampler,
                        std::int64_t blockStart,
                        int sampleCount,
                        float* const* output,
                        int channelCount,
                        bool playing,
                        PluginRuntimeHost* hosted,
                        const HostPlayHeadState* playhead) noexcept
{
    (void)playhead;
    if (output == nullptr || sampleCount <= 0 || channelCount <= 0 || blockStart < 0)
        return;

    const bool reset = resetRequested.exchange(false, std::memory_order_acq_rel)
        || instrumentGeneration != snapshot.generation || wasPlaying != playing
        || (playing && expectedStart != blockStart);
    if (hosted && reset) hosted->resetInstrumentNotes();
    instrumentGeneration = snapshot.generation;
    expectedStart = blockStart + sampleCount;
    wasPlaying = playing;
    HostedNoteEvent liveEvents[liveMidiQueueCapacity];
    std::size_t liveCount = 0;
    if (snapshot.liveHostedIndex >= 0)
    {
        auto& queue = sampler.liveMidiQueue();
        if (queue.consumePanic())
        {
            if (hosted) hosted->resetInstrumentNotes();
            queue.drain();
        }
        LiveMidiEvent event;
        while (liveCount < liveMidiQueueCapacity && queue.pop(event))
            liveEvents[liveCount++] = {blockStart, event.pitch,
                event.kind == LiveMidiKind::NoteOn ? event.velocity : 0};
    }
    const auto& mixer = snapshot.mixer;
    if (mixer.channels.empty())
    {
        if (playing)
            mixPreparedClips(snapshot, blockStart, sampleCount, output, channelCount);
        sampler.mix(snapshot, blockStart, sampleCount, output, channelCount, nullptr, playing);
        return;
    }

    const int preparedCount = static_cast<int>(mixer.channels.size());
    const int busCount = preparedCount < maxPreparedMixerChannels ? preparedCount : maxPreparedMixerChannels;
    const float masterGain = mixer.masterMute ? 0.0f : mixer.masterGain;
    const std::size_t channelScratch = static_cast<std::size_t>(maxPreparedMixerChannels) * 2u
                                        * static_cast<std::size_t>(maxMixerScratchFrames);

    float channelLeftGain[maxPreparedMixerChannels];
    float channelRightGain[maxPreparedMixerChannels];
    for (int c = 0; c < busCount; ++c)
    {
        const auto& channel = mixer.channels[static_cast<std::size_t>(c)];
        if (!channel.enabled)
        {
            channelLeftGain[c] = 0.0f;
            channelRightGain[c] = 0.0f;
            continue;
        }
        channelLeftGain[c] = channel.linearGain * channel.panLeft;
        channelRightGain[c] = channel.linearGain * channel.panRight;
    }

    int done = 0;
    while (done < sampleCount)
    {
        const int remaining = sampleCount - done;
        const int chunk = remaining < maxMixerScratchFrames ? remaining : maxMixerScratchFrames;
        const auto chunkStart = blockStart + static_cast<std::int64_t>(done);

        MixerAccum accum;
        accum.channelCount = busCount;
        for (int c = 0; c < busCount; ++c)
        {
            accum.left[c] = scratch.data()
                             + static_cast<std::size_t>(c) * 2u * static_cast<std::size_t>(maxMixerScratchFrames);
            accum.right[c] = accum.left[c] + maxMixerScratchFrames;
            std::fill(accum.left[c], accum.left[c] + chunk, 0.0f);
            std::fill(accum.right[c], accum.right[c] + chunk, 0.0f);
        }

        if (playing)
            mixPreparedClips(snapshot, chunkStart, chunk, output, channelCount, &accum);
        sampler.mix(snapshot, chunkStart, chunk, output, channelCount, &accum, playing);

        if (hosted)
        {
            const auto head = makeHostPlayHead(playing, chunkStart, snapshot.renderSampleRate, snapshot.milliBpm);
            for (const auto& instrument : snapshot.instruments)
            {
                if (!hosted->audioMatches(instrument.hostedIndex, instrument.runtimeToken)) continue;
                std::fill_n(instrumentLeft, chunk, 0.0f);
                std::fill_n(instrumentRight, chunk, 0.0f);
                auto first = std::lower_bound(instrument.events.begin(), instrument.events.end(), chunkStart,
                    [](const auto& event, auto sample) { return event.sample < sample; });
                auto last = std::lower_bound(first, instrument.events.end(), chunkStart + chunk,
                    [](const auto& event, auto sample) { return event.sample < sample; });
                std::span<const HostedNoteEvent> notes;
                if (playing && !instrument.bypass) notes = {first, last};
                std::span<const HostedNoteEvent> live;
                if (done == 0 && !instrument.bypass && instrument.hostedIndex == snapshot.liveHostedIndex)
                    live = {liveEvents, liveCount};
                // Process bypassed instruments with no new notes so reset messages are delivered.
                hosted->processInstrument(instrument.hostedIndex, instrumentLeft, instrumentRight, chunk, head, notes, live);
                const int bus = instrument.mixerChannelIndex;
                if (!instrument.bypass && accum.validIndex(bus))
                    for (int i = 0; i < chunk; ++i)
                    {
                        accum.left[bus][i] += instrumentLeft[i];
                        accum.right[bus][i] += instrumentRight[i];
                    }
            }
        }
        float* masterLeft = scratch.data() + channelScratch;
        float* masterRight = masterLeft + maxMixerScratchFrames;
        std::fill(masterLeft, masterLeft + chunk, 0.0f);
        std::fill(masterRight, masterRight + chunk, 0.0f);

        for (int c = 0; c < busCount; ++c)
        {
            const auto& channel = mixer.channels[static_cast<std::size_t>(c)];
            const auto chunkHead = makeHostPlayHead(playing, chunkStart, snapshot.renderSampleRate, snapshot.milliBpm);
            processFxChain(channel.fx, channel.fxCount, accum.left[c], accum.right[c], chunk, hosted, &chunkHead);
            for (int i = 0; i < chunk; ++i)
            {
                masterLeft[i] += accum.left[c][i] * channelLeftGain[c];
                masterRight[i] += accum.right[c][i] * channelRightGain[c];
            }
        }

        const auto masterHead = makeHostPlayHead(playing, chunkStart, snapshot.renderSampleRate, snapshot.milliBpm);
        processFxChain(mixer.masterFx, mixer.masterFxCount, masterLeft, masterRight, chunk, hosted, &masterHead);

        for (int i = 0; i < chunk; ++i)
        {
            if (output[0] != nullptr)
                output[0][done + i] += masterLeft[i] * masterGain;
            if (channelCount > 1 && output[1] != nullptr)
                output[1][done + i] += masterRight[i] * masterGain;
        }

        done += chunk;
    }
}

} // namespace essekstudio::engine

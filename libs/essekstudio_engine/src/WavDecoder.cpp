#include <essekstudio/engine/WavDecoder.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

namespace essekstudio::engine {
namespace {

void buildWaveform(PreparedAsset& asset)
{
    asset.waveform.bucketCount = waveformBucketCount;
    asset.waveform.minima.assign(static_cast<std::size_t>(waveformBucketCount), 0.0f);
    asset.waveform.maxima.assign(static_cast<std::size_t>(waveformBucketCount), 0.0f);

    if (asset.frameCount <= 0 || asset.channelCount <= 0 || asset.planar.empty())
        return;

    const auto framesPerBucket = static_cast<double>(asset.frameCount) / static_cast<double>(waveformBucketCount);

    for (int bucket = 0; bucket < waveformBucketCount; ++bucket)
    {
        const auto start = static_cast<std::int64_t>(std::floor(static_cast<double>(bucket) * framesPerBucket));
        auto end = static_cast<std::int64_t>(std::floor(static_cast<double>(bucket + 1) * framesPerBucket));
        if (end <= start)
            end = start + 1;
        if (end > asset.frameCount)
            end = asset.frameCount;

        float minimum = 0.0f;
        float maximum = 0.0f;
        bool haveSample = false;

        for (std::int64_t frame = start; frame < end; ++frame)
        {
            float mixed = 0.0f;
            for (int channel = 0; channel < asset.channelCount; ++channel)
            {
                mixed += asset.planar[static_cast<std::size_t>(channel) * static_cast<std::size_t>(asset.frameCount)
                                      + static_cast<std::size_t>(frame)];
            }
            mixed /= static_cast<float>(asset.channelCount);

            if (!haveSample)
            {
                minimum = mixed;
                maximum = mixed;
                haveSample = true;
            }
            else
            {
                if (mixed < minimum)
                    minimum = mixed;
                if (mixed > maximum)
                    maximum = mixed;
            }
        }

        asset.waveform.minima[static_cast<std::size_t>(bucket)] = minimum;
        asset.waveform.maxima[static_cast<std::size_t>(bucket)] = maximum;
    }
}

} // namespace

WavDecodeResult decodeWavFile(const std::string& path, const core::EntityId& assetId)
{
    WavDecodeResult result;
    result.asset.assetId = assetId;

    if (path.empty())
    {
        result.error = "WAV path is empty.";
        return result;
    }

    const juce::File file(path);
    if (!file.existsAsFile())
    {
        result.error = "WAV file is missing.";
        return result;
    }

    if (!file.hasFileExtension(".wav"))
    {
        result.error = "Only WAV files are supported.";
        return result;
    }

    juce::WavAudioFormat format;
    auto stream = file.createInputStream();
    if (stream == nullptr)
    {
        result.error = "WAV file could not be opened.";
        return result;
    }

    std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(stream.release(), true));
    if (reader == nullptr)
    {
        result.error = "File is not a supported PCM WAV.";
        return result;
    }

    if (reader->numChannels < 1 || static_cast<int>(reader->numChannels) > maxSupportedChannels)
    {
        result.error = "WAV channel count is not supported in Phase 2A (mono or stereo only).";
        return result;
    }

    if (reader->sampleRate < 8000.0 || reader->sampleRate > 192000.0)
    {
        result.error = "WAV sample rate is outside the Phase 2A range (8 kHz-192 kHz).";
        return result;
    }

    if (reader->lengthInSamples <= 0)
    {
        result.error = "WAV file contains no audio frames.";
        return result;
    }

    if (reader->lengthInSamples > maxSupportedSourceFrames)
    {
        result.error = "WAV is longer than the Phase 2A in-memory limit (120 s at 192 kHz).";
        return result;
    }

    const auto frames = static_cast<std::int64_t>(reader->lengthInSamples);
    const auto channels = static_cast<int>(reader->numChannels);
    juce::AudioBuffer<float> buffer(channels, static_cast<int>(frames));
    buffer.clear();

    if (!reader->read(&buffer, 0, static_cast<int>(frames), 0, true, true))
    {
        result.error = "WAV decode failed.";
        return result;
    }

    result.asset.sourceSampleRate = reader->sampleRate;
    result.asset.channelCount = channels;
    result.asset.frameCount = frames;
    result.asset.planar.resize(static_cast<std::size_t>(channels) * static_cast<std::size_t>(frames), 0.0f);

    for (int channel = 0; channel < channels; ++channel)
    {
        const float* source = buffer.getReadPointer(channel);
        float* dest = result.asset.planar.data()
                      + static_cast<std::size_t>(channel) * static_cast<std::size_t>(frames);
        std::copy(source, source + static_cast<std::size_t>(frames), dest);
    }

    buildWaveform(result.asset);
    result.asset.available = true;
    result.ok = true;
    return result;
}

}

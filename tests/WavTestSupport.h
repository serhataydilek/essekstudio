#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <functional>
#include <string>

namespace essekstudio::tests {

inline juce::File writeTempWav(const std::string& stem,
                               double sampleRate,
                               int channels,
                               int frames,
                               const std::function<float(int channel, int frame)>& generator)
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
                    .getNonexistentChildFile(stem, ".wav");
    juce::WavAudioFormat format;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return {};

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    std::unique_ptr<juce::AudioFormatWriter> writer(
        format.createWriterFor(stream.release(),
                               sampleRate,
                               static_cast<unsigned int>(channels),
                               16,
                               {},
                               0));
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
    if (writer == nullptr)
        return {};

    juce::AudioBuffer<float> buffer(channels, frames);
    for (int channel = 0; channel < channels; ++channel)
        for (int frame = 0; frame < frames; ++frame)
            buffer.setSample(channel, frame, generator(channel, frame));

    writer->writeFromAudioSampleBuffer(buffer, 0, frames);
    writer.reset();
    return file;
}

} // namespace essekstudio::tests

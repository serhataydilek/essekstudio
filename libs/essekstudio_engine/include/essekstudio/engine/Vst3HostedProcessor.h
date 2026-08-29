#pragma once

#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/PluginCatalog.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <functional>
#include <memory>

namespace essekstudio::engine {

class Vst3HostedProcessor final : public HostedProcessor,
                                  private juce::AudioPlayHead,
                                  private juce::AudioProcessorListener
{
public:
    using DirtyCallback = std::function<void()>;

    Vst3HostedProcessor(std::unique_ptr<juce::AudioPluginInstance> instance, DirtyCallback onDirty);
    ~Vst3HostedProcessor() override;

    void prepare(double sampleRate, int maxBlockSize) override;
    void releaseResources() override;
    void processStereo(float* left, float* right, int frames, const HostPlayHeadState& playhead) noexcept override;
    bool getState(std::vector<std::uint8_t>& out) override;
    bool setState(const std::vector<std::uint8_t>& in) override;
    [[nodiscard]] int latencySamples() const noexcept override;
    [[nodiscard]] bool hasEditor() const noexcept override;
    [[nodiscard]] juce::AudioPluginInstance* instance() noexcept { return plugin.get(); }
    [[nodiscard]] int processCallCount() const noexcept override { return processCalls.load(); }
    [[nodiscard]] HostPlayHeadState lastPlayHead() const noexcept override { return lastHead; }
    [[nodiscard]] double preparedSampleRate() const noexcept override { return preparedRate; }
    [[nodiscard]] int preparedBlockSize() const noexcept override { return preparedBlock; }

    static std::unique_ptr<Vst3HostedProcessor> create(juce::AudioPluginFormatManager& formats,
                                                       const juce::PluginDescription& description,
                                                       const std::vector<std::uint8_t>& state,
                                                       double sampleRate,
                                                       int maxBlockSize,
                                                       DirtyCallback onDirty,
                                                       std::string& error);

private:
    juce::Optional<PositionInfo> getPosition() const override;
    void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override;
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails&) override;

    std::unique_ptr<juce::AudioPluginInstance> plugin;
    DirtyCallback onDirty;
    juce::MidiBuffer midi;
    HostPlayHeadState lastHead {};
    mutable HostPlayHeadState playheadCopy {};
    std::atomic<int> processCalls {0};
    double preparedRate {0.0};
    int preparedBlock {0};
};

class Vst3HostedProcessorFactory final : public HostedProcessorFactory
{
public:
    explicit Vst3HostedProcessorFactory(PluginCatalog& catalog);
    std::unique_ptr<HostedProcessor> create(const core::MixerFxPluginDescriptor& descriptor,
                                            const std::vector<std::uint8_t>& state,
                                            double sampleRate,
                                            int maxBlockSize,
                                            std::string& error) override;
    [[nodiscard]] bool isAvailable(const core::MixerFxPluginDescriptor& descriptor) const override;
    void setDirtyCallback(Vst3HostedProcessor::DirtyCallback callback) { onDirty = std::move(callback); }

private:
    PluginCatalog& catalog;
    Vst3HostedProcessor::DirtyCallback onDirty;
};

} // namespace essekstudio::engine

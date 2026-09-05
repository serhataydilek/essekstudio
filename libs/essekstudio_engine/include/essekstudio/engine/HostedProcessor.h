#pragma once

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/HostPlayHead.h>

#include <essekstudio/engine/EngineSnapshot.h>
#include <span>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace essekstudio::engine {

class HostedProcessor
{
public:
    virtual ~HostedProcessor() = default;

    virtual void prepare(double sampleRate, int maxBlockSize) = 0;
    virtual void releaseResources() = 0;
    virtual void processStereo(float* left, float* right, int frames, const HostPlayHeadState& playhead) noexcept = 0;
    // Events use absolute sample positions; only the VST wrapper translates to MIDI offsets.
    virtual void processInstrument(float*, float*, int, const HostPlayHeadState&,
                                   std::span<const HostedNoteEvent>, std::span<const HostedNoteEvent>) noexcept {}
    virtual void resetNotes() noexcept {}
    virtual bool getState(std::vector<std::uint8_t>& out) = 0;
    virtual bool setState(const std::vector<std::uint8_t>& in) = 0;
    [[nodiscard]] virtual int latencySamples() const noexcept = 0;
    [[nodiscard]] virtual bool hasEditor() const noexcept { return false; }
    [[nodiscard]] virtual int processCallCount() const noexcept { return 0; }
    [[nodiscard]] virtual HostPlayHeadState lastPlayHead() const noexcept { return {}; }
    [[nodiscard]] virtual double preparedSampleRate() const noexcept { return 0.0; }
    [[nodiscard]] virtual int preparedBlockSize() const noexcept { return 0; }
    [[nodiscard]] virtual bool processDuringPrepare() const noexcept { return false; }
};

class HostedProcessorFactory
{
public:
    virtual ~HostedProcessorFactory() = default;
    virtual std::unique_ptr<HostedProcessor> create(const core::MixerFxPluginDescriptor& descriptor,
                                                    const std::vector<std::uint8_t>& state,
                                                    double sampleRate,
                                                    int maxBlockSize,
                                                    std::string& error) = 0;
    [[nodiscard]] virtual bool isAvailable(const core::MixerFxPluginDescriptor& descriptor) const = 0;
};

struct HostedDestructionProbe
{
    std::atomic<bool> destroyed {false};
    std::atomic<std::thread::id> destructorThread {};
};

class MockGainProcessor final : public HostedProcessor
{
public:
    explicit MockGainProcessor(float gain = 2.0f, std::shared_ptr<HostedDestructionProbe> probe = {});
    ~MockGainProcessor() override;

    void prepare(double sampleRate, int maxBlockSize) override;
    void releaseResources() override;
    void processStereo(float* left, float* right, int frames, const HostPlayHeadState& playhead) noexcept override;
    bool getState(std::vector<std::uint8_t>& out) override;
    bool setState(const std::vector<std::uint8_t>& in) override;
    [[nodiscard]] int latencySamples() const noexcept override { return latency; }
    [[nodiscard]] int processCallCount() const noexcept override { return processCalls.load(); }
    [[nodiscard]] HostPlayHeadState lastPlayHead() const noexcept override { return lastHead; }
    [[nodiscard]] double preparedSampleRate() const noexcept override { return preparedRate; }
    [[nodiscard]] int preparedBlockSize() const noexcept override { return preparedBlock; }
    [[nodiscard]] bool processDuringPrepare() const noexcept override { return concurrentPrepare.load(); }

    void setGain(float next) noexcept { gain.store(next); }
    [[nodiscard]] float currentGain() const noexcept { return gain.load(); }
    void setLatency(int samples) noexcept { latency = samples; }
    void setCaptureFails(bool shouldFail) noexcept { captureFails = shouldFail; }
    std::atomic<bool> preparing {false};

private:
    std::atomic<float> gain {2.0f};
    std::atomic<int> processCalls {0};
    std::atomic<bool> concurrentPrepare {false};
    int latency {0};
    bool captureFails {false};
    double preparedRate {0.0};
    int preparedBlock {0};
    HostPlayHeadState lastHead {};
    std::shared_ptr<HostedDestructionProbe> probe;
};

class MockHostedProcessorFactory final : public HostedProcessorFactory
{
public:
    std::unique_ptr<HostedProcessor> create(const core::MixerFxPluginDescriptor& descriptor,
                                            const std::vector<std::uint8_t>& state,
                                            double sampleRate,
                                            int maxBlockSize,
                                            std::string& error) override;
    [[nodiscard]] bool isAvailable(const core::MixerFxPluginDescriptor& descriptor) const override;

    void setAvailable(const core::MixerFxPluginDescriptor& descriptor, bool available);
    void setDefaultGain(float gain) noexcept { defaultGain = gain; }
    void setCaptureFails(bool shouldFail) noexcept { captureFails = shouldFail; }
    void setLatency(int samples) noexcept { latency = samples; }
    std::shared_ptr<HostedDestructionProbe> probe {std::make_shared<HostedDestructionProbe>()};
    MockGainProcessor* lastCreated {nullptr};

private:
    std::vector<core::MixerFxPluginDescriptor> available;
    float defaultGain {2.0f};
    bool captureFails {false};
    int latency {0};
};

[[nodiscard]] core::MixerFxPluginDescriptor makeMockPluginDescriptor(std::string uniqueId = "mock-gain-1",
                                                                     std::string name = "Mock Gain");

[[nodiscard]] std::vector<core::EntityId> externalPluginSlotIds(const core::ProjectDocument& document);

} // namespace essekstudio::engine

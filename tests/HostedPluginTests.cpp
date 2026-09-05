#include "WavTestSupport.h"

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/HostPlayHead.h>
#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/PluginCatalog.h>
#include <essekstudio/engine/PluginRuntimeHost.h>
#include <essekstudio/engine/PreparedAsset.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using essekstudio::core::hardClipThreshold;
using essekstudio::core::makeEntityId;
using essekstudio::core::maxMixerFxSlots;
using essekstudio::core::maxPluginStateBytes;
using essekstudio::core::MixerFxType;
using essekstudio::core::ProjectDocument;
using essekstudio::core::ProjectHistory;
using essekstudio::core::samplesToTicks;
using essekstudio::core::utilityGainMilliDbToLinear;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::externalPluginSlotIds;
using essekstudio::engine::isCompatibleVst3AudioEffect;
using essekstudio::engine::loadProject;
using essekstudio::engine::makeHostPlayHead;
using essekstudio::engine::makeMockPluginDescriptor;
using essekstudio::engine::maxMixerScratchFrames;
using essekstudio::engine::MixerEngine;
using essekstudio::engine::MockGainProcessor;
using essekstudio::engine::MockHostedProcessorFactory;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::PluginRuntimeHost;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::renderProjectOffline;
using essekstudio::engine::saveProject;
using essekstudio::engine::serializeProjectJson;

namespace {

juce::File makeProjectDirectory(const juce::String& stem)
{
    auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile(stem, ".essekstudio");
    directory.createDirectory();
    return directory;
}

struct PreparedFixture
{
    juce::File file;
    ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
};

template <typename SampleFn>
PreparedFixture makeAsset(int frames, const std::string& stem, SampleFn samples, int channels = 1)
{
    PreparedFixture fixture;
    fixture.file = essekstudio::tests::writeTempWav(stem, 48000.0, channels, frames, samples);
    auto decoded = decodeWavFile(fixture.file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = fixture.file.getFullPathName().toStdString();
    asset.originalFileName = fixture.file.getFileName().toStdString();
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = channels;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem)
{
    return makeAsset(frames, stem, [level](int, int) { return level; });
}

PatternCompileInput modeInput(const ProjectDocument& document, PlaybackMode mode)
{
    PatternCompileInput input;
    input.pattern = document.selectedPattern();
    input.milliBpm = document.tempo().milliBpm();
    input.milliPercent = document.swing().milliPercent();
    input.mode = mode;
    input.pianoRoll = document.selectedPianoRollSequence();
    return input;
}

void addClip(PreparedFixture& fixture, int frames)
{
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = samplesToTicks(static_cast<std::int64_t>(frames), 48000LL);
    fixture.document.addClip(clip);
}

EngineSnapshot compileHosted(PreparedFixture& fixture,
                             PluginRuntimeHost& hosted,
                             PlaybackMode mode = PlaybackMode::Song,
                             std::uint64_t generation = 1,
                             double sampleRate = 48000.0)
{
    auto compiled = compileSnapshot(fixture.document,
                                    fixture.prepared,
                                    sampleRate,
                                    generation,
                                    {},
                                    modeInput(fixture.document, mode),
                                    &hosted);
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

OfflineRenderBuffers mixHosted(const EngineSnapshot& snapshot,
                               PluginRuntimeHost& hosted,
                               std::int64_t start,
                               std::int64_t frames,
                               int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frames), 0.0f);
    out.right.assign(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    essekstudio::engine::SamplerEngine sampler;
    MixerEngine mixer;
    hosted.applyPending();
    std::int64_t done = 0;
    while (done < frames)
    {
        const auto count = static_cast<int>(std::min<std::int64_t>(blockSize, frames - done));
        std::fill(left.begin(), left.begin() + count, 0.0f);
        std::fill(right.begin(), right.begin() + count, 0.0f);
        float* channels[2] = { left.data(), right.data() };
        mixer.mix(snapshot, sampler, start + done, count, channels, 2, true, &hosted);
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        std::copy(right.begin(), right.begin() + count, out.right.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    return out;
}

void activateDocument(PluginRuntimeHost& hosted,
                      MockHostedProcessorFactory& factory,
                      const ProjectDocument& document,
                      double sampleRate = 48000.0)
{
    hosted.reconcile(document, factory, sampleRate, maxMixerScratchFrames);
}

std::string schema8Header(const ProjectDocument& document)
{
    const auto trackId = document.tracks().front().id.value;
    const auto projectId = document.id().value;
    const auto patternId = document.patterns().front().id().value;
    const auto sequenceId = document.pianoRollSequences().front().id().value;
    const auto mixerId = document.defaultMixerChannelId().value;
    return std::string("{ \"schemaVersion\": 8, \"id\": \"") + projectId
           + "\", \"assets\": [], \"tracks\": [{ \"id\": \"" + trackId
           + "\", \"name\": \"Audio 1\", \"clips\": [] }], \"sequencer\": { \"tempoMilliBpm\": 120000, "
             "\"swingMilliPercent\": 50000, \"selectedPatternId\": \""
           + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
           + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, "
             "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [] }, "
             "\"pianoRoll\": { \"selectedSequenceId\": \""
           + sequenceId + "\", \"sequences\": [{ \"id\": \"" + sequenceId
           + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"mixerChannelId\": \"" + mixerId
           + "\", \"rootPitch\": 60, \"notes\": [] }] }, ";
}

} // namespace

TEST_CASE("catalog rejects instrument plugins as mixer insert effects")
{
    juce::PluginDescription instrument;
    instrument.pluginFormatName = juce::VST3PluginFormat::getFormatName();
    instrument.isInstrument = true;
    REQUIRE_FALSE(isCompatibleVst3AudioEffect(instrument));

    juce::PluginDescription effect;
    effect.pluginFormatName = juce::VST3PluginFormat::getFormatName();
    effect.isInstrument = false;
    REQUIRE(isCompatibleVst3AudioEffect(effect));

    juce::PluginDescription au;
    au.pluginFormatName = "AudioUnit";
    au.isInstrument = false;
    REQUIRE_FALSE(isCompatibleVst3AudioEffect(au));
}

TEST_CASE("hosted mock gain processes in chain with built-ins")
{
    auto fixture = makeLevelAsset(8, 0.2f, "essek-5g-chain");
    addClip(fixture, 8);
    const auto insert = fixture.document.defaultMixerChannelId();
    const auto gain = fixture.document.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(gain, 6000));
    const auto descriptor = makeMockPluginDescriptor();
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    const auto vstId = fixture.document.addMixerFxSlot(insert, slot);
    REQUIRE_FALSE(vstId.empty());
    const auto clip = fixture.document.addMixerFxSlot(insert, MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(clip, 500));

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    auto rendered = mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    const float expected = hardClipThreshold(500);
    REQUIRE(rendered.left[0] == Catch::Approx(expected).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("hosted mock state survives destroy and restore")
{
    const auto descriptor = makeMockPluginDescriptor("mock-state");
    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(1.0f);
    std::string error;
    auto first = factory.create(descriptor, {}, 48000.0, maxMixerScratchFrames, error);
    REQUIRE(first != nullptr);
    auto* mock = dynamic_cast<MockGainProcessor*>(first.get());
    REQUIRE(mock != nullptr);
    mock->setGain(3.0f);
    std::vector<std::uint8_t> blob;
    REQUIRE(first->getState(blob));
    first.reset();

    auto second = factory.create(descriptor, blob, 48000.0, maxMixerScratchFrames, error);
    REQUIRE(second != nullptr);
    auto* restored = dynamic_cast<MockGainProcessor*>(second.get());
    REQUIRE(restored != nullptr);
    REQUIRE(restored->currentGain() == Catch::Approx(3.0f).margin(1.0e-6f));
}

TEST_CASE("missing plugin loads as dry identity and preserves descriptor")
{
    auto fixture = makeLevelAsset(8, 0.35f, "essek-5g-missing");
    addClip(fixture, 8);
    const auto descriptor = makeMockPluginDescriptor("missing-1");
    std::vector<std::uint8_t> blob(sizeof(float));
    float stored = 4.0f;
    std::memcpy(blob.data(), &stored, sizeof(float));
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor, blob);
    slot.bypass = false;
    const auto id = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot);
    REQUIRE_FALSE(id.empty());

    MockHostedProcessorFactory factory;
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    REQUIRE(hosted.isMissing(id));
    auto rendered = mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.35f).margin(1.0e-4f));

    auto directory = makeProjectDirectory("essek-5g-missing-save");
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), fixture.document).ok);
    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots.size() == 1);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[0].id == id);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[0].plugin.uniqueId == descriptor.uniqueId);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[0].pluginState.size() == sizeof(float));
    directory.deleteRecursively();
    fixture.file.deleteFile();
}

TEST_CASE("missing plugin recovers with exact descriptor and stored state")
{
    auto fixture = makeLevelAsset(8, 0.25f, "essek-5g-recover");
    addClip(fixture, 8);
    const auto descriptor = makeMockPluginDescriptor("recover-1");
    std::vector<std::uint8_t> blob(sizeof(float));
    float stored = 3.0f;
    std::memcpy(blob.data(), &stored, sizeof(float));
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor, blob);
    const auto id = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot);

    MockHostedProcessorFactory factory;
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    REQUIRE(hosted.isMissing(id));
    REQUIRE(hosted.controlProcessor(id) == nullptr);

    factory.setAvailable(descriptor, true);
    activateDocument(hosted, factory, fixture.document);
    REQUIRE_FALSE(hosted.isMissing(id));
    REQUIRE(hosted.controlProcessor(id) != nullptr);
    auto* mock = dynamic_cast<MockGainProcessor*>(hosted.controlProcessor(id));
    REQUIRE(mock != nullptr);
    REQUIRE(mock->currentGain() == Catch::Approx(3.0f).margin(1.0e-6f));
    auto rendered = mixHosted(compileHosted(fixture, hosted, PlaybackMode::Song, 2), hosted, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.75f).margin(1.0e-4f));
    REQUIRE(id.value == fixture.document.mixerChannels().front().fxSlots.front().id.value);
    fixture.file.deleteFile();
}

TEST_CASE("reordering hosted slot changes chain output")
{
    auto fixture = makeLevelAsset(8, 0.4f, "essek-5g-reorder");
    addClip(fixture, 8);
    const auto insert = fixture.document.defaultMixerChannelId();
    const auto clip = fixture.document.addMixerFxSlot(insert, MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(clip, 500));
    const auto descriptor = makeMockPluginDescriptor("reorder-1");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    const auto vstId = fixture.document.addMixerFxSlot(insert, slot);

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    auto* before = hosted.controlProcessor(vstId);
    auto first = mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    REQUIRE(first.left[0] == Catch::Approx(0.8f).margin(1.0e-4f));

    REQUIRE(fixture.document.moveMixerFxSlot(insert, vstId, 0));
    activateDocument(hosted, factory, fixture.document);
    REQUIRE(hosted.controlProcessor(vstId) == before);
    auto second = mixHosted(compileHosted(fixture, hosted, PlaybackMode::Song, 2), hosted, 0, 4, 8);
    REQUIRE(second.left[0] == Catch::Approx(0.5f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("hosted insert processes before master sum")
{
    auto fixture = makeLevelAsset(8, 0.25f, "essek-5g-insert-vs-master");
    const auto insert2 = fixture.document.createMixerChannel();
    essekstudio::core::AudioClip clipA;
    clipA.assetId = fixture.assetId;
    clipA.durationTicks = samplesToTicks(8LL, 48000LL);
    fixture.document.addClip(clipA);
    essekstudio::core::AudioClip clipB;
    clipB.assetId = fixture.assetId;
    clipB.durationTicks = samplesToTicks(8LL, 48000LL);
    fixture.document.addClip(clipB);
    REQUIRE(fixture.document.setAudioClipMixerChannel(fixture.document.tracks().front().clips[1].id, insert2));

    const auto descriptor = makeMockPluginDescriptor("insert-only");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    REQUIRE_FALSE(fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot).empty());

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    auto rendered = mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.75f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("hosted master processes the summed bus once")
{
    auto fixture = makeLevelAsset(8, 0.25f, "essek-5g-master-vst");
    const auto insert2 = fixture.document.createMixerChannel();
    essekstudio::core::AudioClip clipA;
    clipA.assetId = fixture.assetId;
    clipA.durationTicks = samplesToTicks(8LL, 48000LL);
    fixture.document.addClip(clipA);
    essekstudio::core::AudioClip clipB;
    clipB.assetId = fixture.assetId;
    clipB.durationTicks = samplesToTicks(8LL, 48000LL);
    fixture.document.addClip(clipB);
    REQUIRE(fixture.document.setAudioClipMixerChannel(fixture.document.tracks().front().clips[1].id, insert2));

    const auto descriptor = makeMockPluginDescriptor("master-only");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    REQUIRE_FALSE(fixture.document.addMasterFxSlot(slot).empty());

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    auto rendered = mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(1.0f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("hosted bypass skips processBlock and freezes state")
{
    auto fixture = makeLevelAsset(8, 0.4f, "essek-5g-bypass");
    addClip(fixture, 8);
    const auto descriptor = makeMockPluginDescriptor("bypass-1");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    const auto id = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot);

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    auto* mock = dynamic_cast<MockGainProcessor*>(hosted.controlProcessor(id));
    REQUIRE(mock != nullptr);
    mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    const auto calls = mock->processCallCount();
    REQUIRE(calls > 0);
    mock->setGain(4.0f);

    REQUIRE(fixture.document.setMixerFxBypass(fixture.document.defaultMixerChannelId(), id, true));
    auto dry = mixHosted(compileHosted(fixture, hosted, PlaybackMode::Song, 2), hosted, 0, 4, 8);
    REQUIRE(dry.left[0] == Catch::Approx(0.4f).margin(1.0e-4f));
    REQUIRE(mock->processCallCount() == calls);
    REQUIRE(mock->currentGain() == Catch::Approx(4.0f).margin(1.0e-6f));

    REQUIRE(fixture.document.setMixerFxBypass(fixture.document.defaultMixerChannelId(), id, false));
    auto wet = mixHosted(compileHosted(fixture, hosted, PlaybackMode::Song, 3), hosted, 0, 4, 8);
    REQUIRE(wet.left[0] == Catch::Approx(1.6f).margin(1.0e-4f));
    REQUIRE(mock->processCallCount() > calls);
    fixture.file.deleteFile();
}

TEST_CASE("plugin destructor does not run on simulated audio thread")
{
    const auto descriptor = makeMockPluginDescriptor("dtor-1");
    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    std::string error;
    auto processor = factory.create(descriptor, {}, 48000.0, maxMixerScratchFrames, error);
    REQUIRE(processor != nullptr);
    auto probe = factory.probe;
    essekstudio::core::EntityId id;
    id.value = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    PluginRuntimeHost hosted;
    REQUIRE(hosted.activate(id, std::move(processor), false) >= 0);

    std::thread::id audioId;
    std::thread audio([&]
    {
        audioId = std::this_thread::get_id();
        hosted.setAudioThreadId(audioId);
        hosted.applyPending();
    });
    audio.join();
    hosted.deactivate(id);
    std::thread audio2([&]
    {
        hosted.setAudioThreadId(std::this_thread::get_id());
        hosted.applyPending();
    });
    audio2.join();
    REQUIRE_FALSE(probe->destroyed.load());
    hosted.drainRetired();
    REQUIRE(probe->destroyed.load());
    REQUIRE(probe->destructorThread.load() == std::this_thread::get_id());
    REQUIRE(probe->destructorThread.load() != audioId);
    REQUIRE_FALSE(hosted.destructorRanOnAudioThread());
}

TEST_CASE("undo redo add and remove restores slot identity and audio")
{
    auto fixture = makeLevelAsset(8, 0.2f, "essek-5g-undo");
    addClip(fixture, 8);
    const auto descriptor = makeMockPluginDescriptor("undo-1");
    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    ProjectHistory history;
    PluginRuntimeHost hosted;

    essekstudio::core::EntityId id;
    REQUIRE(history.perform(fixture.document, "Add VST3 Effect", [&]
    {
        auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
        id = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot);
        return !id.empty();
    }));
    activateDocument(hosted, factory, fixture.document);
    auto wet = mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    REQUIRE(wet.left[0] == Catch::Approx(0.4f).margin(1.0e-4f));

    REQUIRE(history.undo(fixture.document));
    activateDocument(hosted, factory, fixture.document);
    auto dry = mixHosted(compileHosted(fixture, hosted, PlaybackMode::Song, 2), hosted, 0, 4, 8);
    REQUIRE(dry.left[0] == Catch::Approx(0.2f).margin(1.0e-4f));
    REQUIRE(fixture.document.mixerChannels().front().fxSlots.empty());

    REQUIRE(history.redo(fixture.document));
    activateDocument(hosted, factory, fixture.document);
    REQUIRE(fixture.document.mixerChannels().front().fxSlots.front().id == id);
    auto again = mixHosted(compileHosted(fixture, hosted, PlaybackMode::Song, 3), hosted, 0, 4, 8);
    REQUIRE(again.left[0] == Catch::Approx(0.4f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("save captures current hosted state not instantiation defaults")
{
    auto fixture = makeLevelAsset(8, 0.2f, "essek-5g-current-state");
    addClip(fixture, 8);
    const auto descriptor = makeMockPluginDescriptor("current-state");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    const auto id = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot);

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    auto* mock = dynamic_cast<MockGainProcessor*>(hosted.controlProcessor(id));
    REQUIRE(mock != nullptr);
    mock->setGain(3.0f);

    std::string error;
    std::unordered_map<std::string, std::vector<std::uint8_t>> captured;
    REQUIRE(hosted.captureAll(externalPluginSlotIds(fixture.document), captured, error));
    REQUIRE(fixture.document.setMixerFxPluginState(id, captured[id.value]));

    auto directory = makeProjectDirectory("essek-5g-current-state");
    REQUIRE(saveProject(directory.getFullPathName().toStdString(), fixture.document).ok);
    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots.front().pluginState.size() == sizeof(float));
    float restored = 0.0f;
    std::memcpy(&restored, loaded.document.mixerChannels().front().fxSlots.front().pluginState.data(), sizeof(float));
    REQUIRE(restored == Catch::Approx(3.0f).margin(1.0e-6f));

    PluginRuntimeHost reloaded;
    activateDocument(reloaded, factory, loaded.document);
    PreparedFixture reloadedFixture;
    reloadedFixture.document = loaded.document;
    reloadedFixture.prepared = fixture.prepared;
    reloadedFixture.assetId = fixture.assetId;
    auto rendered = mixHosted(compileHosted(reloadedFixture, reloaded), reloaded, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.6f).margin(1.0e-4f));
    directory.deleteRecursively();
    fixture.file.deleteFile();
}

TEST_CASE("failed plugin state capture does not mark project saved")
{
    const auto descriptor = makeMockPluginDescriptor("fail-capture");
    ProjectDocument document;
    ProjectHistory history;
    essekstudio::core::EntityId id;
    REQUIRE(history.perform(document, "Add VST3 Effect", [&]
    {
        auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
        id = document.addMixerFxSlot(document.defaultMixerChannelId(), slot);
        return !id.empty();
    }));
    REQUIRE(history.isDirty());

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setCaptureFails(true);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, document);
    std::string error;
    std::unordered_map<std::string, std::vector<std::uint8_t>> captured;
    REQUIRE_FALSE(hosted.captureAll(externalPluginSlotIds(document), captured, error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(captured.empty());
    REQUIRE(document.findMixerFxSlot(id)->pluginState.empty());
    REQUIRE(history.isDirty());
}

TEST_CASE("realtime mixer and offline renderer match for hosted plugins")
{
    auto fixture = makeLevelAsset(32, 0.2f, "essek-5g-rt-off");
    addClip(fixture, 32);
    const auto descriptor = makeMockPluginDescriptor("rt-off");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    REQUIRE_FALSE(fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot).empty());

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    auto realtime = mixHosted(compileHosted(fixture, hosted), hosted, 0, 16, 7);

    OfflineRenderBuffers offline;
    OfflineRenderConfig config;
    config.endTicks = samplesToTicks(16, 48000LL);
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::Song;
    config.milliBpm = fixture.document.tempo().milliBpm();
    const auto result = renderProjectOffline(fixture.document, fixture.prepared, config, offline, nullptr, {}, &factory);
    REQUIRE(result.ok);
    REQUIRE(offline.left[0] == Catch::Approx(realtime.left[0]).margin(1.0e-6f));
    REQUIRE(offline.left[8] == Catch::Approx(realtime.left[8]).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("hosted playhead is consistent realtime and offline")
{
    auto fixture = makeLevelAsset(8, 0.2f, "essek-5g-playhead");
    addClip(fixture, 8);
    const auto descriptor = makeMockPluginDescriptor("playhead-1");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    const auto id = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot);
    REQUIRE(fixture.document.setMilliBpm(120000));

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    mixHosted(compileHosted(fixture, hosted), hosted, 48000, 4, 4);
    auto* mock = dynamic_cast<MockGainProcessor*>(hosted.controlProcessor(id));
    REQUIRE(mock != nullptr);
    const auto expected = makeHostPlayHead(true, 48000, 48000.0, 120000);
    REQUIRE(mock->lastPlayHead().playing);
    REQUIRE(mock->lastPlayHead().samplePosition == expected.samplePosition);
    REQUIRE(mock->lastPlayHead().bpm == Catch::Approx(expected.bpm).margin(1.0e-9));
    REQUIRE(mock->lastPlayHead().ppqPosition == Catch::Approx(expected.ppqPosition).margin(1.0e-9));
    REQUIRE(mock->lastPlayHead().timeSigNumerator == 4);

    OfflineRenderBuffers offline;
    OfflineRenderConfig config;
    config.startTicks = samplesToTicks(48000, 48000LL);
    config.endTicks = samplesToTicks(48004, 48000LL);
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::Song;
    config.milliBpm = 120000;
    REQUIRE(renderProjectOffline(fixture.document, fixture.prepared, config, offline, nullptr, {}, &factory).ok);
    fixture.file.deleteFile();
}

TEST_CASE("sample rate change reprepares hosted processor without concurrent process")
{
    const auto descriptor = makeMockPluginDescriptor("rate-1");
    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    std::string error;
    auto processor = factory.create(descriptor, {}, 48000.0, maxMixerScratchFrames, error);
    auto* mock = dynamic_cast<MockGainProcessor*>(processor.get());
    REQUIRE(mock != nullptr);
    essekstudio::core::EntityId id;
    id.value = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    PluginRuntimeHost hosted;
    hosted.activate(id, std::move(processor), false);
    hosted.applyPending();
    hosted.reprepareAll(44100.0, maxMixerScratchFrames);
    REQUIRE(mock->preparedSampleRate() == Catch::Approx(44100.0).margin(0.01));
    REQUIRE_FALSE(mock->processDuringPrepare());
}

TEST_CASE("plugin latency is reported and not compensated")
{
    auto fixture = makeLevelAsset(8, 0.3f, "essek-5g-latency");
    addClip(fixture, 8);
    const auto descriptor = makeMockPluginDescriptor("latency-1");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    const auto id = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot);

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(1.0f);
    factory.setLatency(64);
    PluginRuntimeHost hosted;
    activateDocument(hosted, factory, fixture.document);
    REQUIRE(hosted.latencySamples(id) == 64);
    auto rendered = mixHosted(compileHosted(fixture, hosted), hosted, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.3f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("external plugin slots count toward the eight slot limit")
{
    ProjectDocument document;
    const auto insert = document.defaultMixerChannelId();
    const auto descriptor = makeMockPluginDescriptor("limit-1");
    REQUIRE_FALSE(document.addMixerFxSlot(insert, MixerFxType::UtilityGain).empty());
    REQUIRE_FALSE(document.addMixerFxSlot(insert, MixerFxType::HardClip).empty());
    for (int i = 0; i < 6; ++i)
    {
        auto slot = essekstudio::core::makeExternalPluginFxSlot(makeMockPluginDescriptor("limit-" + std::to_string(i)));
        REQUIRE_FALSE(document.addMixerFxSlot(insert, slot).empty());
    }
    auto extra = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    REQUIRE(document.addMixerFxSlot(insert, extra).empty());
    REQUIRE(static_cast<int>(document.mixerChannels().front().fxSlots.size()) == maxMixerFxSlots);
}

TEST_CASE("schema 8 fx loads without vst slots and save writes schema 10")
{
    ProjectDocument seed;
    const auto insert = seed.defaultMixerChannelId();
    const auto gain = seed.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    REQUIRE(seed.setUtilityGainMilliDb(gain, 1000));
    const auto json = serializeProjectJson(seed);
    auto forced8 = juce::String::fromUTF8(json.c_str()).replace("\"schemaVersion\": 10", "\"schemaVersion\": 8");
    auto directory = makeProjectDirectory("essek-5g-schema8");
    REQUIRE(directory.getChildFile("project.json").replaceWithText(forced8));
    const auto original = directory.getChildFile("project.json").loadFileAsString();

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots.size() == 1);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[0].type == MixerFxType::UtilityGain);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[0].plugin.uniqueId.empty());
    REQUIRE(directory.getChildFile("project.json").loadFileAsString() == original);

    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    const auto saved = directory.getChildFile("project.json").loadFileAsString();
    REQUIRE(saved.contains("\"schemaVersion\": 10"));
    REQUIRE_FALSE(saved.contains("\"externalPlugin\""));
    directory.deleteRecursively();
}

TEST_CASE("malformed schema 9 external plugin slots are rejected")
{
    ProjectDocument document;
    const auto header = schema8Header(document).replace(0, std::string("{ \"schemaVersion\": 8").size(),
                                                        "{ \"schemaVersion\": 9");
    const auto mixerId = document.defaultMixerChannelId().value;
    const auto channelJson = std::string("\"channels\": [{ \"id\": \"") + mixerId
                             + "\", \"name\": \"Insert 1\", \"volumeMilliDb\": 0, \"pan\": 0, "
                               "\"mute\": false, \"solo\": false, \"fxSlots\": ";

    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"externalPlugin\", "
                                          "\"bypass\": false, \"parameters\": { \"format\": \"AU\", \"name\": \"X\", "
                                          "\"manufacturer\": \"Y\", \"uniqueId\": \"1\", \"fileOrIdentifier\": \"z\" } }] } } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"externalPlugin\", "
                                          "\"bypass\": false, \"parameters\": { \"format\": \"VST3\", \"name\": \"X\", "
                                          "\"manufacturer\": \"Y\", \"uniqueId\": \"\", \"fileOrIdentifier\": \"z\" } }] } } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"externalPlugin\", "
                                          "\"bypass\": false, \"parameters\": { \"format\": \"VST3\", \"name\": \"X\", "
                                          "\"manufacturer\": \"Y\", \"uniqueId\": \"1\", \"fileOrIdentifier\": \"z\", "
                                          "\"state\": \"%%%\" } }] } } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"externalPlugin\", "
                                          "\"bypass\": false, \"parameters\": { \"format\": \"VST3\", \"name\": \"X\", "
                                          "\"manufacturer\": \"Y\", \"uniqueId\": \"1\", \"fileOrIdentifier\": \"z\", "
                                          "\"state\": \""
                                        + std::string(maxPluginStateBytes * 2u + 8u, 'A') + "\" } }] } } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"externalPlugin\", "
                                          "\"bypass\": false, \"parameters\": { \"format\": \"VST3\", \"name\": \"X\", "
                                          "\"manufacturer\": \"Y\", \"uniqueId\": \"1\", \"fileOrIdentifier\": \"z\" } }, "
                                          "{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"utilityGain\", "
                                          "\"bypass\": false, \"parameters\": { \"gainMilliDb\": 0 } }] } } }",
                                    {})
                      .ok);

    std::string nine = "[";
    for (int i = 0; i < 9; ++i)
    {
        if (i > 0)
            nine += ", ";
        nine += "{ \"id\": \"" + std::string(31, 'a') + std::to_string(i)
                + "\", \"type\": \"utilityGain\", \"bypass\": false, \"parameters\": { \"gainMilliDb\": 0 } }";
    }
    nine += "]";
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                            "\"fxSlots\": [] }, "
                                       + channelJson + nine + " } } }",
                                   {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": 10, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);
}

TEST_CASE("schema 9 missing plugin is valid project state")
{
    ProjectDocument document;
    const auto descriptor = makeMockPluginDescriptor("absent-ok");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor, std::vector<std::uint8_t>(4, 1));
    REQUIRE_FALSE(document.addMixerFxSlot(document.defaultMixerChannelId(), slot).empty());
    const auto json = serializeProjectJson(document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(json.find("\"externalPlugin\"") != std::string::npos);
    const auto loaded = parseProjectJson(json, {});
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots.front().plugin.uniqueId == descriptor.uniqueId);
}

TEST_CASE("wav export includes hosted plugin processing")
{
    auto fixture = makeLevelAsset(16, 0.2f, "essek-5g-wav");
    addClip(fixture, 16);
    const auto descriptor = makeMockPluginDescriptor("wav-1");
    auto slot = essekstudio::core::makeExternalPluginFxSlot(descriptor);
    REQUIRE_FALSE(fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(), slot).empty());

    MockHostedProcessorFactory factory;
    factory.setAvailable(descriptor, true);
    factory.setDefaultGain(2.0f);

    auto directory = makeProjectDirectory("essek-5g-wav");
    auto wav = directory.getChildFile("out.wav");
    OfflineRenderConfig config;
    config.endTicks = samplesToTicks(8, 48000LL);
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::Song;
    config.milliBpm = fixture.document.tempo().milliBpm();
    const auto exported = exportOfflineWav(fixture.document,
                                           directory.getFullPathName().toStdString(),
                                           config,
                                           wav.getFullPathName().toStdString(),
                                           nullptr,
                                           {},
                                           essekstudio::engine::OfflineExportFault::none,
                                           &factory);
    REQUIRE(exported.ok);
    auto decoded = decodeWavFile(wav.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    REQUIRE(decoded.asset.planar.front() == Catch::Approx(0.4f).margin(1.0e-3f));
    directory.deleteRecursively();
    fixture.file.deleteFile();
}

TEST_CASE("name-only descriptors do not match")
{
    const auto left = makeMockPluginDescriptor("id-a", "Compressor");
    auto right = makeMockPluginDescriptor("id-b", "Compressor");
    REQUIRE_FALSE(essekstudio::core::pluginDescriptorsMatch(left, right));
    right.uniqueId = left.uniqueId;
    right.identifierString = left.identifierString;
    right.fileOrIdentifier = left.fileOrIdentifier;
    REQUIRE(essekstudio::core::pluginDescriptorsMatch(left, right));
}

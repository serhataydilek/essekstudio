#include "WavTestSupport.h"

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/ProjectHistory.h>
#include <essekstudio/engine/DevicePreferences.h>
#include <essekstudio/engine/LiveMidi.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/PianoRollPlayback.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#include <malloc.h>
#endif

using essekstudio::core::makeEntityId;
using essekstudio::core::MixerFxType;
using essekstudio::core::ProjectDocument;
using essekstudio::core::ProjectHistory;
using essekstudio::core::stepVelocityToGain;
using essekstudio::core::utilityGainMilliDbToLinear;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::LiveMidiEvent;
using essekstudio::engine::LiveMidiInputController;
using essekstudio::engine::LiveMidiKind;
using essekstudio::engine::LiveMidiQueue;
using essekstudio::engine::liveMidiQueueCapacity;
using essekstudio::engine::MixerEngine;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::phaseIncrementForSemitones;
using essekstudio::engine::phaseOneQ32;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerCompileInput;
using essekstudio::engine::SamplerEngine;
using essekstudio::engine::SamplerTriggerSpec;
using essekstudio::engine::serializeProjectJson;
using essekstudio::engine::tryMakeLiveMidiEvent;

namespace {

struct PreparedFixture
{
    juce::File file;
    ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
    int frames {0};
};

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem)
{
    PreparedFixture fixture;
    fixture.frames = frames;
    fixture.file = essekstudio::tests::writeTempWav(stem, 48000.0, 1, frames,
        [level](int, int) { return level; });
    auto decoded = decodeWavFile(fixture.file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = fixture.file.getFullPathName().toStdString();
    asset.originalFileName = fixture.file.getFileName().toStdString();
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

PreparedFixture makeRampAsset(int frames, const std::string& stem)
{
    PreparedFixture fixture;
    fixture.frames = frames;
    fixture.file = essekstudio::tests::writeTempWav(stem, 48000.0, 1, frames,
        [](int, int frame) { return static_cast<float>(frame + 1) / 100.0f; });
    auto decoded = decodeWavFile(fixture.file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    fixture.document.addAsset(asset);
    fixture.assetId = asset.id;
    fixture.prepared.emplace(asset.id.value, decoded.asset);
    return fixture;
}

void assignLiveInstrument(PreparedFixture& fixture, int root = 60)
{
    auto* sequence = fixture.document.selectedPianoRollSequence();
    REQUIRE(sequence != nullptr);
    sequence->setAssetId(fixture.assetId);
    REQUIRE(sequence->setRootPitch(root));
}

PatternCompileInput liveInput(const ProjectDocument& document, PlaybackMode mode = PlaybackMode::PianoRoll)
{
    PatternCompileInput input;
    input.pattern = document.selectedPattern();
    input.milliBpm = document.tempo().milliBpm();
    input.milliPercent = document.swing().milliPercent();
    input.mode = mode;
    input.pianoRoll = document.selectedPianoRollSequence();
    return input;
}

EngineSnapshot compileLive(PreparedFixture& fixture,
                           PlaybackMode mode = PlaybackMode::PianoRoll,
                           std::uint64_t generation = 1,
                           const SamplerCompileInput& sampler = {})
{
    SamplerCompileInput input = sampler;
    for (const auto& asset : fixture.document.assets())
    {
        bool listed = false;
        for (const auto& id : input.sourceAssetIds)
        {
            if (id.value == asset.id.value)
            {
                listed = true;
                break;
            }
        }
        if (!listed)
            input.sourceAssetIds.push_back(asset.id);
    }
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, generation, input,
                                      liveInput(fixture.document, mode));
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

void mixLive(const EngineSnapshot& snapshot,
             SamplerEngine& sampler,
             std::int64_t blockStart,
             int sampleCount,
             float* left,
             float* right,
             bool playing = true)
{
    std::fill(left, left + sampleCount, 0.0f);
    std::fill(right, right + sampleCount, 0.0f);
    float* channels[2] = { left, right };
    sampler.mix(snapshot, blockStart, sampleCount, channels, 2, nullptr, playing);
}

void mixMixer(const EngineSnapshot& snapshot,
              SamplerEngine& sampler,
              MixerEngine& mixer,
              std::int64_t blockStart,
              int sampleCount,
              float* left,
              float* right,
              bool playing = true)
{
    std::fill(left, left + sampleCount, 0.0f);
    std::fill(right, right + sampleCount, 0.0f);
    float* channels[2] = { left, right };
    mixer.mix(snapshot, sampler, blockStart, sampleCount, channels, 2, playing);
}

LiveMidiEvent noteOn(std::uint8_t channel, std::uint8_t pitch, std::uint8_t velocity)
{
    LiveMidiEvent event;
    event.kind = LiveMidiKind::NoteOn;
    event.channel = channel;
    event.pitch = pitch;
    event.velocity = velocity;
    return event;
}

LiveMidiEvent noteOff(std::uint8_t channel, std::uint8_t pitch)
{
    LiveMidiEvent event;
    event.kind = LiveMidiKind::NoteOff;
    event.channel = channel;
    event.pitch = pitch;
    return event;
}

#ifdef _MSC_VER
std::size_t crtHeapUsedBytes()
{
    _HEAPINFO info {};
    info._pentry = nullptr;
    std::size_t used = 0;
    int status = _HEAPOK;
    while ((status = _heapwalk(&info)) == _HEAPOK)
    {
        if (info._useflag == _USEDENTRY)
            used += info._size;
    }
    return status == _HEAPEND ? used : static_cast<std::size_t>(-1);
}
#endif

} // namespace

TEST_CASE("live midi queue is bounded fifo and panics on overflow")
{
    LiveMidiQueue queue;
    REQUIRE(LiveMidiQueue::isLockFree());
    REQUIRE(queue.capacity() == 1024);

    LiveMidiEvent first = noteOn(1, 60, 127);
    REQUIRE(queue.push(first));
    LiveMidiEvent second = noteOn(1, 64, 64);
    REQUIRE(queue.push(second));
    REQUIRE(queue.size() == 2);

    LiveMidiEvent popped;
    REQUIRE(queue.pop(popped));
    REQUIRE(popped.kind == LiveMidiKind::NoteOn);
    REQUIRE(popped.pitch == 60);
    REQUIRE(popped.sequenceNumber == 1);
    REQUIRE(queue.pop(popped));
    REQUIRE(popped.pitch == 64);
    REQUIRE(popped.sequenceNumber == 2);
    REQUIRE_FALSE(queue.pop(popped));

    for (std::uint32_t i = 0; i < liveMidiQueueCapacity; ++i)
        REQUIRE(queue.push(noteOn(1, 60, 127)));
    REQUIRE_FALSE(queue.push(noteOn(1, 61, 127)));
    REQUIRE(queue.panicPending());
    REQUIRE(queue.size() == liveMidiQueueCapacity);
    REQUIRE(queue.consumePanic());
    queue.drain();
    REQUIRE(queue.size() == 0);
    REQUIRE_FALSE(queue.panicPending());
}

TEST_CASE("note-on velocity zero becomes note-off and cc is ignored")
{
    LiveMidiEvent event;
    REQUIRE(tryMakeLiveMidiEvent(juce::MidiMessage::noteOn(1, 60, juce::uint8(127)), event));
    REQUIRE(event.kind == LiveMidiKind::NoteOn);
    REQUIRE(event.channel == 1);
    REQUIRE(event.pitch == 60);
    REQUIRE(event.velocity == 127);

    REQUIRE(tryMakeLiveMidiEvent(juce::MidiMessage::noteOn(2, 67, juce::uint8(0)), event));
    REQUIRE(event.kind == LiveMidiKind::NoteOff);
    REQUIRE(event.channel == 2);
    REQUIRE(event.pitch == 67);
    REQUIRE(event.velocity == 0);

    REQUIRE(tryMakeLiveMidiEvent(juce::MidiMessage::noteOff(3, 48), event));
    REQUIRE(event.kind == LiveMidiKind::NoteOff);
    REQUIRE(event.channel == 3);

    REQUIRE_FALSE(tryMakeLiveMidiEvent(juce::MidiMessage::controllerEvent(1, 1, 64), event));
    REQUIRE_FALSE(tryMakeLiveMidiEvent(juce::MidiMessage::pitchWheel(1, 8192), event));
    REQUIRE_FALSE(tryMakeLiveMidiEvent(juce::MidiMessage::channelPressureChange(1, 40), event));
    REQUIRE_FALSE(tryMakeLiveMidiEvent(juce::MidiMessage::programChange(1, 12), event));
}

TEST_CASE("live midi note on starts at next block boundary with unity pitch and gain")
{
    auto fixture = makeLevelAsset(32, 0.5f, "essek-5f-on");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    REQUIRE(snapshot.liveMidi.playable);
    REQUIRE(snapshot.liveMidi.phaseIncrementQ32[60] == phaseOneQ32);
    REQUIRE(snapshot.liveMidi.velocityGain[127] == Catch::Approx(1.0f));

    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixLive(snapshot, sampler, 0, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.5f).margin(1.0e-4f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);
    fixture.file.deleteFile();
}

TEST_CASE("live midi note off hard-gates at the next block")
{
    auto fixture = makeLevelAsset(64, 0.4f, "essek-5f-off");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.4f).margin(1.0e-4f));

    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    mixLive(snapshot, sampler, 4, 4, left.data(), right.data());
    for (float sample : left)
        REQUIRE(sample == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("live midi velocity uses existing velocity / 127 gain")
{
    auto fixture = makeLevelAsset(8, 1.0f, "essek-5f-vel");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    for (int velocity : {1, 64, 127})
    {
        REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, static_cast<std::uint8_t>(velocity))));
        std::vector<float> left(2, 0.0f);
        std::vector<float> right(2, 0.0f);
        mixLive(snapshot, sampler, 0, 2, left.data(), right.data(), false);
        REQUIRE(left[0] == Catch::Approx(stepVelocityToGain(velocity)).margin(1.0e-4f));
        sampler.requestLiveMidiPanic();
        mixLive(snapshot, sampler, 2, 2, left.data(), right.data(), false);
        sampler.reset();
    }
    fixture.file.deleteFile();
}

TEST_CASE("live midi pitch table matches existing pitched sampler increments")
{
    auto fixture = makeLevelAsset(16, 0.2f, "essek-5f-pitch");
    assignLiveInstrument(fixture, 60);
    const auto snapshot = compileLive(fixture);
    for (int pitch : {48, 60, 67, 72})
    {
        std::uint64_t expected = 0;
        REQUIRE(phaseIncrementForSemitones(pitch - 60, expected));
        REQUIRE(snapshot.liveMidi.phaseIncrementQ32[pitch] == expected);
    }
    REQUIRE(snapshot.liveMidi.phaseIncrementQ32[60] == phaseOneQ32);
    fixture.file.deleteFile();
}

TEST_CASE("live midi note-on velocity zero does not start a voice")
{
    auto fixture = makeLevelAsset(16, 0.5f, "essek-5f-vel0");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidiMessage(juce::MidiMessage::noteOn(1, 60, juce::uint8(0))));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("same-pitch live midi release is fifo by arrival token")
{
    auto fixture = makeLevelAsset(64, 0.25f, "essek-5f-fifo");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.5f).margin(1.0e-4f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 2);

    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    mixLive(snapshot, sampler, 4, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.25f).margin(1.0e-4f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);

    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    mixLive(snapshot, sampler, 8, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("live midi note-off is isolated by midi channel")
{
    auto fixture = makeLevelAsset(32, 0.3f, "essek-5f-ch");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    REQUIRE(sampler.pushLiveMidi(noteOn(2, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 2);

    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    mixLive(snapshot, sampler, 4, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.3f).margin(1.0e-4f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);

    REQUIRE(sampler.pushLiveMidi(noteOff(2, 60)));
    mixLive(snapshot, sampler, 8, 4, left.data(), right.data());
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("short live midi source ends naturally and later note-off is a no-op")
{
    auto fixture = makeLevelAsset(4, 0.6f, "essek-5f-end");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixLive(snapshot, sampler, 0, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.6f).margin(1.0e-4f));
    REQUIRE(left[4] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);

    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    mixLive(snapshot, sampler, 8, 4, left.data(), right.data());
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("stolen live midi note-off does not stop the replacement voice")
{
    auto fixture = makeRampAsset(128, "essek-5f-steal");
    assignLiveInstrument(fixture);
    SamplerCompileInput samplerInput;
    samplerInput.sourceAssetIds.push_back(fixture.assetId);
    for (int i = 0; i < 32; ++i)
        samplerInput.triggers.push_back(SamplerTriggerSpec {fixture.assetId, 8});
    const auto snapshot = compileLive(fixture, PlaybackMode::Pattern, 1, samplerInput);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixLive(snapshot, sampler, 0, 8, left.data(), right.data(), true);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);

    mixLive(snapshot, sampler, 8, 8, left.data(), right.data(), true);
    REQUIRE(sampler.activeVoiceCount() == 32);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    const float afterSteal = left[0];
    REQUIRE(afterSteal != Catch::Approx(0.0f).margin(1.0e-6f));

    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    mixLive(snapshot, sampler, 16, 8, left.data(), right.data(), true);
    REQUIRE(left[0] != Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    REQUIRE(sampler.activeVoiceCount() == 32);
    fixture.file.deleteFile();
}

TEST_CASE("missing live midi source produces no voice and no project mutation")
{
    auto fixture = makeLevelAsset(8, 0.5f, "essek-5f-miss");
    const auto snapshot = compileLive(fixture);
    REQUIRE_FALSE(snapshot.liveMidi.playable);
    SamplerEngine sampler;
    ProjectHistory history;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    REQUIRE_FALSE(history.canUndo());
    REQUIRE_FALSE(history.isDirty());
    fixture.file.deleteFile();
}

TEST_CASE("held live midi voice keeps captured root while future notes use the new root")
{
    auto fixture = makeRampAsset(256, "essek-5f-root");
    assignLiveInstrument(fixture, 60);
    auto first = compileLive(fixture, PlaybackMode::PianoRoll, 1);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 72, 127)));
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixLive(first, sampler, 0, 8, left.data(), right.data(), false);
    const float continuingExpected = left[7];
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);

    REQUIRE(fixture.document.selectedPianoRollSequence()->setRootPitch(48));
    auto second = compileLive(fixture, PlaybackMode::PianoRoll, 2);
    REQUIRE(second.liveMidi.phaseIncrementQ32[72] != first.liveMidi.phaseIncrementQ32[72]);
    mixLive(second, sampler, 8, 8, left.data(), right.data(), false);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);
    REQUIRE(left[0] != Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(left[0] != Catch::Approx(continuingExpected).margin(1.0e-6f));

    sampler.requestLiveMidiPanic();
    mixLive(second, sampler, 16, 4, left.data(), right.data(), false);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 72, 127)));
    mixLive(second, sampler, 20, 8, left.data(), right.data(), false);
    REQUIRE(left[7] != Catch::Approx(continuingExpected).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("held live midi voice keeps captured source while future notes use the new source")
{
    auto fixtureA = makeLevelAsset(64, 0.2f, "essek-5f-src-a");
    auto fixtureB = makeLevelAsset(64, 0.8f, "essek-5f-src-b");
    fixtureA.document.addAsset(*fixtureB.document.findAsset(fixtureB.assetId));
    fixtureA.prepared.emplace(fixtureB.assetId.value, fixtureB.prepared.at(fixtureB.assetId.value));
    assignLiveInstrument(fixtureA);
    auto first = compileLive(fixtureA, PlaybackMode::PianoRoll, 1);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(first, sampler, 0, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.2f).margin(1.0e-4f));

    fixtureA.document.selectedPianoRollSequence()->setAssetId(fixtureB.assetId);
    auto second = compileLive(fixtureA, PlaybackMode::PianoRoll, 2);
    mixLive(second, sampler, 4, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.2f).margin(1.0e-4f));

    sampler.requestLiveMidiPanic();
    mixLive(second, sampler, 8, 4, left.data(), right.data(), false);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    mixLive(second, sampler, 12, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.8f).margin(1.0e-4f));
    fixtureA.file.deleteFile();
    fixtureB.file.deleteFile();
}

TEST_CASE("held live midi voice keeps captured mixer route")
{
    auto fixture = makeLevelAsset(64, 0.5f, "essek-5f-route");
    assignLiveInstrument(fixture);
    const auto insertA = fixture.document.defaultMixerChannelId();
    const auto insertB = fixture.document.createMixerChannel();
    const auto gainA = fixture.document.addMixerFxSlot(insertA, MixerFxType::UtilityGain);
    const auto gainB = fixture.document.addMixerFxSlot(insertB, MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(gainA, 0));
    REQUIRE(fixture.document.setUtilityGainMilliDb(gainB, 6000));
    REQUIRE(fixture.document.setPianoRollSequenceMixerChannel(fixture.document.selectedPianoRollSequenceId(), insertA));

    MixerEngine mixer;
    SamplerEngine sampler;
    auto first = compileLive(fixture, PlaybackMode::PianoRoll, 1);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixMixer(first, sampler, mixer, 0, 4, left.data(), right.data(), false);
    const float captured = left[0];
    REQUIRE(captured == Catch::Approx(0.5f).margin(1.0e-3f));

    REQUIRE(fixture.document.setPianoRollSequenceMixerChannel(fixture.document.selectedPianoRollSequenceId(), insertB));
    auto second = compileLive(fixture, PlaybackMode::PianoRoll, 2);
    mixMixer(second, sampler, mixer, 4, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(captured).margin(1.0e-3f));

    sampler.requestLiveMidiPanic();
    mixMixer(second, sampler, mixer, 8, 4, left.data(), right.data(), false);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    mixMixer(second, sampler, mixer, 12, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.5f * utilityGainMilliDbToLinear(6000)).margin(1.0e-3f));
    fixture.file.deleteFile();
}

TEST_CASE("selecting another piano roll sequence affects future live notes only")
{
    auto fixtureA = makeLevelAsset(64, 0.15f, "essek-5f-seq-a");
    auto fixtureB = makeLevelAsset(64, 0.9f, "essek-5f-seq-b");
    fixtureA.document.addAsset(*fixtureB.document.findAsset(fixtureB.assetId));
    fixtureA.prepared.emplace(fixtureB.assetId.value, fixtureB.prepared.at(fixtureB.assetId.value));
    assignLiveInstrument(fixtureA);
    const auto aId = fixtureA.document.selectedPianoRollSequenceId();
    const auto bId = fixtureA.document.createPianoRollSequence();
    auto* sequenceB = fixtureA.document.findPianoRollSequence(bId);
    REQUIRE(sequenceB != nullptr);
    sequenceB->setAssetId(fixtureB.assetId);
    REQUIRE(sequenceB->setRootPitch(60));
    REQUIRE(fixtureA.document.selectPianoRollSequence(aId));

    auto first = compileLive(fixtureA, PlaybackMode::PianoRoll, 1);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(first, sampler, 0, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.15f).margin(1.0e-4f));

    REQUIRE(fixtureA.document.selectPianoRollSequence(bId));
    auto second = compileLive(fixtureA, PlaybackMode::PianoRoll, 2);
    mixLive(second, sampler, 4, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.15f).margin(1.0e-4f));

    sampler.requestLiveMidiPanic();
    mixLive(second, sampler, 8, 4, left.data(), right.data(), false);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    mixLive(second, sampler, 12, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.9f).margin(1.0e-4f));
    fixtureA.file.deleteFile();
    fixtureB.file.deleteFile();
}

TEST_CASE("live midi passes through insert fx pan mute and master")
{
    auto fixture = makeLevelAsset(32, 0.4f, "essek-5f-fx");
    assignLiveInstrument(fixture);
    const auto insert = fixture.document.defaultMixerChannelId();
    const auto slot = fixture.document.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(slot, 6000));
    const auto master = fixture.document.addMasterFxSlot(MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(master, 500));

    MixerEngine mixer;
    SamplerEngine sampler;
    auto snapshot = compileLive(fixture);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixMixer(snapshot, sampler, mixer, 0, 4, left.data(), right.data(), false);
    const float gained = 0.4f * utilityGainMilliDbToLinear(6000);
    REQUIRE(left[0] == Catch::Approx(std::min(gained, 0.5f)).margin(1.0e-3f));

    sampler.requestLiveMidiPanic();
    mixMixer(snapshot, sampler, mixer, 4, 4, left.data(), right.data(), false);
    REQUIRE(fixture.document.setMixerMute(insert, true));
    snapshot = compileLive(fixture, PlaybackMode::PianoRoll, 2);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    mixMixer(snapshot, sampler, mixer, 8, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("live midi audition works while transport is stopped")
{
    auto fixture = makeLevelAsset(16, 0.7f, "essek-5f-stop");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.7f).margin(1.0e-4f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);
    fixture.file.deleteFile();
}

TEST_CASE("live midi coexists with pattern playback through the mixer")
{
    auto fixture = makeLevelAsset(32, 0.2f, "essek-5f-coexist");
    assignLiveInstrument(fixture);
    auto* pattern = fixture.document.selectedPattern();
    REQUIRE(pattern != nullptr);
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    MixerEngine mixer;
    SamplerEngine sampler;
    const auto snapshot = compileLive(fixture, PlaybackMode::Pattern);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixMixer(snapshot, sampler, mixer, 0, 4, left.data(), right.data(), true);
    REQUIRE(left[0] == Catch::Approx(0.4f).margin(1.0e-3f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);
    REQUIRE(sampler.activeVoiceCount() >= 2);
    fixture.file.deleteFile();
}

TEST_CASE("offline renderer and wav export ignore live midi queue state")
{
    auto fixture = makeLevelAsset(32, 0.9f, "essek-5f-offl");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine realtime;
    REQUIRE(realtime.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixLive(snapshot, realtime, 0, 8, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.9f).margin(1.0e-4f));

    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 8, 8, offline).ok);
    REQUIRE(offline.left[0] == Catch::Approx(0.0f).margin(1.0e-6f));

    OfflineRenderConfig config;
    config.endTicks = essekstudio::core::ticksPerSecond;
    config.sampleRate = 48000.0;
    config.mode = PlaybackMode::PianoRoll;
    if (const auto* sequence = fixture.document.selectedPianoRollSequence())
        config.pianoRoll = *sequence;
    const auto dest = juce::File::getSpecialLocation(juce::File::tempDirectory)
                          .getNonexistentChildFile("essek-5f-wav", ".wav");
    REQUIRE(exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString()).ok);
    auto decoded = decodeWavFile(dest.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    REQUIRE(decoded.asset.planar.front() == Catch::Approx(0.0f).margin(1.0e-6f));
    dest.deleteFile();
    fixture.file.deleteFile();
}

TEST_CASE("queued live midi events are consumed in fifo arrival order")
{
    auto fixture = makeLevelAsset(32, 0.5f, "essek-5f-order");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);

    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    mixLive(snapshot, sampler, 4, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.5f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("live midi overflow panics only live voices and recovers the queue")
{
    auto fixture = makeLevelAsset(64, 0.3f, "essek-5f-ovf");
    assignLiveInstrument(fixture);
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    const auto snapshot = compileLive(fixture, PlaybackMode::Pattern);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data(), true);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);

    for (std::uint32_t i = 0; i < liveMidiQueueCapacity; ++i)
        REQUIRE(sampler.pushLiveMidi(noteOn(1, 64, 127)));
    REQUIRE_FALSE(sampler.pushLiveMidi(noteOn(1, 67, 127)));
    REQUIRE(sampler.liveMidiQueue().panicPending());

    mixLive(snapshot, sampler, 4, 4, left.data(), right.data(), true);
    REQUIRE_FALSE(sampler.liveMidiQueue().panicPending());
    REQUIRE(sampler.pendingLiveMidiCount() == 0);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    REQUIRE(sampler.activeVoiceCount() >= 1);
    fixture.file.deleteFile();
}

TEST_CASE("explicit live midi panic stops live voices and leaves pattern voices")
{
    auto fixture = makeLevelAsset(64, 0.25f, "essek-5f-panic");
    assignLiveInstrument(fixture);
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId);
    REQUIRE(pattern->setStep(channel, 0, true));
    const auto snapshot = compileLive(fixture, PlaybackMode::Pattern);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 64, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data(), true);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 2);
    const int total = sampler.activeVoiceCount();
    REQUIRE(total >= 3);

    sampler.requestLiveMidiPanic();
    mixLive(snapshot, sampler, 4, 4, left.data(), right.data(), true);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    REQUIRE(sampler.activeVoiceCount() == total - 2);
    fixture.file.deleteFile();
}

TEST_CASE("disabling midi input requests live panic")
{
    auto fixture = makeLevelAsset(32, 0.4f, "essek-5f-dev");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    LiveMidiInputController controller(sampler.liveMidiQueue());
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data(), false);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 1);

    controller.disableMidiInput();
    REQUIRE(sampler.liveMidiQueue().panicPending());
    mixLive(snapshot, sampler, 4, 4, left.data(), right.data(), false);
    REQUIRE(sampler.activeLiveMidiVoiceCount() == 0);
    controller.shutdown();
    controller.injectMidiMessage(juce::MidiMessage::noteOn(1, 60, juce::uint8(127)));
    REQUIRE(sampler.pendingLiveMidiCount() == 0);
    fixture.file.deleteFile();
}

TEST_CASE("live midi note on starts at the first sample of the next mix")
{
    auto fixture = makeRampAsset(16, "essek-5f-block");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixLive(snapshot, sampler, 100, 8, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(1.0e-4f));
    REQUIRE(sampler.pushLiveMidi(noteOff(1, 60)));
    mixLive(snapshot, sampler, 108, 8, left.data(), right.data(), false);
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("live midi mix path does not grow the CRT heap")
{
    auto fixture = makeLevelAsset(64, 0.5f, "essek-5f-heap");
    assignLiveInstrument(fixture);
    const auto snapshot = compileLive(fixture);
    SamplerEngine sampler;
    std::vector<float> left(32, 0.0f);
    std::vector<float> right(32, 0.0f);
    mixLive(snapshot, sampler, 0, 32, left.data(), right.data(), false);
#ifdef _MSC_VER
    const auto before = crtHeapUsedBytes();
#endif
    for (int i = 0; i < 1500; ++i)
    {
        (void) sampler.pushLiveMidi(noteOn(1, static_cast<std::uint8_t>(60 + (i % 12)), 127));
        mixLive(snapshot, sampler, static_cast<std::int64_t>(i) * 32, 32, left.data(), right.data(), false);
        (void) sampler.pushLiveMidi(noteOff(1, static_cast<std::uint8_t>(60 + (i % 12))));
        mixLive(snapshot, sampler, static_cast<std::int64_t>(i) * 32 + 32, 32, left.data(), right.data(), false);
        if ((i % 17) == 0)
        {
            sampler.requestLiveMidiPanic();
            mixLive(snapshot, sampler, static_cast<std::int64_t>(i) * 32 + 64, 32, left.data(), right.data(), false);
        }
    }
#ifdef _MSC_VER
    const auto after = crtHeapUsedBytes();
    REQUIRE(before != static_cast<std::size_t>(-1));
    REQUIRE(after != static_cast<std::size_t>(-1));
    REQUIRE(after <= before);
#endif
    REQUIRE(SamplerEngine::liveMidiQueueIsLockFree());
    fixture.file.deleteFile();
}

TEST_CASE("live midi state is not persisted and creates no history")
{
    auto fixture = makeLevelAsset(8, 0.5f, "essek-5f-hist");
    assignLiveInstrument(fixture);
    ProjectHistory history;
    SamplerEngine sampler;
    const auto snapshot = compileLive(fixture);
    REQUIRE(sampler.pushLiveMidi(noteOn(1, 60, 127)));
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);
    mixLive(snapshot, sampler, 0, 4, left.data(), right.data(), false);
    sampler.requestLiveMidiPanic();
    mixLive(snapshot, sampler, 4, 4, left.data(), right.data(), false);
    REQUIRE_FALSE(history.canUndo());
    REQUIRE_FALSE(history.isDirty());
    const auto json = serializeProjectJson(fixture.document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    REQUIRE(json.find("midiInput") == std::string::npos);
    REQUIRE(json.find("liveMidi") == std::string::npos);
    REQUIRE(json.find("MIDIINPUT") == std::string::npos);
    fixture.file.deleteFile();
}

TEST_CASE("device preference save strips midi input records")
{
    juce::XmlElement xml("DEVICESETUP");
    xml.setAttribute("deviceType", "Windows Audio");
    xml.setAttribute("audioOutputDeviceName", "Speakers");
    xml.createNewChildElement("MIDIINPUT")->setAttribute("name", "Controller");
    const auto file = juce::File::createTempFile("essek-5f-devxml");
    REQUIRE(essekstudio::engine::DevicePreferences::save(xml, file));
    const auto written = juce::XmlDocument::parse(file);
    REQUIRE(written != nullptr);
    REQUIRE(written->getChildByName("MIDIINPUT") == nullptr);
    file.deleteFile();
}

#include "WavTestSupport.h"

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/PreparedAsset.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#ifdef _MSC_VER
#include <malloc.h>
#endif

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::hardClipThreshold;
using essekstudio::core::makeEntityId;
using essekstudio::core::maxHardClipThresholdMilli;
using essekstudio::core::maxMixerFxSlots;
using essekstudio::core::maxUtilityGainMilliDb;
using essekstudio::core::minHardClipThresholdMilli;
using essekstudio::core::minUtilityGainMilliDb;
using essekstudio::core::MixerFxType;
using essekstudio::core::ProjectDocument;
using essekstudio::core::samplesToTicks;
using essekstudio::core::utilityGainMilliDbToLinear;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::loadProject;
using essekstudio::engine::MixerEngine;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerCompileInput;
using essekstudio::engine::SamplerEngine;
using essekstudio::engine::SamplerTriggerSpec;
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

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem, int channels = 1)
{
    return makeAsset(frames, stem,
                      [level, channels](int channel, int)
                      {
                          if (channels == 1)
                              return level;
                          return channel == 0 ? level : level * 0.5f;
                      },
                      channels);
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

EngineSnapshot compileDoc(PreparedFixture& fixture, PlaybackMode mode, std::uint64_t generation = 1,
                           double sampleRate = 48000.0, const SamplerCompileInput& sampler = {})
{
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, sampleRate, generation, sampler,
                                      modeInput(fixture.document, mode));
    REQUIRE(compiled.ok);
    return std::move(compiled.snapshot);
}

void mixGraph(const EngineSnapshot& snapshot, SamplerEngine& sampler, MixerEngine& mixer,
              std::int64_t start, int count, float* left, float* right)
{
    std::fill(left, left + count, 0.0f);
    std::fill(right, right + count, 0.0f);
    float* channels[2] = { left, right };
    mixer.mix(snapshot, sampler, start, count, channels, 2);
}

OfflineRenderBuffers renderBlocks(const EngineSnapshot& snapshot, std::int64_t start, std::int64_t frames,
                                   int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frames), 0.0f);
    out.right.assign(static_cast<std::size_t>(frames), 0.0f);
    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    SamplerEngine sampler;
    MixerEngine mixer;
    std::int64_t done = 0;
    while (done < frames)
    {
        const auto count = static_cast<int>(std::min<std::int64_t>(blockSize, frames - done));
        mixGraph(snapshot, sampler, mixer, start + done, count, left.data(), right.data());
        std::copy(left.begin(), left.begin() + count, out.left.begin() + static_cast<std::ptrdiff_t>(done));
        std::copy(right.begin(), right.begin() + count, out.right.begin() + static_cast<std::ptrdiff_t>(done));
        done += count;
    }
    return out;
}

void requireEqual(const std::vector<float>& left, const std::vector<float>& right, float margin = 1.0e-6f)
{
    REQUIRE(left.size() == right.size());
    for (std::size_t i = 0; i < left.size(); ++i)
        REQUIRE(left[i] == Catch::Approx(right[i]).margin(margin));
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
            used += static_cast<std::size_t>(info._size);
    }
    if (status != _HEAPEND)
        return static_cast<std::size_t>(-1);
    return used;
}
#endif

std::string schema7Minimal(const ProjectDocument& document)
{
    const auto patternId = document.patterns().front().id().value;
    const auto sequenceId = document.pianoRollSequences().front().id().value;
    const auto mixerId = document.defaultMixerChannelId().value;
    return std::string("{ \"schemaVersion\": 7, \"id\": \"") + document.id().value
           + "\", \"name\": \"Legacy7\", \"assets\": [], \"tracks\": [{ \"id\": \""
           + document.tracks().front().id.value
           + "\", \"name\": \"Audio 1\", \"clips\": [] }], \"sequencer\": { \"tempoMilliBpm\": 120000, "
             "\"swingMilliPercent\": 50000, \"selectedPatternId\": \""
           + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
           + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, "
             "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [] }, \"pianoRoll\": { \"selectedSequenceId\": \""
           + sequenceId + "\", \"sequences\": [{ \"id\": \"" + sequenceId
           + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"mixerChannelId\": \"" + mixerId
           + "\", \"rootPitch\": 60, \"notes\": [] }] }, \"mixer\": { \"master\": { \"volumeMilliDb\": 0, "
             "\"mute\": false }, \"channels\": [{ \"id\": \""
           + mixerId
           + "\", \"name\": \"Insert 1\", \"volumeMilliDb\": 0, \"pan\": 0, \"mute\": false, \"solo\": false }] } }";
}

void addClip(PreparedFixture& fixture, int frames)
{
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = samplesToTicks(static_cast<std::int64_t>(frames), 48000LL);
    fixture.document.addClip(clip);
}

} // namespace

TEST_CASE("schema 7 migrates empty fx chains without rewriting disk")
{
    ProjectDocument seed;
    const auto json = schema7Minimal(seed);
    auto directory = makeProjectDirectory("essek-schema7-fx");
    REQUIRE(directory.getChildFile("project.json").replaceWithText(json));
    const auto original = directory.getChildFile("project.json").loadFileAsString();

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.mixerChannels().front().id.value == seed.defaultMixerChannelId().value);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots.empty());
    REQUIRE(loaded.document.mixerMaster().fxSlots.empty());
    REQUIRE(directory.getChildFile("project.json").loadFileAsString() == original);

    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    const auto saved = directory.getChildFile("project.json").loadFileAsString();
    REQUIRE(saved.contains("\"schemaVersion\": 10"));
    REQUIRE(saved.contains("\"fxSlots\""));
    const auto reloaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(reloaded.ok);
    REQUIRE(reloaded.document.mixerChannels().front().fxSlots.empty());
    REQUIRE(reloaded.document.mixerMaster().fxSlots.empty());
    directory.deleteRecursively();
}

TEST_CASE("schema 7 migrated audio matches empty fx chain")
{
    auto fixture = makeLevelAsset(16, 0.25f, "essek-5b-mig-audio");
    addClip(fixture, 16);
    const auto before = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 8, 8);

    const auto json = serializeProjectJson(fixture.document);
    auto loaded = parseProjectJson(json, {});
    REQUIRE(loaded.ok);
    PreparedFixture migrated;
    migrated.document = std::move(loaded.document);
    migrated.prepared = fixture.prepared;
    const auto after = renderBlocks(compileDoc(migrated, PlaybackMode::Song), 0, 8, 8);
    requireEqual(before.left, after.left);
    fixture.file.deleteFile();
}

TEST_CASE("fx slot operations add remove bypass reorder and reject ninth")
{
    ProjectDocument document;
    const auto insert = document.defaultMixerChannelId();
    REQUIRE(document.mixerChannels().front().fxSlots.empty());

    const auto gain = document.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    const auto clip = document.addMixerFxSlot(insert, MixerFxType::HardClip);
    REQUIRE_FALSE(gain.empty());
    REQUIRE_FALSE(clip.empty());
    REQUIRE(gain != clip);
    REQUIRE(document.mixerChannels().front().fxSlots.size() == 2);
    REQUIRE(document.mixerChannels().front().fxSlots[0].type == MixerFxType::UtilityGain);
    REQUIRE_FALSE(document.mixerChannels().front().fxSlots[0].bypass);
    REQUIRE(document.mixerChannels().front().fxSlots[0].gainMilliDb == 0);
    REQUIRE(document.mixerChannels().front().fxSlots[1].thresholdMilli == 1000);

    REQUIRE(document.addMasterFxSlot(MixerFxType::UtilityGain).empty() == false);
    REQUIRE(document.mixerMaster().fxSlots.size() == 1);

    for (int i = 2; i < maxMixerFxSlots; ++i)
        REQUIRE_FALSE(document.addMixerFxSlot(insert, MixerFxType::UtilityGain).empty());
    REQUIRE(document.addMixerFxSlot(insert, MixerFxType::HardClip).empty());
    REQUIRE(static_cast<int>(document.mixerChannels().front().fxSlots.size()) == maxMixerFxSlots);

    REQUIRE(document.setMixerFxBypass(insert, clip, true));
    REQUIRE(document.findMixerFxSlot(clip)->bypass);
    REQUIRE(document.setMixerFxBypass(insert, clip, false));
    REQUIRE_FALSE(document.findMixerFxSlot(clip)->bypass);

    REQUIRE(document.moveMixerFxSlot(insert, clip, 0));
    REQUIRE(document.mixerChannels().front().fxSlots.front().id == clip);
    REQUIRE(document.moveMixerFxSlot(insert, clip, 1));
    REQUIRE(document.mixerChannels().front().fxSlots[1].id == clip);

    REQUIRE_FALSE(document.removeMixerFxSlot(insert, makeEntityId()));
    REQUIRE(document.addMixerFxSlot({}, MixerFxType::UtilityGain).empty());
    REQUIRE(document.removeMixerFxSlot(insert, clip));
    REQUIRE(document.findMixerFxSlot(clip) == nullptr);

    const auto master = document.mixerMaster().fxSlots.front().id;
    REQUIRE_FALSE(document.removeMasterFxSlot(makeEntityId()));
    REQUIRE(document.removeMasterFxSlot(master));
    REQUIRE(document.mixerMaster().fxSlots.empty());
}

TEST_CASE("fx parameter validation rejects invalid values and wrong types")
{
    ProjectDocument document;
    const auto insert = document.defaultMixerChannelId();
    const auto gain = document.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    const auto clip = document.addMixerFxSlot(insert, MixerFxType::HardClip);

    REQUIRE(document.setUtilityGainMilliDb(gain, minUtilityGainMilliDb));
    REQUIRE(document.setUtilityGainMilliDb(gain, 0));
    REQUIRE(document.setUtilityGainMilliDb(gain, maxUtilityGainMilliDb));
    REQUIRE_FALSE(document.setUtilityGainMilliDb(gain, minUtilityGainMilliDb - 1));
    REQUIRE(document.findMixerFxSlot(gain)->gainMilliDb == maxUtilityGainMilliDb);
    REQUIRE_FALSE(document.setUtilityGainMilliDb(gain, maxUtilityGainMilliDb + 1));
    REQUIRE_FALSE(document.setHardClipThresholdMilli(gain, 500));
    REQUIRE(document.findMixerFxSlot(gain)->type == MixerFxType::UtilityGain);

    REQUIRE(document.setHardClipThresholdMilli(clip, minHardClipThresholdMilli));
    REQUIRE(document.setHardClipThresholdMilli(clip, maxHardClipThresholdMilli));
    REQUIRE_FALSE(document.setHardClipThresholdMilli(clip, minHardClipThresholdMilli - 1));
    REQUIRE(document.findMixerFxSlot(clip)->thresholdMilli == maxHardClipThresholdMilli);
    REQUIRE_FALSE(document.setHardClipThresholdMilli(clip, maxHardClipThresholdMilli + 1));
    REQUIRE_FALSE(document.setUtilityGainMilliDb(clip, 0));
}

TEST_CASE("fx chain identity order and parameters round-trip")
{
    ProjectDocument document;
    const auto insert = document.defaultMixerChannelId();
    const auto gain = document.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    const auto clip = document.addMixerFxSlot(insert, MixerFxType::HardClip);
    REQUIRE(document.setUtilityGainMilliDb(gain, 3000));
    REQUIRE(document.setHardClipThresholdMilli(clip, 750));
    const auto masterGain = document.addMasterFxSlot(MixerFxType::UtilityGain);
    REQUIRE(document.setUtilityGainMilliDb(masterGain, -2000));
    REQUIRE(document.setMixerFxBypass(insert, clip, true));

    const auto json = serializeProjectJson(document);
    REQUIRE(json.find("\"schemaVersion\": 10") != std::string::npos);
    const auto loaded = parseProjectJson(json, {});
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots.size() == 2);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[0].id == gain);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[0].gainMilliDb == 3000);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[1].id == clip);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[1].type == MixerFxType::HardClip);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[1].bypass);
    REQUIRE(loaded.document.mixerChannels().front().fxSlots[1].thresholdMilli == 750);
    REQUIRE(loaded.document.mixerMaster().fxSlots.size() == 1);
    REQUIRE(loaded.document.mixerMaster().fxSlots[0].id == masterGain);
    REQUIRE(loaded.document.mixerMaster().fxSlots[0].gainMilliDb == -2000);
}

TEST_CASE("utility gain dsp matches independent linear conversion")
{
    auto fixture = makeLevelAsset(8, 0.4f, "essek-5b-gain", 2);
    addClip(fixture, 8);
    const auto insert = fixture.document.defaultMixerChannelId();
    const auto slot = fixture.document.addMixerFxSlot(insert, MixerFxType::UtilityGain);

    auto unity = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 4, 8);
    REQUIRE(unity.left[0] == Catch::Approx(0.4f).margin(1.0e-4f));
    REQUIRE(unity.right[0] == Catch::Approx(0.2f).margin(1.0e-4f));

    REQUIRE(fixture.document.setUtilityGainMilliDb(slot, 6000));
    auto plus = renderBlocks(compileDoc(fixture, PlaybackMode::Song, 2), 0, 4, 8);
    REQUIRE(plus.left[0] == Catch::Approx(0.4f * utilityGainMilliDbToLinear(6000)).margin(1.0e-4f));

    REQUIRE(fixture.document.setUtilityGainMilliDb(slot, -6000));
    auto minus = renderBlocks(compileDoc(fixture, PlaybackMode::Song, 3), 0, 4, 8);
    REQUIRE(minus.left[0] == Catch::Approx(0.4f * utilityGainMilliDbToLinear(-6000)).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("hard clip dsp clamps both channels")
{
    auto fixture = makeAsset(4, "essek-5b-clip",
                             [](int, int frame)
                             {
                                 constexpr float values[] = { 0.8f, 0.4f, -0.4f, -0.8f };
                                 return values[frame];
                             });
    addClip(fixture, 4);
    const auto slot = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(),
                                                       MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(slot, 500));
    auto rendered = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 4, 4);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f).margin(1.0e-4f));
    REQUIRE(rendered.left[1] == Catch::Approx(0.4f).margin(1.0e-4f));
    REQUIRE(rendered.left[2] == Catch::Approx(-0.4f).margin(1.0e-4f));
    REQUIRE(rendered.left[3] == Catch::Approx(-0.5f).margin(1.0e-4f));
    REQUIRE(rendered.right[0] == Catch::Approx(0.5f).margin(1.0e-4f));
    fixture.file.deleteFile();
}

TEST_CASE("bypassed fx is identity")
{
    auto fixture = makeLevelAsset(8, 0.8f, "essek-5b-bypass");
    addClip(fixture, 8);
    const auto dry = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 4, 8);
    const auto slot = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(),
                                                       MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(slot, 100));
    REQUIRE(fixture.document.setMixerFxBypass(fixture.document.defaultMixerChannelId(), slot, true));
    const auto bypassed = renderBlocks(compileDoc(fixture, PlaybackMode::Song, 2), 0, 4, 8);
    requireEqual(dry.left, bypassed.left);
    fixture.file.deleteFile();
}

TEST_CASE("fx chain order is processing order")
{
    auto fixture = makeLevelAsset(8, 0.8f, "essek-5b-order");
    addClip(fixture, 8);
    const auto insert = fixture.document.defaultMixerChannelId();
    const auto gain = fixture.document.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    const auto clip = fixture.document.addMixerFxSlot(insert, MixerFxType::HardClip);
    REQUIRE(fixture.document.setUtilityGainMilliDb(gain, 6000));
    REQUIRE(fixture.document.setHardClipThresholdMilli(clip, 1000));

    auto gainThenClip = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 4, 8);
    const float expectedGainThenClip = hardClipThreshold(1000);
    REQUIRE(gainThenClip.left[0] == Catch::Approx(expectedGainThenClip).margin(1.0e-4f));

    REQUIRE(fixture.document.moveMixerFxSlot(insert, clip, 0));
    auto clipThenGain = renderBlocks(compileDoc(fixture, PlaybackMode::Song, 2), 0, 4, 8);
    REQUIRE(clipThenGain.left[0]
            == Catch::Approx(0.8f * utilityGainMilliDbToLinear(6000)).margin(1.0e-4f));
    REQUIRE(std::abs(gainThenClip.left[0] - clipThenGain.left[0]) > 0.2f);
    fixture.file.deleteFile();
}

TEST_CASE("channel fx process before pan and fader")
{
    auto fixture = makeLevelAsset(8, 0.8f, "essek-5b-prefader");
    addClip(fixture, 8);
    const auto insert = fixture.document.defaultMixerChannelId();
    const auto slot = fixture.document.addMixerFxSlot(insert, MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(slot, 500));
    REQUIRE(fixture.document.setMixerVolume(insert, 6000));
    auto rendered = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f * essekstudio::core::mixerMilliDbToLinear(6000)).margin(1.0e-5f));
    fixture.file.deleteFile();
}

TEST_CASE("master fx process the summed bus once")
{
    auto fixture = makeLevelAsset(8, 0.4f, "essek-5b-master-sum");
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
    const auto masterClip = fixture.document.addMasterFxSlot(MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(masterClip, 500));
    auto rendered = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f).margin(1.0e-5f));
    fixture.file.deleteFile();
}

TEST_CASE("channel fx are isolated before master")
{
    auto fixture = makeLevelAsset(8, 0.8f, "essek-5b-iso");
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
    const auto slot = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(),
                                                        MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(slot, 500));
    auto rendered = renderBlocks(compileDoc(fixture, PlaybackMode::Song), 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(1.3f).margin(1.0e-5f));
    fixture.file.deleteFile();
}

TEST_CASE("pattern piano roll and trigger sample pass through insert and master fx")
{
    auto fixture = makeLevelAsset(64, 0.2f, "essek-5b-modes");
    const auto insert2 = fixture.document.createMixerChannel();
    const auto insert3 = fixture.document.createMixerChannel();
    auto* pattern = fixture.document.selectedPattern();
    const auto kick = pattern->addChannel(fixture.assetId, insert2);
    REQUIRE(pattern->setStep(kick, 0, true));
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE(fixture.document.setPianoRollSequenceMixerChannel(sequence->id(), insert3));
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());

    const auto gain2 = fixture.document.addMixerFxSlot(insert2, MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(gain2, 6000));
    const auto clip3 = fixture.document.addMixerFxSlot(insert3, MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(clip3, 100));
    const auto masterGain = fixture.document.addMasterFxSlot(MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(masterGain, -6000));

    auto patternMix = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern), 0, 8, 16);
    REQUIRE(patternMix.left[0]
            == Catch::Approx(0.2f * utilityGainMilliDbToLinear(6000) * utilityGainMilliDbToLinear(-6000))
                   .margin(0.002f));

    auto piano = renderBlocks(compileDoc(fixture, PlaybackMode::PianoRoll, 2), 0, 8, 16);
    REQUIRE(piano.left[0]
            == Catch::Approx(hardClipThreshold(100) * utilityGainMilliDbToLinear(-6000)).margin(0.002f));

    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 960).empty());
    auto song = renderBlocks(compileDoc(fixture, PlaybackMode::Song, 3), 0, 8, 16);
    REQUIRE(song.left[0]
            == Catch::Approx(hardClipThreshold(100) * utilityGainMilliDbToLinear(-6000)).margin(0.002f));

    REQUIRE(pattern->setStep(kick, 0, false));
    SamplerCompileInput samplerInput;
    samplerInput.sourceAssetIds.push_back(fixture.assetId);
    SamplerTriggerSpec trigger;
    trigger.assetId = fixture.assetId;
    samplerInput.triggers.push_back(trigger);
    auto triggered = renderBlocks(compileDoc(fixture, PlaybackMode::Pattern, 4, 48000.0, samplerInput), 0, 8, 16);
    REQUIRE(triggered.left[0] == Catch::Approx(0.2f * utilityGainMilliDbToLinear(-6000)).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("live fx parameter bypass add remove and reorder keep voices running")
{
    auto fixture = makeLevelAsset(4000, 0.3f, "essek-5b-live");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
    const auto insert = fixture.document.defaultMixerChannelId();
    const auto gain = fixture.document.addMixerFxSlot(insert, MixerFxType::UtilityGain);
    auto first = compileDoc(fixture, PlaybackMode::Pattern, 1);
    SamplerEngine sampler;
    MixerEngine mixer;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(first, sampler, mixer, 0, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.3f).margin(0.002f));
    REQUIRE(sampler.activeVoiceCount() == 1);

    REQUIRE(fixture.document.setUtilityGainMilliDb(gain, 6000));
    auto louder = compileDoc(fixture, PlaybackMode::Pattern, 2);
    mixGraph(louder, sampler, mixer, 64, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(0.3f * utilityGainMilliDbToLinear(6000)).margin(0.002f));

    const auto clip = fixture.document.addMixerFxSlot(insert, MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(clip, 200));
    auto clipped = compileDoc(fixture, PlaybackMode::Pattern, 3);
    mixGraph(clipped, sampler, mixer, 128, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(0.2f).margin(0.002f));

    REQUIRE(fixture.document.setMixerFxBypass(insert, clip, true));
    auto bypassed = compileDoc(fixture, PlaybackMode::Pattern, 4);
    mixGraph(bypassed, sampler, mixer, 192, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.3f * utilityGainMilliDbToLinear(6000)).margin(0.002f));

    REQUIRE(fixture.document.setMixerFxBypass(insert, clip, false));
    REQUIRE(fixture.document.moveMixerFxSlot(insert, clip, 0));
    auto reordered = compileDoc(fixture, PlaybackMode::Pattern, 5);
    mixGraph(reordered, sampler, mixer, 256, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(0.2f * utilityGainMilliDbToLinear(6000)).margin(0.002f));

    REQUIRE(fixture.document.removeMixerFxSlot(insert, clip));
    REQUIRE(fixture.document.removeMixerFxSlot(insert, gain));
    auto dry = compileDoc(fixture, PlaybackMode::Pattern, 6);
    mixGraph(dry, sampler, mixer, 320, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(0.3f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("effected mix is block-size invariant realtime offline equivalent and save reload")
{
    auto fixture = makeLevelAsset(512, 0.15f, "essek-5b-eq");
    const auto insert2 = fixture.document.createMixerChannel();
    addClip(fixture, 64);
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, insert2);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 72, 100).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 960).empty());
    const auto gain = fixture.document.addMixerFxSlot(fixture.document.defaultMixerChannelId(),
                                                      MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(gain, -3000));
    const auto clip = fixture.document.addMixerFxSlot(insert2, MixerFxType::HardClip);
    REQUIRE(fixture.document.setHardClipThresholdMilli(clip, 800));
    REQUIRE(fixture.document.setMixerFxBypass(insert2, clip, true));
    const auto masterGain = fixture.document.addMasterFxSlot(MixerFxType::UtilityGain);
    REQUIRE(fixture.document.setUtilityGainMilliDb(masterGain, 2000));
    REQUIRE(fixture.document.setMixerPan(fixture.document.defaultMixerChannelId(), 250));
    REQUIRE(fixture.document.setMixerVolume(insert2, -1500));

    const auto snapshot = compileDoc(fixture, PlaybackMode::Song);
    const auto reference = renderBlocks(snapshot, 0, 256, 512);
    for (int block : { 1, 17, 33, 64, 128, 256, 512 })
        requireEqual(reference.left, renderBlocks(snapshot, 0, 256, block).left, 1.0e-5f);

    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 256, 64, offline).ok);
    requireEqual(reference.left, offline.left, 1.0e-5f);

    auto snap44 = compileDoc(fixture, PlaybackMode::Song, 2, 44100.0);
    OfflineRenderBuffers offline44;
    REQUIRE(renderOfflineToBuffers(snap44, 0, 128, 32, offline44).ok);
    requireEqual(renderBlocks(snap44, 0, 128, 17).left, offline44.left, 1.0e-5f);

    const auto saved = parseProjectJson(serializeProjectJson(fixture.document), {});
    REQUIRE(saved.ok);
    PreparedFixture reloaded;
    reloaded.document = saved.document;
    reloaded.prepared = fixture.prepared;
    requireEqual(reference.left, renderBlocks(compileDoc(reloaded, PlaybackMode::Song, 3), 0, 256, 64).left, 1.0e-5f);

    OfflineRenderConfig config;
    config.endTicks = samplesToTicks(256LL, 48000LL);
    config.mode = PlaybackMode::Song;
    auto dest = juce::File::getSpecialLocation(juce::File::tempDirectory)
                      .getNonexistentChildFile("essek-5b-export", ".wav");
    const auto exported = exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    auto decoded = decodeWavFile(dest.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);
    const auto* wavLeft = essekstudio::engine::preparedChannel(decoded.asset, 0);
    REQUIRE(wavLeft != nullptr);
    REQUIRE(wavLeft[0] == Catch::Approx(reference.left[0]).margin(2.0e-4f));
    dest.deleteFile();
    fixture.file.deleteFile();
}

TEST_CASE("full fx chains do not grow the CRT heap")
{
    auto fixture = makeLevelAsset(4000, 0.1f, "essek-5b-heap");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
    const auto insert = fixture.document.defaultMixerChannelId();
    for (int i = 0; i < maxMixerFxSlots; ++i)
        REQUIRE_FALSE(fixture.document.addMixerFxSlot(insert, MixerFxType::UtilityGain).empty());
    for (int i = 0; i < maxMixerFxSlots; ++i)
        REQUIRE_FALSE(fixture.document.addMasterFxSlot(MixerFxType::HardClip).empty());
    const auto snapshot = compileDoc(fixture, PlaybackMode::Pattern);
    SamplerEngine sampler;
    MixerEngine mixer;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(snapshot, sampler, mixer, 0, 64, left.data(), right.data());
#ifdef _MSC_VER
    const auto before = crtHeapUsedBytes();
    mixGraph(snapshot, sampler, mixer, 64, 64, left.data(), right.data());
    mixGraph(snapshot, sampler, mixer, 128, 64, left.data(), right.data());
    const auto after = crtHeapUsedBytes();
    REQUIRE(before != static_cast<std::size_t>(-1));
    REQUIRE(after <= before + 4096);
#else
    SUCCEED("CRT heap watermark is MSVC-only");
#endif
    fixture.file.deleteFile();
}

TEST_CASE("malformed schema 8 fx state is rejected")
{
    ProjectDocument document;
    const auto trackId = document.tracks().front().id.value;
    const auto projectId = document.id().value;
    const auto patternId = document.patterns().front().id().value;
    const auto sequenceId = document.pianoRollSequences().front().id().value;
    const auto mixerId = document.defaultMixerChannelId().value;
    const auto header = std::string("{ \"schemaVersion\": 8, \"id\": \"") + projectId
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

    const auto channelJson = std::string("\"channels\": [{ \"id\": \"") + mixerId
                             + "\", \"name\": \"Insert 1\", \"volumeMilliDb\": 0, \"pan\": 0, "
                               "\"mute\": false, \"solo\": false, \"fxSlots\": ";

    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"reverb\", "
                                          "\"bypass\": false, \"parameters\": { \"gainMilliDb\": 0 } }] } } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"utilityGain\", "
                                          "\"bypass\": false, \"parameters\": { \"gainMilliDb\": 30000 } }] } } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false, "
                                             "\"fxSlots\": [] }, "
                                        + channelJson
                                        + "[{ \"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"type\": \"hardClip\", "
                                          "\"bypass\": false, \"parameters\": { \"thresholdMilli\": 0 } }] } } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": 10, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);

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
}

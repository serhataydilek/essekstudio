#include "WavTestSupport.h"

#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/OfflineRenderer.h>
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
#include <string>
#include <unordered_map>
#include <vector>

using essekstudio::core::makeEntityId;
using essekstudio::core::maxMixerMilliDb;
using essekstudio::core::maxMixerPanMilli;
using essekstudio::core::minMixerMilliDb;
using essekstudio::core::minMixerPanMilli;
using essekstudio::core::mixerBalanceMultipliers;
using essekstudio::core::mixerMilliDbToLinear;
using essekstudio::core::ProjectDocument;
using essekstudio::core::samplesToTicks;
using essekstudio::core::unityMixerMilliDb;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::exportOfflineWav;
using essekstudio::engine::loadProject;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::MixerEngine;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::OfflineRenderConfig;
using essekstudio::engine::parseProjectJson;
using essekstudio::engine::PatternCompileInput;
using essekstudio::engine::PlaybackMode;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerEngine;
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

PreparedFixture makeLevelAsset(int frames, float level, const std::string& stem, int channels = 1)
{
    PreparedFixture fixture;
    fixture.file = essekstudio::tests::writeTempWav(stem, 48000.0, channels, frames,
        [level, channels](int channel, int)
        {
            if (channels == 1)
                return level;
            return channel == 0 ? level : level * 0.5f;
        });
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
                           double sampleRate = 48000.0)
{
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, sampleRate, generation, {},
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

std::string schema6Minimal(const ProjectDocument& document)
{
    const auto patternId = document.patterns().front().id().value;
    const auto sequenceId = document.pianoRollSequences().front().id().value;
    return std::string("{ \"schemaVersion\": 6, \"id\": \"") + document.id().value
           + "\", \"name\": \"Legacy6\", \"assets\": [], \"tracks\": [{ \"id\": \""
           + document.tracks().front().id.value
           + "\", \"name\": \"Audio 1\", \"clips\": [] }], \"sequencer\": { \"tempoMilliBpm\": 120000, "
             "\"swingMilliPercent\": 50000, \"selectedPatternId\": \""
           + patternId + "\", \"patterns\": [{ \"id\": \"" + patternId
           + "\", \"name\": \"Pattern 1\", \"stepCount\": 16, \"channels\": [] }] }, "
             "\"playlist\": { \"patternClips\": [], \"pianoRollClips\": [] }, \"pianoRoll\": { \"selectedSequenceId\": \""
           + sequenceId + "\", \"sequences\": [{ \"id\": \"" + sequenceId
           + "\", \"name\": \"Piano Roll 1\", \"assetId\": \"\", \"rootPitch\": 60, \"notes\": [] }] } }";
}

} // namespace

TEST_CASE("new project owns master and insert 1 at unity")
{
    ProjectDocument document;
    REQUIRE(document.mixerChannels().size() == 1);
    REQUIRE(document.mixerChannels().front().name == "Insert 1");
    REQUIRE(document.mixerChannels().front().volumeMilliDb == unityMixerMilliDb);
    REQUIRE(document.mixerChannels().front().panMilli == 0);
    REQUIRE_FALSE(document.mixerChannels().front().mute);
    REQUIRE_FALSE(document.mixerChannels().front().solo);
    REQUIRE(document.mixerMaster().volumeMilliDb == unityMixerMilliDb);
    REQUIRE_FALSE(document.mixerMaster().mute);
    REQUIRE(document.pianoRollSequences().front().mixerChannelId() == document.defaultMixerChannelId());
}

TEST_CASE("mixer channel create rename parameters and validation")
{
    ProjectDocument document;
    const auto first = document.defaultMixerChannelId();
    const auto second = document.createMixerChannel();
    REQUIRE_FALSE(second.empty());
    REQUIRE(second != first);
    REQUIRE(document.mixerChannels().back().name == "Insert 2");
    REQUIRE(document.mixerChannels().back().volumeMilliDb == 0);
    REQUIRE(document.mixerChannels().back().panMilli == 0);
    REQUIRE_FALSE(document.mixerChannels().back().mute);
    REQUIRE_FALSE(document.mixerChannels().back().solo);

    REQUIRE(document.setMixerVolume(second, -6000));
    REQUIRE(document.findMixerChannel(second)->volumeMilliDb == -6000);
    REQUIRE_FALSE(document.setMixerVolume(second, minMixerMilliDb - 1));
    REQUIRE(document.findMixerChannel(second)->volumeMilliDb == -6000);
    REQUIRE_FALSE(document.setMixerVolume(second, maxMixerMilliDb + 1));
    REQUIRE(document.findMixerChannel(second)->volumeMilliDb == -6000);
    REQUIRE(document.setMixerPan(second, minMixerPanMilli));
    REQUIRE(document.setMixerPan(second, 0));
    REQUIRE(document.setMixerPan(second, maxMixerPanMilli));
    REQUIRE_FALSE(document.setMixerPan(second, maxMixerPanMilli + 1));
    REQUIRE(document.findMixerChannel(second)->panMilli == maxMixerPanMilli);
    REQUIRE(document.setMixerMute(second, true));
    REQUIRE(document.setMixerSolo(second, true));
    REQUIRE(document.renameMixerChannel(second, "Bus A"));
    REQUIRE(document.findMixerChannel(second)->name == "Bus A");
    REQUIRE_FALSE(document.renameMixerChannel(second, "   "));
    REQUIRE(document.findMixerChannel(second)->name == "Bus A");
    REQUIRE(document.setMasterVolume(-6000));
    REQUIRE_FALSE(document.setMasterVolume(minMixerMilliDb - 1));
    REQUIRE(document.mixerMaster().volumeMilliDb == -6000);
    REQUIRE(document.setMasterMute(true));
}

TEST_CASE("referenced mixer channels cannot be deleted")
{
    ProjectDocument document;
    const auto first = document.defaultMixerChannelId();
    REQUIRE_FALSE(document.removeMixerChannel(first));
    const auto second = document.createMixerChannel();
    essekstudio::core::AudioAsset asset;
    asset.originalFileName = "x.wav";
    auto& stored = document.addAsset(asset);
    essekstudio::core::AudioClip clip;
    clip.assetId = stored.id;
    document.addClip(clip);
    REQUIRE(document.setAudioClipMixerChannel(document.firstClip()->id, second));
    REQUIRE_FALSE(document.removeMixerChannel(second));
    REQUIRE(document.setAudioClipMixerChannel(document.firstClip()->id, first));
    REQUIRE(document.removeMixerChannel(second));
    REQUIRE(document.mixerChannels().size() == 1);
}

TEST_CASE("schema 6 migrates mixer routing without rewriting disk")
{
    ProjectDocument seed;
    const auto json = schema6Minimal(seed);
    auto directory = makeProjectDirectory("essek-schema6-mixer");
    REQUIRE(directory.getChildFile("project.json").replaceWithText(json));
    const auto original = directory.getChildFile("project.json").loadFileAsString();

    const auto loaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.document.mixerChannels().size() == 1);
    REQUIRE(loaded.document.mixerChannels().front().name == "Insert 1");
    REQUIRE(loaded.document.pianoRollSequences().front().mixerChannelId()
            == loaded.document.defaultMixerChannelId());
    REQUIRE(directory.getChildFile("project.json").loadFileAsString() == original);

    REQUIRE(saveProject(directory.getFullPathName().toStdString(), loaded.document).ok);
    const auto saved = directory.getChildFile("project.json").loadFileAsString();
    REQUIRE(saved.contains("\"schemaVersion\": 10"));
    REQUIRE(saved.contains("\"mixer\""));
    REQUIRE(saved.contains("\"mixerChannelId\""));
    const auto reloaded = loadProject(directory.getFullPathName().toStdString());
    REQUIRE(reloaded.ok);
    REQUIRE(reloaded.document.mixerChannels().front().id == loaded.document.mixerChannels().front().id);
    directory.deleteRecursively();
}

TEST_CASE("unity center mixer matches pre-mixer clip output")
{
    auto fixture = makeLevelAsset(32, 0.25f, "essek-5a-unity");
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = samplesToTicks(32LL, 48000LL);
    fixture.document.addClip(clip);
    const auto snapshot = compileDoc(fixture, PlaybackMode::Song);

    std::vector<float> legacyL(32, 0.0f);
    std::vector<float> legacyR(32, 0.0f);
    float* legacy[2] = { legacyL.data(), legacyR.data() };
    mixPreparedClips(snapshot, 0, 32, legacy, 2);

    SamplerEngine sampler;
    MixerEngine mixer;
    std::vector<float> mixedL(32, 0.0f);
    std::vector<float> mixedR(32, 0.0f);
    mixGraph(snapshot, sampler, mixer, 0, 32, mixedL.data(), mixedR.data());
    requireEqual(legacyL, mixedL);
    requireEqual(legacyR, mixedR);
    REQUIRE(mixedL[0] == Catch::Approx(0.25f).margin(1.0e-5f));
    fixture.file.deleteFile();
}

TEST_CASE("mixer volume pan mute and master apply to clip audio")
{
    auto fixture = makeLevelAsset(16, 0.5f, "essek-5a-params", 2);
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = samplesToTicks(16LL, 48000LL);
    fixture.document.addClip(clip);
    const auto channelId = fixture.document.defaultMixerChannelId();

    REQUIRE(fixture.document.setMixerVolume(channelId, -6000));
    auto snapshot = compileDoc(fixture, PlaybackMode::Song);
    auto rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f * mixerMilliDbToLinear(-6000)).margin(1.0e-5f));

    REQUIRE(fixture.document.setMixerVolume(channelId, 3000));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 2);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f * mixerMilliDbToLinear(3000)).margin(1.0e-5f));

    REQUIRE(fixture.document.setMixerVolume(channelId, 0));
    REQUIRE(fixture.document.setMixerPan(channelId, 0));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 3);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f).margin(1.0e-5f));
    REQUIRE(rendered.right[0] == Catch::Approx(0.25f).margin(1.0e-5f));

    REQUIRE(fixture.document.setMixerPan(channelId, -1000));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 4);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f).margin(1.0e-5f));
    REQUIRE(rendered.right[0] == Catch::Approx(0.0f).margin(1.0e-5f));

    REQUIRE(fixture.document.setMixerPan(channelId, 1000));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 5);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.0f).margin(1.0e-5f));
    REQUIRE(rendered.right[0] == Catch::Approx(0.25f).margin(1.0e-5f));

    float panLeft = 0.0f;
    float panRight = 0.0f;
    mixerBalanceMultipliers(1.0f, 500, panLeft, panRight);
    REQUIRE(fixture.document.setMixerPan(channelId, 500));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 6);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f * panLeft).margin(1.0e-5f));
    REQUIRE(rendered.right[0] == Catch::Approx(0.25f * panRight).margin(1.0e-5f));

    REQUIRE(fixture.document.setMixerPan(channelId, 0));
    REQUIRE(fixture.document.setMixerMute(channelId, true));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 7);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.0f).margin(1.0e-7f));

    REQUIRE(fixture.document.setMixerMute(channelId, false));
    REQUIRE(fixture.document.setMasterVolume(-6000));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 8);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.5f * mixerMilliDbToLinear(-6000)).margin(1.0e-5f));
    REQUIRE(fixture.document.setMasterMute(true));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 9);
    rendered = renderBlocks(snapshot, 0, 8, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.0f).margin(1.0e-7f));
    fixture.file.deleteFile();
}

TEST_CASE("audio clips on different mixer channels process independently")
{
    auto fixture = makeLevelAsset(8, 0.4f, "essek-5a-clip-a");
    auto other = makeLevelAsset(8, 0.4f, "essek-5a-clip-b");
    fixture.document.addAsset(*other.document.findAsset(other.assetId));
    fixture.prepared.emplace(other.assetId.value, other.prepared.begin()->second);
    const auto insert2 = fixture.document.createMixerChannel();

    essekstudio::core::AudioClip clipA;
    clipA.assetId = fixture.assetId;
    clipA.durationTicks = samplesToTicks(8LL, 48000LL);
    fixture.document.addClip(clipA);
    essekstudio::core::AudioClip clipB;
    clipB.assetId = other.assetId;
    clipB.durationTicks = samplesToTicks(8LL, 48000LL);
    fixture.document.addClip(clipB);
    REQUIRE(fixture.document.setAudioClipMixerChannel(fixture.document.tracks().front().clips[0].id,
                                                        fixture.document.defaultMixerChannelId()));
    REQUIRE(fixture.document.setAudioClipMixerChannel(fixture.document.tracks().front().clips[1].id, insert2));
    REQUIRE(fixture.document.setMixerMute(insert2, true));
    auto snapshot = compileDoc(fixture, PlaybackMode::Song);
    auto rendered = renderBlocks(snapshot, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.4f).margin(1.0e-5f));
    REQUIRE(fixture.document.setMixerMute(insert2, false));
    REQUIRE(fixture.document.setMixerMute(fixture.document.defaultMixerChannelId(), true));
    snapshot = compileDoc(fixture, PlaybackMode::Song, 2);
    rendered = renderBlocks(snapshot, 0, 4, 8);
    REQUIRE(rendered.left[0] == Catch::Approx(0.4f).margin(1.0e-5f));
    fixture.file.deleteFile();
    other.file.deleteFile();
}

TEST_CASE("pattern channels and piano roll sequences route independently")
{
    auto fixture = makeLevelAsset(64, 0.2f, "essek-5a-route");
    const auto insert2 = fixture.document.createMixerChannel();
    auto* pattern = fixture.document.selectedPattern();
    const auto kick = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    const auto snare = pattern->addChannel(fixture.assetId, insert2);
    REQUIRE(pattern->setStep(kick, 0, true));
    REQUIRE(pattern->setStep(snare, 0, true));
    REQUIRE(fixture.document.setMixerMute(insert2, true));
    auto snapshot = compileDoc(fixture, PlaybackMode::Pattern);
    auto rendered = renderBlocks(snapshot, 0, 8, 16);
    REQUIRE(rendered.left[0] == Catch::Approx(0.2f).margin(0.002f));

    REQUIRE(fixture.document.setMixerMute(insert2, false));
    REQUIRE(fixture.document.setMixerMute(fixture.document.defaultMixerChannelId(), true));
    snapshot = compileDoc(fixture, PlaybackMode::Pattern, 2);
    rendered = renderBlocks(snapshot, 0, 8, 16);
    REQUIRE(rendered.left[0] == Catch::Approx(0.2f).margin(0.002f));

    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE(fixture.document.setPianoRollSequenceMixerChannel(sequence->id(), insert2));
    REQUIRE_FALSE(sequence->addNote(0, 240, 60, 127).empty());
    snapshot = compileDoc(fixture, PlaybackMode::PianoRoll, 3);
    rendered = renderBlocks(snapshot, 0, 8, 16);
    REQUIRE(rendered.left[0] == Catch::Approx(0.2f).margin(0.002f));
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 960).empty());
    snapshot = compileDoc(fixture, PlaybackMode::Song, 4);
    rendered = renderBlocks(snapshot, 0, 8, 16);
    REQUIRE(rendered.left[0] == Catch::Approx(0.2f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("live mixer edits affect already-running voices at snapshot boundary")
{
    auto fixture = makeLevelAsset(4000, 0.3f, "essek-5a-live");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
    auto first = compileDoc(fixture, PlaybackMode::Pattern, 1);
    SamplerEngine sampler;
    MixerEngine mixer;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(first, sampler, mixer, 0, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.3f).margin(0.002f));
    REQUIRE(sampler.activeVoiceCount() == 1);

    REQUIRE(fixture.document.setMixerVolume(fixture.document.defaultMixerChannelId(), -6000));
    auto second = compileDoc(fixture, PlaybackMode::Pattern, 2);
    mixGraph(second, sampler, mixer, 64, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(0.3f * mixerMilliDbToLinear(-6000)).margin(0.002f));

    REQUIRE(fixture.document.setMixerPan(fixture.document.defaultMixerChannelId(), -1000));
    auto panned = compileDoc(fixture, PlaybackMode::Pattern, 3);
    mixGraph(panned, sampler, mixer, 128, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.3f * mixerMilliDbToLinear(-6000)).margin(0.002f));
    REQUIRE(right[0] == Catch::Approx(0.0f).margin(1.0e-6f));

    REQUIRE(fixture.document.setMixerMute(fixture.document.defaultMixerChannelId(), true));
    auto muted = compileDoc(fixture, PlaybackMode::Pattern, 4);
    mixGraph(muted, sampler, mixer, 192, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    REQUIRE(sampler.activeVoiceCount() == 1);

    REQUIRE(fixture.document.setMixerMute(fixture.document.defaultMixerChannelId(), false));
    REQUIRE(fixture.document.setMixerVolume(fixture.document.defaultMixerChannelId(), 0));
    REQUIRE(fixture.document.setMixerPan(fixture.document.defaultMixerChannelId(), 0));
    auto unmuted = compileDoc(fixture, PlaybackMode::Pattern, 5);
    mixGraph(unmuted, sampler, mixer, 256, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.3f).margin(0.002f));
    fixture.file.deleteFile();
}

TEST_CASE("live source routing keeps captured voice route and moves clips at snapshot boundary")
{
    auto fixture = makeLevelAsset(4000, 0.25f, "essek-5a-route-live");
    const auto insert2 = fixture.document.createMixerChannel();
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
    auto first = compileDoc(fixture, PlaybackMode::Pattern, 1);
    SamplerEngine sampler;
    MixerEngine mixer;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(first, sampler, mixer, 0, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.25f).margin(0.002f));

    REQUIRE(fixture.document.setPatternChannelMixerChannel(pattern->id(), channel, insert2));
    REQUIRE(fixture.document.setMixerMute(fixture.document.defaultMixerChannelId(), true));
    auto routed = compileDoc(fixture, PlaybackMode::Pattern, 2);
    mixGraph(routed, sampler, mixer, 64, 64, left.data(), right.data());
    REQUIRE(sampler.activeVoiceCount() == 1);
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));

    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = samplesToTicks(4000LL, 48000LL);
    fixture.document.addClip(clip);
    REQUIRE(fixture.document.setAudioClipMixerChannel(fixture.document.firstClip()->id,
                                                         fixture.document.defaultMixerChannelId()));
    REQUIRE(fixture.document.setMixerMute(fixture.document.defaultMixerChannelId(), false));
    REQUIRE(fixture.document.setMixerMute(insert2, true));
    SamplerEngine clipSampler;
    auto clipSnap = compileDoc(fixture, PlaybackMode::Song, 3);
    mixGraph(clipSnap, clipSampler, mixer, 128, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.25f).margin(0.002f));

    REQUIRE(fixture.document.setAudioClipMixerChannel(fixture.document.firstClip()->id, insert2));
    auto clipReroute = compileDoc(fixture, PlaybackMode::Song, 4);
    mixGraph(clipReroute, clipSampler, mixer, 192, 64, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f).margin(1.0e-6f));
    fixture.file.deleteFile();
}

TEST_CASE("mixed mixer graph is block-size invariant and realtime offline equivalent")
{
    auto fixture = makeLevelAsset(512, 0.1f, "essek-5a-eq");
    const auto insert2 = fixture.document.createMixerChannel();
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = samplesToTicks(64LL, 48000LL);
    fixture.document.addClip(clip);
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, insert2);
    REQUIRE(pattern->setStep(channel, 0, true));
    REQUIRE_FALSE(fixture.document.addPatternClip(pattern->id(), 0, 16).empty());
    auto* sequence = fixture.document.selectedPianoRollSequence();
    sequence->setAssetId(fixture.assetId);
    REQUIRE_FALSE(sequence->addNote(0, 240, 72, 100).empty());
    REQUIRE_FALSE(fixture.document.addPianoRollClip(sequence->id(), 0, 960).empty());
    REQUIRE(fixture.document.setMixerVolume(insert2, -6000));
    REQUIRE(fixture.document.setMixerPan(fixture.document.defaultMixerChannelId(), 250));
    REQUIRE(fixture.document.setMasterVolume(-3000));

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
    const auto realtime44 = renderBlocks(snap44, 0, 128, 17);
    requireEqual(realtime44.left, offline44.left, 1.0e-5f);

    const auto saved = parseProjectJson(serializeProjectJson(fixture.document), {});
    REQUIRE(saved.ok);
    PreparedFixture reloaded;
    reloaded.document = saved.document;
    reloaded.prepared = fixture.prepared;
    auto snapReload = compileDoc(reloaded, PlaybackMode::Song, 3);
    const auto after = renderBlocks(snapReload, 0, 256, 64);
    requireEqual(reference.left, after.left, 1.0e-5f);

    OfflineRenderConfig config;
    config.endTicks = samplesToTicks(256LL, 48000LL);
    config.mode = PlaybackMode::Song;
    auto dest = juce::File::getSpecialLocation(juce::File::tempDirectory)
                      .getNonexistentChildFile("essek-5a-export", ".wav");
    const auto exported = exportOfflineWav(fixture.document, {}, config, dest.getFullPathName().toStdString());
    REQUIRE(exported.ok);
    dest.deleteFile();
    fixture.file.deleteFile();
}

TEST_CASE("mixed mixer callback path does not grow the CRT heap")
{
    auto fixture = makeLevelAsset(4000, 0.1f, "essek-5a-heap");
    auto* pattern = fixture.document.selectedPattern();
    const auto channel = pattern->addChannel(fixture.assetId, fixture.document.defaultMixerChannelId());
    REQUIRE(pattern->setStep(channel, 0, true));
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

TEST_CASE("malformed schema 7 mixer state is rejected")
{
    ProjectDocument document;
    const auto trackId = document.tracks().front().id.value;
    const auto projectId = document.id().value;
    const auto patternId = document.patterns().front().id().value;
    const auto sequenceId = document.pianoRollSequences().front().id().value;
    const auto mixerId = document.defaultMixerChannelId().value;
    const auto header = std::string("{ \"schemaVersion\": 7, \"id\": \"") + projectId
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

    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false }, "
                                             "\"channels\": [] } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson(header + "\"mixer\": { \"master\": { \"volumeMilliDb\": 0, \"mute\": false }, "
                                             "\"channels\": [{ \"id\": \""
                                        + mixerId
                                        + "\", \"name\": \"Insert 1\", \"volumeMilliDb\": 0, \"pan\": 0, "
                                          "\"mute\": false, \"solo\": false }, { \"id\": \""
                                        + mixerId
                                        + "\", \"name\": \"Insert 2\", \"volumeMilliDb\": 0, \"pan\": 0, "
                                          "\"mute\": false, \"solo\": false }] } }",
                                    {})
                      .ok);
    REQUIRE_FALSE(parseProjectJson("{ \"schemaVersion\": 10, \"id\": \"abc\", \"assets\": [], \"tracks\": [] }", {}).ok);
}

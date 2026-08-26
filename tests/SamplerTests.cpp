#include "WavTestSupport.h"

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/OfflineRenderer.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/TransportClock.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#include <malloc.h>
#endif

using essekstudio::core::makeEntityId;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::EngineSnapshot;
using essekstudio::engine::maxSamplerVoices;
using essekstudio::engine::mixPreparedClips;
using essekstudio::engine::OfflineRenderBuffers;
using essekstudio::engine::renderOfflineToBuffers;
using essekstudio::engine::SamplerCompileInput;
using essekstudio::engine::SamplerEngine;
using essekstudio::engine::SamplerTriggerSpec;

namespace {

struct PreparedFixture
{
    juce::File file;
    essekstudio::core::ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    essekstudio::core::EntityId assetId;
    int frames {0};
};

PreparedFixture makeRampAsset(int frames, const std::string& stem = "essek-samp-ramp")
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

EngineSnapshot compileTriggers(PreparedFixture& fixture,
                               const std::vector<std::int64_t>& starts)
{
    SamplerCompileInput input;
    input.sourceAssetIds.push_back(fixture.assetId);
    for (auto start : starts)
        input.triggers.push_back(SamplerTriggerSpec {fixture.assetId, start});

    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 1, input);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.samplerSources.size() == 1);
    return std::move(compiled.snapshot);
}

void mixGraph(const EngineSnapshot& snapshot,
              SamplerEngine& sampler,
              std::int64_t blockStart,
              int sampleCount,
              float* left,
              float* right)
{
    float* channels[2] = { left, right };
    std::fill(left, left + sampleCount, 0.0f);
    std::fill(right, right + sampleCount, 0.0f);
    mixPreparedClips(snapshot, blockStart, sampleCount, channels, 2);
    sampler.mix(snapshot, blockStart, sampleCount, channels, 2);
}

OfflineRenderBuffers renderRealtime(const EngineSnapshot& snapshot,
                                    std::int64_t startSample,
                                    std::int64_t frameCount,
                                    int blockSize)
{
    OfflineRenderBuffers out;
    out.left.assign(static_cast<std::size_t>(frameCount), 0.0f);
    out.right.assign(static_cast<std::size_t>(frameCount), 0.0f);

    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    SamplerEngine sampler;

    std::int64_t done = 0;
    while (done < frameCount)
    {
        const auto remaining = frameCount - done;
        const auto count = remaining < static_cast<std::int64_t>(blockSize)
                               ? static_cast<int>(remaining)
                               : blockSize;
        mixGraph(snapshot, sampler, startSample + done, count, left.data(), right.data());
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
            used += info._size;
    }
    return status == _HEAPEND ? used : static_cast<std::size_t>(-1);
}
#endif

} // namespace

TEST_CASE("single sampler trigger is sample accurate and one-shot")
{
    auto fixture = makeRampAsset(8);
    const auto snapshot = compileTriggers(fixture, {4});
    SamplerEngine sampler;

    std::vector<float> left(16, 0.0f);
    std::vector<float> right(16, 0.0f);
    mixGraph(snapshot, sampler, 0, 16, left.data(), right.data());

    REQUIRE(left[0] == Catch::Approx(0.0f));
    REQUIRE(left[3] == Catch::Approx(0.0f));
    REQUIRE(left[4] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(left[5] == Catch::Approx(0.02f).margin(0.0005f));
    REQUIRE(left[11] == Catch::Approx(0.08f).margin(0.0005f));
    REQUIRE(left[12] == Catch::Approx(0.0f));
    REQUIRE(right[4] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(sampler.activeVoiceCount() == 0);

    const auto& planar = snapshot.buffers.front().planar;
    REQUIRE(planar[0] == Catch::Approx(0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("sampler triggers at callback boundaries have no off-by-one errors")
{
    auto fixture = makeRampAsset(4, "essek-samp-bound");
    constexpr int block = 64;
    const std::int64_t positions[] = {block - 1, block, block + 1};

    for (auto triggerAt : positions)
    {
        const auto snapshot = compileTriggers(fixture, {triggerAt});
        const auto rendered = renderRealtime(snapshot, 0, 128, block);
        for (int i = 0; i < 128; ++i)
        {
            const auto expected = (i >= triggerAt && i < triggerAt + 4)
                                      ? static_cast<float>(i - triggerAt + 1) / 100.0f
                                      : 0.0f;
            REQUIRE(rendered.left[static_cast<std::size_t>(i)] == Catch::Approx(expected).margin(0.0005f));
        }
    }

    fixture.file.deleteFile();
}

TEST_CASE("identical sampler sequence is invariant across render block sizes")
{
    auto fixture = makeRampAsset(16, "essek-samp-blocks");
    const auto snapshot = compileTriggers(fixture, {5, 40, 63, 64, 65, 200});
    const int blocks[] = {64, 128, 256, 512, 1, 17, 33};
    OfflineRenderBuffers first;
    bool haveFirst = false;

    for (int block : blocks)
    {
        const auto realtime = renderRealtime(snapshot, 0, 256, block);
        OfflineRenderBuffers offline;
        const auto rendered = renderOfflineToBuffers(snapshot, 0, 256, block, offline);
        REQUIRE(rendered.ok);
        requireEqual(realtime.left, offline.left);
        requireEqual(realtime.right, offline.right);
        if (!haveFirst)
        {
            first = realtime;
            haveFirst = true;
        }
        else
        {
            requireEqual(first.left, realtime.left);
            requireEqual(first.right, realtime.right);
        }
    }

    fixture.file.deleteFile();
}

TEST_CASE("overlapping triggers of the same source sum as independent voices")
{
    auto fixture = makeRampAsset(8, "essek-samp-overlap");
    const auto snapshot = compileTriggers(fixture, {2, 4});
    SamplerEngine sampler;
    std::vector<float> left(16, 0.0f);
    std::vector<float> right(16, 0.0f);
    mixGraph(snapshot, sampler, 0, 16, left.data(), right.data());

    REQUIRE(left[1] == Catch::Approx(0.0f));
    REQUIRE(left[2] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(left[3] == Catch::Approx(0.02f).margin(0.0005f));
    REQUIRE(left[4] == Catch::Approx(0.03f + 0.01f).margin(0.0005f));
    REQUIRE(left[5] == Catch::Approx(0.04f + 0.02f).margin(0.0005f));
    REQUIRE(left[9] == Catch::Approx(0.08f + 0.06f).margin(0.0005f));
    REQUIRE(left[10] == Catch::Approx(0.07f).margin(0.0005f));
    REQUIRE(left[11] == Catch::Approx(0.08f).margin(0.0005f));
    REQUIRE(left[12] == Catch::Approx(0.0f));
    fixture.file.deleteFile();
}

TEST_CASE("completed sampler voices become reusable and leave silence")
{
    auto fixture = makeRampAsset(4, "essek-samp-life");
    const auto snapshot = compileTriggers(fixture, {0, 8});
    SamplerEngine sampler;
    std::vector<float> left(4, 0.0f);
    std::vector<float> right(4, 0.0f);

    mixGraph(snapshot, sampler, 0, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(sampler.activeVoiceCount() == 0);

    mixGraph(snapshot, sampler, 4, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f));
    REQUIRE(sampler.activeVoiceCount() == 0);

    mixGraph(snapshot, sampler, 8, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(left[3] == Catch::Approx(0.04f).margin(0.0005f));
    REQUIRE(sampler.activeVoiceCount() == 0);

    mixGraph(snapshot, sampler, 12, 4, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.0f));
    fixture.file.deleteFile();
}

TEST_CASE("repeated sequential triggers produce exactly one playback each")
{
    auto fixture = makeRampAsset(3, "essek-samp-seq");
    const auto snapshot = compileTriggers(fixture, {0, 10, 20, 30});
    const auto rendered = renderRealtime(snapshot, 0, 40, 7);

    int playbacks = 0;
    for (std::int64_t start : {0, 10, 20, 30})
    {
        REQUIRE(rendered.left[static_cast<std::size_t>(start)] == Catch::Approx(0.01f).margin(0.0005f));
        REQUIRE(rendered.left[static_cast<std::size_t>(start + 2)] == Catch::Approx(0.03f).margin(0.0005f));
        if (start + 3 < 40)
            REQUIRE(rendered.left[static_cast<std::size_t>(start + 3)] == Catch::Approx(0.0f));
        ++playbacks;
    }
    REQUIRE(playbacks == 4);

    float energy = 0.0f;
    for (float sample : rendered.left)
        energy += sample;
    REQUIRE(energy == Catch::Approx(4.0f * (0.01f + 0.02f + 0.03f)).margin(0.001f));
    fixture.file.deleteFile();
}

TEST_CASE("realtime-style block mixing matches offline sampler rendering")
{
    auto fixture = makeRampAsset(12, "essek-samp-eq");
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.timelineStartTicks = essekstudio::core::samplesToTicks(30, 48000LL);
    clip.durationTicks = essekstudio::core::samplesToTicks(6, 48000LL);
    fixture.document.addClip(clip);

    const auto snapshot = compileTriggers(fixture, {2, 8, 30});
    const auto realtime = renderRealtime(snapshot, 0, 48, 11);
    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 0, 48, 11, offline).ok);
    requireEqual(realtime.left, offline.left);
    requireEqual(realtime.right, offline.right);

    REQUIRE(offline.left[2] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(offline.left[30] == Catch::Approx(0.01f + 0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("voice stealing is bounded and deterministic at capacity")
{
    auto fixture = makeRampAsset(64, "essek-samp-steal");
    std::vector<std::int64_t> starts;
    starts.reserve(static_cast<std::size_t>(maxSamplerVoices) + 1);
    for (int i = 0; i < maxSamplerVoices + 1; ++i)
        starts.push_back(i);

    const auto snapshot = compileTriggers(fixture, starts);
    SamplerEngine sampler;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    mixGraph(snapshot, sampler, 0, 64, left.data(), right.data());

    REQUIRE(SamplerEngine::voiceCapacity() == maxSamplerVoices);
    REQUIRE(sampler.activeVoiceCount() == maxSamplerVoices);
    REQUIRE(left[0] == Catch::Approx(0.0f));
    REQUIRE(left[1] == Catch::Approx(0.01f).margin(0.0005f));
    fixture.file.deleteFile();
}

TEST_CASE("live sampler queue fires at the current block start")
{
    auto fixture = makeRampAsset(4, "essek-samp-live");
    SamplerCompileInput input;
    input.sourceAssetIds.push_back(fixture.assetId);
    auto compiled = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 2, input);
    REQUIRE(compiled.ok);

    SamplerEngine sampler;
    REQUIRE(SamplerEngine::liveQueueIsLockFree());
    sampler.requestLiveTrigger(0);
    sampler.requestLiveTrigger(0);
    REQUIRE(sampler.pendingLiveTriggerCount() == 2);

    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixGraph(compiled.snapshot, sampler, 16, 2, left.data(), right.data());
    REQUIRE(left[0] == Catch::Approx(0.02f).margin(0.0005f));
    REQUIRE(sampler.pendingLiveTriggerCount() == 0);
    REQUIRE(sampler.activeVoiceCount() == 2);
    fixture.file.deleteFile();
}

TEST_CASE("sampler reconstructs a still-sounding trigger when rendering from a nonzero start")
{
    auto fixture = makeRampAsset(8, "essek-samp-seek");
    const auto snapshot = compileTriggers(fixture, {2});
    const auto rendered = renderRealtime(snapshot, 5, 8, 4);
    REQUIRE(rendered.left[0] == Catch::Approx(0.04f).margin(0.0005f));
    REQUIRE(rendered.left[4] == Catch::Approx(0.08f).margin(0.0005f));
    REQUIRE(rendered.left[5] == Catch::Approx(0.0f));

    OfflineRenderBuffers offline;
    REQUIRE(renderOfflineToBuffers(snapshot, 5, 8, 4, offline).ok);
    requireEqual(rendered.left, offline.left);
    fixture.file.deleteFile();
}

TEST_CASE("unknown sampler asset fails compile and missing prepared sources warn")
{
    essekstudio::core::ProjectDocument document;
    SamplerCompileInput input;
    input.sourceAssetIds.push_back(makeEntityId());
    const auto unknown = compileSnapshot(document, {}, 48000.0, 3, input);
    REQUIRE_FALSE(unknown.ok);

    auto fixture = makeRampAsset(4, "essek-samp-miss");
    fixture.document.findAsset(fixture.assetId)->missing = true;
    SamplerCompileInput missingInput;
    missingInput.sourceAssetIds.push_back(fixture.assetId);
    missingInput.triggers.push_back(SamplerTriggerSpec {fixture.assetId, 0});
    const auto missing = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 4, missingInput);
    REQUIRE(missing.ok);
    REQUIRE_FALSE(missing.warning.empty());
    REQUIRE(missing.snapshot.samplerSources.empty());
    REQUIRE(missing.snapshot.samplerTriggers.empty());
    fixture.file.deleteFile();
}

TEST_CASE("sampler mix path does not grow the CRT heap during callback-style rendering")
{
    auto fixture = makeRampAsset(128, "essek-samp-heap");
    const auto snapshot = compileTriggers(fixture, {0, 16, 32, 48, 64});
    SamplerEngine sampler;
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);

    mixGraph(snapshot, sampler, 0, 64, left.data(), right.data());
#ifdef _MSC_VER
    const auto before = crtHeapUsedBytes();
#endif
    for (int i = 0; i < 2000; ++i)
        mixGraph(snapshot, sampler, 0, 64, left.data(), right.data());
#ifdef _MSC_VER
    const auto after = crtHeapUsedBytes();
    REQUIRE(before != static_cast<std::size_t>(-1));
    REQUIRE(after != static_cast<std::size_t>(-1));
    REQUIRE(after <= before);
#endif
    REQUIRE(SamplerEngine::liveQueueIsLockFree());
    REQUIRE(essekstudio::engine::TransportClock::commandQueueIsLockFree());
    fixture.file.deleteFile();
}

TEST_CASE("empty sampler compile input does not change clip snapshots")
{
    auto fixture = makeRampAsset(8, "essek-samp-empty");
    essekstudio::core::AudioClip clip;
    clip.assetId = fixture.assetId;
    clip.durationTicks = essekstudio::core::samplesToTicks(8, 48000LL);
    fixture.document.addClip(clip);

    const auto withoutSampler = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 5);
    const auto withEmpty = compileSnapshot(fixture.document, fixture.prepared, 48000.0, 5, {});
    REQUIRE(withoutSampler.ok);
    REQUIRE(withEmpty.ok);
    REQUIRE(withoutSampler.snapshot.clips.size() == 1);
    REQUIRE(withEmpty.snapshot.samplerTriggers.empty());
    REQUIRE(withEmpty.snapshot.samplerSources.empty());
    fixture.file.deleteFile();
}

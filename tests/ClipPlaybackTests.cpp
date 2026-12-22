#include "TempPath.h"
#include "WavTestSupport.h"

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/SnapshotMailbox.h>
#include <essekstudio/engine/WavDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>
#include <unordered_map>
#include <vector>

using essekstudio::core::makeEntityId;
using essekstudio::core::samplesToTicks;
using essekstudio::engine::compileSnapshot;
using essekstudio::engine::decodeWavFile;
using essekstudio::engine::mixPreparedClips;

namespace {

std::vector<float> renderChannel(const essekstudio::engine::EngineSnapshot& snapshot,
                                 std::int64_t start,
                                 int count,
                                 int channel)
{
    std::vector<float> left(static_cast<std::size_t>(count), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(count), 0.0f);
    float* channels[2] = { left.data(), right.data() };
    mixPreparedClips(snapshot, start, count, channels, 2);
    return channel == 0 ? left : right;
}

} // namespace

TEST_CASE("wav decoder accepts mono and stereo pcm and rejects missing or corrupt files")
{
    const auto mono = essekstudio::tests::writeTempWav("essek-mono", 48000.0, 1, 128,
        [](int, int frame) { return frame == 0 ? 1.0f : 0.0f; });
    const auto stereo = essekstudio::tests::writeTempWav("essek-stereo", 44100.0, 2, 64,
        [](int channel, int frame) { return frame == 0 ? (channel == 0 ? 0.5f : -0.25f) : 0.0f; });
    REQUIRE(mono.existsAsFile());
    REQUIRE(stereo.existsAsFile());

    const auto decodedMono = decodeWavFile(mono.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decodedMono.ok);
    REQUIRE(decodedMono.asset.channelCount == 1);
    REQUIRE(decodedMono.asset.frameCount == 128);
    REQUIRE(decodedMono.asset.available);
    REQUIRE(decodedMono.asset.planar.front() == Catch::Approx(1.0f).margin(0.0001f));

    const auto decodedStereo = decodeWavFile(stereo.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decodedStereo.ok);
    REQUIRE(decodedStereo.asset.channelCount == 2);

    const auto missing = decodeWavFile("C:/definitely/missing/essek-missing.wav", makeEntityId());
    REQUIRE_FALSE(missing.ok);

    auto bogus = essekstudio::tests::uniqueTempPath("essek-bogus", ".wav");
    REQUIRE(bogus.replaceWithText("not a wav"));
    const auto corrupt = decodeWavFile(bogus.getFullPathName().toStdString(), makeEntityId());
    REQUIRE_FALSE(corrupt.ok);
    bogus.deleteFile();
    mono.deleteFile();
    stereo.deleteFile();
}

TEST_CASE("snapshot compile fails on unknown asset")
{
    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioClip clip;
    clip.assetId = makeEntityId();
    clip.durationTicks = essekstudio::core::secondsToTicks(1.0);
    document.addClip(clip);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    const auto failed = compileSnapshot(document, prepared, 48000.0, 1);
    REQUIRE_FALSE(failed.ok);
}

TEST_CASE("clip mixer is sample accurate for start offset duration and overlap")
{
    constexpr std::int64_t rate = 48000;
    const int frames = 32;
    const auto file = essekstudio::tests::writeTempWav("essek-ramp", 48000.0, 1, frames,
        [](int, int frame) { return static_cast<float>(frame + 1) / 100.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = frames;
    document.addAsset(asset);

    essekstudio::core::AudioClip clip;
    clip.assetId = asset.id;
    clip.durationTicks = samplesToTicks(static_cast<std::int64_t>(frames), rate);
    document.addClip(clip);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(decoded.asset.assetId.value, decoded.asset);

    auto compiled = compileSnapshot(document, prepared, 48000.0, 2);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.clips.size() == 1);

    const auto atZero = renderChannel(compiled.snapshot, 0, 8, 0);
    REQUIRE(atZero[0] == Catch::Approx(0.01f).margin(0.0005f));
    REQUIRE(atZero[1] == Catch::Approx(0.02f).margin(0.0005f));

    document.firstClip()->timelineStartTicks = samplesToTicks(3, rate);
    compiled = compileSnapshot(document, prepared, 48000.0, 3);
    const auto delayed = renderChannel(compiled.snapshot, 0, 8, 0);
    REQUIRE(delayed[0] == Catch::Approx(0.0f));
    REQUIRE(delayed[3] == Catch::Approx(0.01f).margin(0.0005f));

    document.firstClip()->timelineStartTicks = 0;
    document.firstClip()->sourceOffsetTicks = samplesToTicks(4, rate);
    document.firstClip()->durationTicks = samplesToTicks(4, rate);
    compiled = compileSnapshot(document, prepared, 48000.0, 4);
    const auto offset = renderChannel(compiled.snapshot, 0, 8, 0);
    REQUIRE(offset[0] == Catch::Approx(0.05f).margin(0.0005f));
    REQUIRE(offset[4] == Catch::Approx(0.0f));

    const auto outside = renderChannel(compiled.snapshot, 64, 8, 0);
    REQUIRE(outside[0] == Catch::Approx(0.0f));

    essekstudio::core::AudioClip second;
    second.assetId = decoded.asset.assetId;
    second.durationTicks = samplesToTicks(2, rate);
    document.addClip(second);
    compiled = compileSnapshot(document, prepared, 48000.0, 5);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.clips.size() == 2);
    const auto overlapped = renderChannel(compiled.snapshot, 0, 4, 0);
    REQUIRE(overlapped[0] == Catch::Approx(0.06f).margin(0.001f));
    file.deleteFile();
}

TEST_CASE("sample rate conversion preserves duration and stereo mapping")
{
    const auto file = essekstudio::tests::writeTempWav("essek-rate", 44100.0, 2, 441,
        [](int channel, int frame) { return frame == 0 ? (channel == 0 ? 0.8f : -0.4f) : 0.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 44100.0;
    asset.sourceChannelCount = 2;
    asset.sourceFrameCount = 441;
    document.addAsset(asset);
    essekstudio::core::AudioClip clip;
    clip.assetId = asset.id;
    clip.durationTicks = samplesToTicks(441, 44100LL);
    document.addClip(clip);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(decoded.asset.assetId.value, decoded.asset);
    const auto sameRate = compileSnapshot(document, prepared, 44100.0, 6);
    const auto resampled = compileSnapshot(document, prepared, 48000.0, 7);
    REQUIRE(sameRate.ok);
    REQUIRE(resampled.ok);
    REQUIRE(sameRate.snapshot.buffers.front().frameCount == 441);
    REQUIRE(resampled.snapshot.buffers.front().frameCount == 480);

    const auto left = renderChannel(sameRate.snapshot, 0, 4, 0);
    const auto right = renderChannel(sameRate.snapshot, 0, 4, 1);
    REQUIRE(left[0] == Catch::Approx(0.8f).margin(0.001f));
    REQUIRE(right[0] == Catch::Approx(-0.4f).margin(0.001f));

    const auto first = renderChannel(resampled.snapshot, 0, 8, 0);
    const auto second = renderChannel(resampled.snapshot, 0, 8, 0);
    REQUIRE(first[0] == Catch::Approx(second[0]));
    file.deleteFile();
}

TEST_CASE("mailbox publish does not destroy the previous snapshot on the audio reader")
{
    essekstudio::engine::SnapshotMailbox mailbox;
    auto first = std::make_unique<essekstudio::engine::EngineSnapshot>();
    first->generation = 11;
    mailbox.publish(std::move(first));
    const auto* live = mailbox.loadForAudio();
    REQUIRE(live->generation == 11);

    auto second = std::make_unique<essekstudio::engine::EngineSnapshot>();
    second->generation = 12;
    mailbox.publish(std::move(second));
    REQUIRE(live->generation == 11);
    const auto* latest = mailbox.loadForAudio();
    REQUIRE(latest->generation == 12);
    mailbox.reclaimRetired();
}

TEST_CASE("clip mixing of several short clips stays within a generous bound")
{
    const auto file = essekstudio::tests::writeTempWav("essek-perf", 48000.0, 2, 2048,
        [](int, int frame) { return std::sin(static_cast<float>(frame) * 0.01f) * 0.1f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 2;
    asset.sourceFrameCount = 2048;
    document.addAsset(asset);
    for (int i = 0; i < 8; ++i)
    {
        essekstudio::core::AudioClip clip;
        clip.assetId = asset.id;
        clip.timelineStartTicks = samplesToTicks(static_cast<std::int64_t>(i * 64), 48000LL);
        clip.durationTicks = samplesToTicks(512, 48000LL);
        document.addClip(clip);
    }
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    const auto compiled = compileSnapshot(document, prepared, 48000.0, 9);
    REQUIRE(compiled.ok);

    std::vector<float> left(512, 0.0f);
    std::vector<float> right(512, 0.0f);
    float* channels[2] = { left.data(), right.data() };
    const auto started = std::chrono::steady_clock::now();
    for (int i = 0; i < 2000; ++i)
    {
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        mixPreparedClips(compiled.snapshot, 0, 512, channels, 2);
    }
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - started)
                               .count();
    REQUIRE(elapsedMs < 2000);
    file.deleteFile();
}

TEST_CASE("empty project compiles to a valid empty snapshot")
{
    essekstudio::core::ProjectDocument document;
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    const auto compiled = compileSnapshot(document, prepared, 48000.0, 10);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.clips.empty());
    REQUIRE(compiled.snapshot.buffers.empty());
}

TEST_CASE("source ranges that exceed the asset are clamped")
{
    constexpr std::int64_t rate = 48000;
    const auto file = essekstudio::tests::writeTempWav("essek-clamp", 48000.0, 1, 16,
        [](int, int frame) { return static_cast<float>(frame + 1); });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 16;
    document.addAsset(asset);

    essekstudio::core::AudioClip clip;
    clip.assetId = asset.id;
    clip.sourceOffsetTicks = samplesToTicks(12, rate);
    clip.durationTicks = samplesToTicks(64, rate);
    document.addClip(clip);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    const auto compiled = compileSnapshot(document, prepared, 48000.0, 11);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.clips.size() == 1);
    REQUIRE(compiled.snapshot.clips.front().sourceStartSample == 12);
    REQUIRE(compiled.snapshot.clips.front().lengthSamples == 4);
    file.deleteFile();
}

TEST_CASE("48 kHz source compiled to 44100 preserves duration")
{
    const auto file = essekstudio::tests::writeTempWav("essek-48-to-44", 48000.0, 1, 480,
        [](int, int frame) { return frame == 0 ? 0.5f : 0.0f; });
    auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
    REQUIRE(decoded.ok);

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 480;
    document.addAsset(asset);
    essekstudio::core::AudioClip clip;
    clip.assetId = asset.id;
    clip.durationTicks = samplesToTicks(480, 48000LL);
    document.addClip(clip);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    prepared.emplace(asset.id.value, decoded.asset);
    const auto compiled = compileSnapshot(document, prepared, 44100.0, 12);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.buffers.front().frameCount == 441);
    REQUIRE(compiled.snapshot.clips.front().lengthSamples == 441);
    file.deleteFile();
}

TEST_CASE("mailbox seqlock keeps a held snapshot valid under concurrent publish")
{
    essekstudio::engine::SnapshotMailbox mailbox;
    auto first = std::make_unique<essekstudio::engine::EngineSnapshot>();
    first->generation = 101;
    mailbox.publish(std::move(first));
    const auto* held = mailbox.loadForAudio();
    REQUIRE(held->generation == 101);

    std::atomic<bool> stop {false};
    std::atomic<std::uint64_t> observed {101};
    std::thread holder([&]
    {
        while (!stop.load(std::memory_order_relaxed))
            observed.store(held->generation, std::memory_order_relaxed);
    });
    std::thread writer([&]
    {
        for (std::uint64_t generation = 102; generation < 5102; ++generation)
        {
            auto snapshot = std::make_unique<essekstudio::engine::EngineSnapshot>();
            snapshot->generation = generation;
            mailbox.publish(std::move(snapshot));
        }
    });
    writer.join();
    REQUIRE(held->generation == 101);
    stop.store(true, std::memory_order_relaxed);
    holder.join();
    REQUIRE(observed.load(std::memory_order_relaxed) == 101);
    REQUIRE(mailbox.loadForAudio()->generation >= 102);
    mailbox.reclaimRetired();
}

TEST_CASE("mailbox loadForAudio stays consistent under concurrent publish")
{
    essekstudio::engine::SnapshotMailbox mailbox;
    auto first = std::make_unique<essekstudio::engine::EngineSnapshot>();
    first->generation = 1;
    mailbox.publish(std::move(first));

    std::atomic<bool> stop {false};
    std::atomic<std::uint64_t> maxSeen {0};
    std::thread reader([&]
    {
        while (!stop.load(std::memory_order_relaxed))
        {
            const auto* snapshot = mailbox.loadForAudio();
            const auto generation = snapshot->generation;
            if (generation == 0)
                continue;
            if (generation > maxSeen.load(std::memory_order_relaxed))
                maxSeen.store(generation, std::memory_order_relaxed);
        }
    });
    // Wait on what the reader has seen, not on how the system schedules the two threads.
    const auto readerReaches = [&](std::uint64_t generation)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (maxSeen.load(std::memory_order_relaxed) < generation)
        {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::yield();
        }
        return true;
    };
    const auto readerStarted = readerReaches(1);
    std::thread writer([&]
    {
        for (std::uint64_t generation = 2; generation < 4002; ++generation)
        {
            auto snapshot = std::make_unique<essekstudio::engine::EngineSnapshot>();
            snapshot->generation = generation;
            mailbox.publish(std::move(snapshot));
        }
    });
    writer.join();
    const auto sawLastSnapshot = readerReaches(4001);
    stop.store(true, std::memory_order_relaxed);
    reader.join();
    REQUIRE(readerStarted);
    REQUIRE(sawLastSnapshot);
    mailbox.reclaimRetired();
}

TEST_CASE("peekPublished does not claim the audio epoch")
{
    essekstudio::engine::SnapshotMailbox mailbox;
    auto first = std::make_unique<essekstudio::engine::EngineSnapshot>();
    first->generation = 21;
    mailbox.publish(std::move(first));
    const auto* live = mailbox.loadForAudio();
    REQUIRE(live->generation == 21);

    auto second = std::make_unique<essekstudio::engine::EngineSnapshot>();
    second->generation = 22;
    mailbox.publish(std::move(second));
    REQUIRE(mailbox.peekPublished()->generation == 22);
    mailbox.reclaimRetired();
    REQUIRE(live->generation == 21);

    REQUIRE(mailbox.loadForAudio()->generation == 22);
    mailbox.reclaimRetired();
}

TEST_CASE("failed compile does not replace a previously published snapshot")
{
    essekstudio::engine::SnapshotMailbox mailbox;
    auto valid = std::make_unique<essekstudio::engine::EngineSnapshot>();
    valid->generation = 31;
    mailbox.publish(std::move(valid));
    REQUIRE(mailbox.peekPublished()->generation == 31);

    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioClip clip;
    clip.assetId = makeEntityId();
    clip.durationTicks = essekstudio::core::secondsToTicks(1.0);
    document.addClip(clip);
    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    const auto failed = compileSnapshot(document, prepared, 48000.0, 32);
    REQUIRE_FALSE(failed.ok);
    REQUIRE(mailbox.peekPublished()->generation == 31);
}

TEST_CASE("missing prepared assets compile with a warning and render silence")
{
    essekstudio::core::ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = makeEntityId();
    asset.missing = true;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 16;
    document.addAsset(asset);
    essekstudio::core::AudioClip clip;
    clip.assetId = asset.id;
    clip.durationTicks = samplesToTicks(16, 48000LL);
    document.addClip(clip);

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    const auto compiled = compileSnapshot(document, prepared, 48000.0, 13);
    REQUIRE(compiled.ok);
    REQUIRE_FALSE(compiled.warning.empty());
    REQUIRE(compiled.snapshot.clips.empty());
    const auto silent = renderChannel(compiled.snapshot, 0, 8, 0);
    REQUIRE(silent[0] == Catch::Approx(0.0f));
}

TEST_CASE("zero length wav is rejected")
{
    const auto file = essekstudio::tests::writeTempWav("essek-zero", 48000.0, 1, 0,
        [](int, int) { return 0.0f; });
    if (file.existsAsFile())
    {
        const auto decoded = decodeWavFile(file.getFullPathName().toStdString(), makeEntityId());
        REQUIRE_FALSE(decoded.ok);
        file.deleteFile();
    }
    else
    {
        auto emptyFile = essekstudio::tests::uniqueTempPath("essek-zero-empty", ".wav");
        REQUIRE(emptyFile.replaceWithText(""));
        const auto decoded = decodeWavFile(emptyFile.getFullPathName().toStdString(), makeEntityId());
        REQUIRE_FALSE(decoded.ok);
        emptyFile.deleteFile();
    }
}

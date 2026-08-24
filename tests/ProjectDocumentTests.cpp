#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("timeline ticks convert exactly at 44100, 48000, and 96000")
{
    using namespace essekstudio::core;
    REQUIRE(ticksToSamples(samplesToTicks(44100LL, 44100LL), 44100LL) == 44100);
    REQUIRE(ticksToSamples(samplesToTicks(48000LL, 48000LL), 48000LL) == 48000);
    REQUIRE(ticksToSamples(samplesToTicks(96000LL, 96000LL), 96000LL) == 96000);
    REQUIRE(ticksToSeconds(ticksPerSecond) == Catch::Approx(1.0));
    REQUIRE(secondsToTicks(1.0) == ticksPerSecond);
    REQUIRE(ticksToSamples(secondsToTicks(0.5), 48000LL) == 24000);
    REQUIRE(ticksToSamples(secondsToTicks(0.5), 44100LL) == 22050);
}

TEST_CASE("entity ids are unique and comparable")
{
    const auto first = essekstudio::core::makeEntityId();
    const auto second = essekstudio::core::makeEntityId();
    REQUIRE_FALSE(first.empty());
    REQUIRE_FALSE(second.empty());
    REQUIRE(first != second);
    REQUIRE(first == first);
}

TEST_CASE("project document owns assets clips and a default track")
{
    essekstudio::core::ProjectDocument document;
    REQUIRE(document.tracks().size() == 1);

    essekstudio::core::AudioAsset asset;
    asset.originalFileName = "click.wav";
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 48000;
    auto& stored = document.addAsset(asset);
    REQUIRE_FALSE(stored.id.empty());

    essekstudio::core::AudioClip clip;
    clip.assetId = stored.id;
    clip.timelineStartTicks = essekstudio::core::secondsToTicks(1.0);
    clip.durationTicks = essekstudio::core::samplesToTicks(48000LL, 48000LL);
    auto& storedClip = document.addClip(clip);
    REQUIRE(document.firstClip() != nullptr);
    REQUIRE(document.firstClip()->id == storedClip.id);
    REQUIRE(document.setClipTimelineStart(storedClip.id, 0));
    REQUIRE(document.findClip(storedClip.id)->timelineStartTicks == 0);
    REQUIRE(document.markAssetMissing(stored.id, true));
    REQUIRE(document.findAsset(stored.id)->missing);
}

#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/TimelineTime.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>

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
    REQUIRE(document.patterns().size() == 1);
    REQUIRE(document.patterns().front().name() == "Pattern 1");
    REQUIRE(document.patterns().front().stepCount() == 16);
    REQUIRE(document.patterns().front().channels().empty());
    REQUIRE(document.selectedPatternId() == document.patterns().front().id());
    REQUIRE(document.tempo().milliBpm() == essekstudio::core::defaultMilliBpm);
    REQUIRE(document.swing().milliPercent() == essekstudio::core::defaultMilliPercent);
    REQUIRE(document.pianoRollSequences().size() == 1);
    REQUIRE(document.pianoRollSequences().front().name() == "Piano Roll 1");
    REQUIRE(document.selectedPianoRollSequenceId() == document.pianoRollSequences().front().id());
    REQUIRE(document.mixerChannels().size() == 1);
    REQUIRE(document.mixerChannels().front().name == "Insert 1");
    REQUIRE(document.mixerMaster().volumeMilliDb == 0);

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

    const auto originalId = document.id();
    essekstudio::core::ProjectContents invalid;
    invalid.id = essekstudio::core::makeEntityId();
    std::string error = "unchanged";
    REQUIRE_FALSE(document.replaceValidated(invalid, error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(document.id() == originalId);
    REQUIRE(document.tracks().size() == 1);

    essekstudio::core::ProjectContents valid = document.contents();
    valid.name = "Saved Name";
    REQUIRE(document.replaceValidated(valid, error));
    REQUIRE(error.empty());
    REQUIRE(document.name() == "Saved Name");

    document.setName("Renamed");
    REQUIRE(document.name() == "Renamed");
}

TEST_CASE("project contents validation rejects duplicate dangling and invalid timing")
{
    using namespace essekstudio::core;
    ProjectDocument document;
    AudioAsset asset;
    auto& storedAsset = document.addAsset(asset);
    AudioClip clip;
    clip.assetId = storedAsset.id;
    clip.durationTicks = secondsToTicks(1.0);
    document.addClip(clip);

    auto contents = document.contents();
    REQUIRE(validateProjectContents(contents).empty());

    auto duplicateAsset = contents;
    duplicateAsset.assets.push_back(contents.assets.front());
    REQUIRE(validateProjectContents(duplicateAsset) == "duplicate asset id");

    auto dangling = contents;
    dangling.tracks.front().clips.front().assetId = makeEntityId();
    REQUIRE(validateProjectContents(dangling) == "clip assetId does not refer to an asset");

    auto mismatchedTrack = contents;
    mismatchedTrack.tracks.front().clips.front().trackId = makeEntityId();
    REQUIRE(validateProjectContents(mismatchedTrack) == "clip trackId does not match its track");

    auto negative = contents;
    negative.tracks.front().clips.front().timelineStartTicks = -1;
    REQUIRE(validateProjectContents(negative) == "clip timing must be >= 0");

    auto loud = contents;
    loud.tracks.front().clips.front().gainDb = 25.0;
    REQUIRE(validateProjectContents(loud) == "clip gainDb is out of range");

    auto wide = contents;
    wide.tracks.front().clips.front().pan = 1.5;
    REQUIRE(validateProjectContents(wide) == "clip pan is out of range");

    auto nanGain = contents;
    nanGain.tracks.front().clips.front().gainDb = std::numeric_limits<double>::quiet_NaN();
    REQUIRE(validateProjectContents(nanGain) == "clip gainDb is out of range");

    auto zeroLoop = contents;
    zeroLoop.tracks.front().clips.front().loopEnabled = true;
    zeroLoop.tracks.front().clips.front().loopLengthTicks = 0;
    REQUIRE(validateProjectContents(zeroLoop) == "enabled loop length must be > 0");

    auto pastEnd = contents;
    pastEnd.assets.front().sourceSampleRate = 48000.0;
    pastEnd.assets.front().sourceFrameCount = 16;
    pastEnd.tracks.front().clips.front().loopEnabled = true;
    pastEnd.tracks.front().clips.front().sourceOffsetTicks = samplesToTicks(8, 48000LL);
    pastEnd.tracks.front().clips.front().loopLengthTicks = samplesToTicks(16, 48000LL);
    REQUIRE(validateProjectContents(pastEnd) == "loop source range exceeds asset duration");

    ProjectContents emptyTracks;
    emptyTracks.id = makeEntityId();
    REQUIRE(validateProjectContents(emptyTracks) == "project must contain at least one track");
}

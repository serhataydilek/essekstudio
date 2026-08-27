#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/SnapshotCompiler.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <unordered_map>

using essekstudio::core::ChannelRackRowView;
using essekstudio::core::defaultPatternStepCount;
using essekstudio::core::describeChannelRack;
using essekstudio::core::enumerateActiveSteps;
using essekstudio::core::makeEntityId;
using essekstudio::core::maxPatternStepCount;
using essekstudio::core::minPatternStepCount;
using essekstudio::core::Pattern;
using essekstudio::core::ProjectDocument;

namespace {

essekstudio::core::EntityId addNamedAsset(ProjectDocument& document, const std::string& name, bool missing = false)
{
    essekstudio::core::AudioAsset asset;
    asset.originalFileName = name;
    asset.sourceSampleRate = 48000.0;
    asset.sourceChannelCount = 1;
    asset.sourceFrameCount = 16;
    asset.missing = missing;
    return document.addAsset(std::move(asset)).id;
}

} // namespace

TEST_CASE("default pattern has a stable id, name, 16 steps, and no channels")
{
    Pattern pattern;
    REQUIRE_FALSE(pattern.id().empty());
    REQUIRE(pattern.name() == "Pattern 1");
    REQUIRE(pattern.stepCount() == defaultPatternStepCount);
    REQUIRE(pattern.stepCount() == 16);
    REQUIRE(pattern.channels().empty());
    REQUIRE(enumerateActiveSteps(pattern).empty());

    Pattern other;
    REQUIRE(pattern.id() != other.id());
}

TEST_CASE("pattern names trim and reject empty or overlong values")
{
    Pattern pattern;
    REQUIRE(pattern.setName("  Kick  "));
    REQUIRE(pattern.name() == "Kick");
    REQUIRE_FALSE(pattern.setName("   "));
    REQUIRE(pattern.name() == "Kick");
    REQUIRE_FALSE(pattern.setName(""));
    REQUIRE_FALSE(pattern.setName(std::string(65, 'a')));
    REQUIRE(pattern.setName(std::string(64, 'b')));
    REQUIRE(pattern.name().size() == 64);
}

TEST_CASE("add channel references an asset and creates inactive steps")
{
    const auto assetId = makeEntityId();
    Pattern pattern;
    const auto channelId = pattern.addChannel(assetId);
    REQUIRE_FALSE(channelId.empty());
    REQUIRE(pattern.channels().size() == 1);
    REQUIRE(pattern.channels().front().id == channelId);
    REQUIRE(pattern.channels().front().assetId == assetId);
    REQUIRE(static_cast<int>(pattern.channels().front().steps.size()) == pattern.stepCount());
    for (const auto& step : pattern.channels().front().steps)
    {
        REQUIRE_FALSE(step.active);
        REQUIRE(step.velocity == 127);
    }
    REQUIRE(pattern.findChannel(channelId) != nullptr);
    REQUIRE(pattern.indexOfChannel(channelId) == 0);
    REQUIRE(pattern.addChannel({}).empty());
    REQUIRE(pattern.channels().size() == 1);
}

TEST_CASE("multiple channels keep independent step state and insertion order")
{
    Pattern pattern;
    const auto firstAsset = makeEntityId();
    const auto secondAsset = makeEntityId();
    const auto first = pattern.addChannel(firstAsset);
    const auto second = pattern.addChannel(secondAsset);
    REQUIRE(pattern.channels().size() == 2);
    REQUIRE(pattern.channels()[0].id == first);
    REQUIRE(pattern.channels()[1].id == second);
    REQUIRE(pattern.toggleStep(first, 0));
    REQUIRE(pattern.isStepActive(first, 0));
    REQUIRE_FALSE(pattern.isStepActive(second, 0));
    REQUIRE(pattern.setStep(second, 3, true));
    REQUIRE(pattern.isStepActive(second, 3));
    REQUIRE_FALSE(pattern.isStepActive(first, 3));
}

TEST_CASE("toggle and set step are exact and idempotent")
{
    Pattern pattern;
    const auto channelId = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.toggleStep(channelId, 4));
    REQUIRE(pattern.isStepActive(channelId, 4));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 3));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 5));
    REQUIRE(pattern.toggleStep(channelId, 4));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 4));
    REQUIRE(pattern.setStep(channelId, 7, true));
    REQUIRE(pattern.setStep(channelId, 7, true));
    REQUIRE(pattern.isStepActive(channelId, 7));
    REQUIRE(pattern.setStep(channelId, 7, false));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 7));
}

TEST_CASE("invalid step indexes and channel ids do not corrupt pattern state")
{
    Pattern pattern;
    const auto channelId = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.setStep(channelId, 0, true));
    REQUIRE_FALSE(pattern.setStep(channelId, -1, true));
    REQUIRE_FALSE(pattern.setStep(channelId, pattern.stepCount(), true));
    REQUIRE_FALSE(pattern.setStep(channelId, 1000, true));
    REQUIRE_FALSE(pattern.toggleStep(channelId, -1));
    REQUIRE_FALSE(pattern.toggleStep(makeEntityId(), 0));
    REQUIRE_FALSE(pattern.isStepActive(channelId, -1));
    REQUIRE_FALSE(pattern.isStepActive(channelId, pattern.stepCount()));
    REQUIRE(pattern.isStepActive(channelId, 0));
    REQUIRE(pattern.channels().size() == 1);
    REQUIRE(static_cast<int>(pattern.channels().front().steps.size()) == 16);
}

TEST_CASE("remove channel deletes only that channel and keeps other identities")
{
    Pattern pattern;
    const auto first = pattern.addChannel(makeEntityId());
    const auto second = pattern.addChannel(makeEntityId());
    const auto third = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.setStep(second, 1, true));
    REQUIRE(pattern.removeChannel(second));
    REQUIRE_FALSE(pattern.removeChannel(second));
    REQUIRE(pattern.channels().size() == 2);
    REQUIRE(pattern.channels()[0].id == first);
    REQUIRE(pattern.channels()[1].id == third);
    REQUIRE(pattern.findChannel(second) == nullptr);
    REQUIRE(pattern.findChannel(first)->id == first);
    REQUIRE_FALSE(pattern.isStepActive(third, 1));
}

TEST_CASE("increasing step count preserves existing steps and appends inactive ones")
{
    Pattern pattern;
    const auto channelId = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.setStep(channelId, 0, true));
    REQUIRE(pattern.setStep(channelId, 15, true));
    REQUIRE(pattern.setStepCount(32));
    REQUIRE(pattern.stepCount() == 32);
    REQUIRE(static_cast<int>(pattern.findChannel(channelId)->steps.size()) == 32);
    REQUIRE(pattern.isStepActive(channelId, 0));
    REQUIRE(pattern.isStepActive(channelId, 15));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 16));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 31));
}

TEST_CASE("decreasing step count keeps the prefix and drops later steps")
{
    Pattern pattern;
    REQUIRE(pattern.setStepCount(32));
    const auto channelId = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.setStep(channelId, 0, true));
    REQUIRE(pattern.setStep(channelId, 7, true));
    REQUIRE(pattern.setStep(channelId, 8, true));
    REQUIRE(pattern.setStep(channelId, 31, true));
    REQUIRE(pattern.setStepCount(8));
    REQUIRE(pattern.stepCount() == 8);
    REQUIRE(static_cast<int>(pattern.findChannel(channelId)->steps.size()) == 8);
    REQUIRE(pattern.isStepActive(channelId, 0));
    REQUIRE(pattern.isStepActive(channelId, 7));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 8));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 31));
    const auto active = enumerateActiveSteps(pattern);
    REQUIRE(active.size() == 2);
    REQUIRE(active[0].stepIndex == 0);
    REQUIRE(active[1].stepIndex == 7);
}

TEST_CASE("invalid step counts are rejected and leave state unchanged")
{
    Pattern pattern;
    const auto channelId = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.setStep(channelId, 1, true));
    REQUIRE_FALSE(pattern.setStepCount(0));
    REQUIRE_FALSE(pattern.setStepCount(-4));
    REQUIRE_FALSE(pattern.setStepCount(maxPatternStepCount + 1));
    REQUIRE(pattern.stepCount() == 16);
    REQUIRE(pattern.isStepActive(channelId, 1));
    REQUIRE(pattern.setStepCount(minPatternStepCount));
    REQUIRE(pattern.stepCount() == 1);
    REQUIRE_FALSE(pattern.isStepActive(channelId, 1));
    REQUIRE(pattern.setStepCount(maxPatternStepCount));
    REQUIRE(pattern.stepCount() == 64);
}

TEST_CASE("missing asset references stay unresolved and are not rebound")
{
    ProjectDocument document;
    const auto present = addNamedAsset(document, "kick.wav");
    const auto missing = addNamedAsset(document, "snare.wav", true);
    const auto unknown = makeEntityId();

    Pattern pattern;
    const auto presentChannel = pattern.addChannel(present);
    const auto missingChannel = pattern.addChannel(missing);
    const auto unknownChannel = pattern.addChannel(unknown);

    const auto rows = describeChannelRack(pattern, document);
    REQUIRE(rows.size() == 3);
    REQUIRE(rows[0].channelId == presentChannel);
    REQUIRE(rows[0].assetId == present);
    REQUIRE_FALSE(rows[0].assetMissing);
    REQUIRE(rows[0].label == "kick.wav");
    REQUIRE(rows[1].channelId == missingChannel);
    REQUIRE(rows[1].assetMissing);
    REQUIRE(rows[1].label == "snare.wav (missing)");
    REQUIRE(rows[2].channelId == unknownChannel);
    REQUIRE(rows[2].assetId == unknown);
    REQUIRE(rows[2].assetMissing);
    REQUIRE(rows[2].label == "missing asset");

    REQUIRE(pattern.findChannel(unknownChannel)->assetId == unknown);
    REQUIRE(pattern.findChannel(missingChannel)->assetId == missing);
}

TEST_CASE("channel rack view reflects model count and step toggles exactly once")
{
    ProjectDocument document;
    const auto assetId = addNamedAsset(document, "hat.wav");
    Pattern pattern;
    const auto channelId = pattern.addChannel(assetId);
    auto firstView = describeChannelRack(pattern, document);
    REQUIRE(firstView.size() == 1);
    REQUIRE(firstView[0].activeSteps.size() == static_cast<std::size_t>(pattern.stepCount()));
    REQUIRE_FALSE(firstView[0].activeSteps[2]);

    REQUIRE(pattern.toggleStep(channelId, 2));
    auto secondView = describeChannelRack(pattern, document);
    REQUIRE(secondView.size() == 1);
    REQUIRE(secondView[0].activeSteps[2]);
    int activeCount = 0;
    for (bool active : secondView[0].activeSteps)
        activeCount += active ? 1 : 0;
    REQUIRE(activeCount == 1);

    REQUIRE(pattern.removeChannel(channelId));
    REQUIRE(describeChannelRack(pattern, document).empty());
    REQUIRE(pattern.channels().empty());
}

TEST_CASE("rebuilding a channel rack view does not erase pattern state")
{
    ProjectDocument document;
    const auto assetId = addNamedAsset(document, "tom.wav");
    Pattern pattern;
    const auto channelId = pattern.addChannel(assetId);
    REQUIRE(pattern.setStep(channelId, 5, true));
    const auto before = pattern.id();
    auto view = describeChannelRack(pattern, document);
    view.clear();
    view = describeChannelRack(pattern, document);
    REQUIRE(pattern.id() == before);
    REQUIRE(pattern.isStepActive(channelId, 5));
    REQUIRE(view.size() == 1);
    REQUIRE(view[0].activeSteps[5]);
}

TEST_CASE("enumerateActiveSteps walks channels then step indexes")
{
    Pattern pattern;
    const auto first = pattern.addChannel(makeEntityId());
    const auto second = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.setStep(second, 1, true));
    REQUIRE(pattern.setStep(first, 3, true));
    REQUIRE(pattern.setStep(first, 1, true));
    const auto active = enumerateActiveSteps(pattern);
    REQUIRE(active.size() == 3);
    REQUIRE(active[0].channelId == first);
    REQUIRE(active[0].stepIndex == 1);
    REQUIRE(active[1].channelId == first);
    REQUIRE(active[1].stepIndex == 3);
    REQUIRE(active[2].channelId == second);
    REQUIRE(active[2].stepIndex == 1);
}

TEST_CASE("moveChannel reorders without changing identities")
{
    Pattern pattern;
    const auto first = pattern.addChannel(makeEntityId());
    const auto second = pattern.addChannel(makeEntityId());
    const auto third = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.moveChannel(third, 0));
    REQUIRE(pattern.channels()[0].id == third);
    REQUIRE(pattern.channels()[1].id == first);
    REQUIRE(pattern.channels()[2].id == second);
    REQUIRE_FALSE(pattern.moveChannel(first, -1));
    REQUIRE_FALSE(pattern.moveChannel(first, 3));
    REQUIRE(pattern.moveChannel(first, 1));
}

TEST_CASE("step velocity defaults to 127 and is independent of active state")
{
    Pattern pattern;
    const auto channelId = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.stepVelocity(channelId, 0) == 127);
    REQUIRE(pattern.setStepVelocity(channelId, 3, 64));
    REQUIRE(pattern.stepVelocity(channelId, 3) == 64);
    REQUIRE(pattern.stepVelocity(channelId, 2) == 127);
    REQUIRE(pattern.stepVelocity(channelId, 4) == 127);

    const auto other = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.stepVelocity(other, 3) == 127);
    REQUIRE_FALSE(pattern.setStepVelocity(channelId, 3, 0));
    REQUIRE_FALSE(pattern.setStepVelocity(channelId, 3, 128));
    REQUIRE_FALSE(pattern.setStepVelocity(channelId, 3, 1000));
    REQUIRE_FALSE(pattern.setStepVelocity(makeEntityId(), 3, 40));
    REQUIRE_FALSE(pattern.setStepVelocity(channelId, -1, 40));
    REQUIRE(pattern.stepVelocity(channelId, 3) == 64);

    REQUIRE(pattern.setStep(channelId, 3, true));
    REQUIRE(pattern.toggleStep(channelId, 3));
    REQUIRE_FALSE(pattern.isStepActive(channelId, 3));
    REQUIRE(pattern.toggleStep(channelId, 3));
    REQUIRE(pattern.isStepActive(channelId, 3));
    REQUIRE(pattern.stepVelocity(channelId, 3) == 64);
}

TEST_CASE("pattern resize preserves retained velocities and defaults new steps to 127")
{
    Pattern pattern;
    const auto channelId = pattern.addChannel(makeEntityId());
    REQUIRE(pattern.setStepVelocity(channelId, 0, 32));
    REQUIRE(pattern.setStepVelocity(channelId, 15, 90));
    REQUIRE(pattern.setStepCount(32));
    REQUIRE(pattern.stepVelocity(channelId, 0) == 32);
    REQUIRE(pattern.stepVelocity(channelId, 15) == 90);
    REQUIRE(pattern.stepVelocity(channelId, 16) == 127);
    REQUIRE(pattern.stepVelocity(channelId, 31) == 127);

    REQUIRE(pattern.setStepVelocity(channelId, 7, 55));
    REQUIRE(pattern.setStepCount(8));
    REQUIRE(pattern.stepVelocity(channelId, 0) == 32);
    REQUIRE(pattern.stepVelocity(channelId, 7) == 55);
    REQUIRE(pattern.stepVelocity(channelId, 8) == 0);
}

TEST_CASE("active pattern steps do not compile into sampler triggers")
{
    ProjectDocument document;
    essekstudio::core::AudioAsset asset;
    asset.id = makeEntityId();
    document.addAsset(asset);

    Pattern pattern;
    const auto channelId = pattern.addChannel(asset.id);
    REQUIRE(pattern.setStep(channelId, 0, true));
    REQUIRE_FALSE(enumerateActiveSteps(pattern).empty());

    std::unordered_map<std::string, essekstudio::engine::PreparedAsset> prepared;
    const auto compiled = essekstudio::engine::compileSnapshot(document, prepared, 48000.0, 1);
    REQUIRE(compiled.ok);
    REQUIRE(compiled.snapshot.samplerTriggers.empty());
    REQUIRE(compiled.snapshot.samplerSources.empty());
}

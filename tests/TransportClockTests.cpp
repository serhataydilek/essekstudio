#include <essekstudio/engine/TransportClock.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>

using essekstudio::engine::TransportClock;
using essekstudio::engine::TransportCommand;
using essekstudio::engine::TransportState;

TEST_CASE("transport starts stopped at sample zero")
{
    TransportClock clock;
    const auto snap = clock.snapshot();
    REQUIRE(snap.state == TransportState::stopped);
    REQUIRE(snap.samplePosition == 0);
    REQUIRE(snap.elapsedSeconds == 0.0);
    REQUIRE_FALSE(clock.isPlaying());
    REQUIRE(TransportClock::commandQueueIsLockFree());
}

TEST_CASE("play advances position by exact callback frames")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(64);
    clock.processBlock(96);
    REQUIRE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 160);
    REQUIRE(clock.snapshot().elapsedSeconds == Catch::Approx(160.0 / 48000.0));
}

TEST_CASE("stop freezes position and resume continues")
{
    TransportClock clock;
    clock.setSampleRate(44100.0);
    clock.requestPlay();
    clock.processBlock(1000);
    clock.requestStop();
    clock.processBlock(500);
    REQUIRE_FALSE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 1000);

    clock.requestPlay();
    clock.processBlock(250);
    REQUIRE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 1250);
}

TEST_CASE("return to start resets position and continues if playing")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(48000);
    clock.requestReturnToStart();
    clock.processBlock(0);
    REQUIRE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 0);

    clock.processBlock(128);
    REQUIRE(clock.samplePosition() == 128);
}

TEST_CASE("return to start while stopped stays stopped at zero")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(256);
    clock.requestStop();
    clock.processBlock(0);
    clock.requestReturnToStart();
    clock.processBlock(64);
    REQUIRE_FALSE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 0);
}

TEST_CASE("repeated play does not double-advance and repeated stop is harmless")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.requestPlay();
    clock.processBlock(32);
    REQUIRE(clock.samplePosition() == 32);

    clock.requestStop();
    clock.requestStop();
    clock.processBlock(32);
    REQUIRE(clock.samplePosition() == 32);
    REQUIRE_FALSE(clock.isPlaying());
}

TEST_CASE("zero-length blocks drain commands without advancing")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(0);
    REQUIRE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 0);
    clock.processBlock(-3);
    REQUIRE(clock.samplePosition() == 0);
}

TEST_CASE("arbitrary block sizes accumulate exactly")
{
    TransportClock clock;
    clock.setSampleRate(96000.0);
    clock.requestPlay();
    const int sizes[] = {1, 7, 64, 128, 511, 1024, 2048};
    std::int64_t expected = 0;
    for (int size : sizes)
    {
        clock.processBlock(size);
        expected += size;
        REQUIRE(clock.samplePosition() == expected);
    }
}

TEST_CASE("long cumulative positions stay in int64 range")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(48000);
    for (int i = 0; i < 100; ++i)
        clock.processBlock(480000);
    REQUIRE(clock.samplePosition() == 48000 + static_cast<std::int64_t>(100) * 480000);
    REQUIRE(clock.samplePosition() > 0);
}

TEST_CASE("sample-rate change preserves logical elapsed time")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(48000);
    clock.requestStop();
    clock.processBlock(0);
    REQUIRE(clock.snapshot().elapsedSeconds == Catch::Approx(1.0));

    clock.setSampleRate(96000.0);
    REQUIRE(clock.samplePosition() == 96000);
    REQUIRE(clock.snapshot().elapsedSeconds == Catch::Approx(1.0));
    REQUIRE_FALSE(clock.isPlaying());
}

TEST_CASE("device stop without transport stop does not reset timeline")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(24000);
    REQUIRE(clock.samplePosition() == 24000);
    clock.setSampleRate(48000.0);
    REQUIRE(clock.samplePosition() == 24000);
    REQUIRE(clock.isPlaying());
}

TEST_CASE("unavailable-device interval does not invent timeline motion")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(128);
    const auto frozen = clock.samplePosition();
    for (int i = 0; i < 50; ++i)
        clock.processBlock(0);
    REQUIRE(clock.samplePosition() == frozen);
}

TEST_CASE("play stop return-to-start play ordering is preserved")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    clock.requestPlay();
    clock.processBlock(200);
    clock.requestStop();
    clock.requestReturnToStart();
    clock.requestPlay();
    clock.processBlock(50);
    REQUIRE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 50);
}

TEST_CASE("play then return-to-start keeps playing from zero")
{
    TransportClock clock;
    clock.setSampleRate(44100.0);
    clock.requestPlay();
    clock.processBlock(441);
    clock.requestReturnToStart();
    clock.processBlock(10);
    REQUIRE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 10);
}

TEST_CASE("rapid repeated identical commands do not change semantics")
{
    TransportClock clock;
    clock.setSampleRate(48000.0);
    for (int i = 0; i < 8; ++i)
        clock.requestPlay();
    clock.processBlock(10);
    REQUIRE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 10);

    for (int i = 0; i < 8; ++i)
        clock.requestStop();
    clock.processBlock(10);
    REQUIRE_FALSE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 10);

    for (int i = 0; i < 8; ++i)
        clock.requestReturnToStart();
    clock.processBlock(0);
    REQUIRE_FALSE(clock.isPlaying());
    REQUIRE(clock.samplePosition() == 0);
}

TEST_CASE("transport snapshot never reports negative position")
{
    TransportClock clock;
    const auto snap = clock.snapshot();
    REQUIRE(snap.samplePosition >= 0);
    REQUIRE(snap.elapsedSeconds >= 0.0);
    REQUIRE(snap.sampleRate >= 0.0);
    REQUIRE(std::string(essekstudio::engine::toString(snap.state)) == "Stopped");
}

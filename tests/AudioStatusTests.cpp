#include <essekstudio/engine/AudioStatus.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

TEST_CASE("device runtime states have stable labels")
{
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::noDevice)) == "No device");
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::starting)) == "Starting");
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::running)) == "Running");
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::stopped)) == "Stopped");
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::error)) == "Error");
}

TEST_CASE("audio status defaults to a safe idle snapshot")
{
    const essekstudio::engine::AudioStatus status;
    REQUIRE(status.state == essekstudio::engine::DeviceRuntimeState::noDevice);
    REQUIRE_FALSE(status.toneEnabled);
    REQUIRE(status.sampleRate == 0.0);
    REQUIRE(status.bufferSize == 0);
    REQUIRE(status.cpuUsage == 0.0);
    REQUIRE(status.xrunCount == 0);
    REQUIRE(status.outputPeak == 0.0f);
}

#include <essekstudio/engine/AudioStatus.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

TEST_CASE("device runtime states have stable labels")
{
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::noDevice)) == "No device");
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::starting)) == "Starting");
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::running)) == "Running");
    REQUIRE(std::string(essekstudio::engine::toString(essekstudio::engine::DeviceRuntimeState::stopping)) == "Stopping");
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
    REQUIRE(status.transport.state == essekstudio::engine::TransportState::stopped);
    REQUIRE(status.transport.samplePosition == 0);
    REQUIRE(status.transport.elapsedSeconds == 0.0);
}

TEST_CASE("open and close attempts map to non-contradictory device states")
{
    using essekstudio::engine::DeviceRuntimeState;
    REQUIRE(essekstudio::engine::deviceStateAfterOpenAttempt(true, false) == DeviceRuntimeState::starting);
    REQUIRE(essekstudio::engine::deviceStateAfterOpenAttempt(false, false) == DeviceRuntimeState::noDevice);
    REQUIRE(essekstudio::engine::deviceStateAfterOpenAttempt(false, true) == DeviceRuntimeState::error);
    REQUIRE(essekstudio::engine::deviceStateAfterClose(false) == DeviceRuntimeState::stopped);
    REQUIRE(essekstudio::engine::deviceStateAfterClose(true) == DeviceRuntimeState::error);
    REQUIRE(essekstudio::engine::deviceStateImpliesOpenDevice(DeviceRuntimeState::running));
    REQUIRE(essekstudio::engine::deviceStateImpliesOpenDevice(DeviceRuntimeState::starting));
    REQUIRE_FALSE(essekstudio::engine::deviceStateImpliesOpenDevice(DeviceRuntimeState::stopped));
    REQUIRE_FALSE(essekstudio::engine::deviceStateImpliesOpenDevice(DeviceRuntimeState::noDevice));
    REQUIRE_FALSE(essekstudio::engine::deviceStateImpliesOpenDevice(DeviceRuntimeState::error));
}

TEST_CASE("successful recovery after a failed open maps to starting and is not an error")
{
    using essekstudio::engine::DeviceRuntimeState;
    REQUIRE(essekstudio::engine::deviceStateAfterOpenAttempt(false, true) == DeviceRuntimeState::error);
    REQUIRE(essekstudio::engine::deviceStateAfterOpenAttempt(true, true) == DeviceRuntimeState::starting);
    REQUIRE(essekstudio::engine::deviceStateImpliesOpenDevice(DeviceRuntimeState::starting));
}

TEST_CASE("xrun count can be published without implying an open device")
{
    essekstudio::engine::AudioStatus status;
    status.state = essekstudio::engine::DeviceRuntimeState::stopped;
    status.xrunCount = 4;
    REQUIRE(status.xrunCount == 4);
    REQUIRE_FALSE(essekstudio::engine::deviceStateImpliesOpenDevice(status.state));
}

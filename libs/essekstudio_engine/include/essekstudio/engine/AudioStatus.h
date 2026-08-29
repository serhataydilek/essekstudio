#pragma once

#include <essekstudio/engine/TransportClock.h>

#include <cstdint>
#include <string>

namespace essekstudio::engine {

enum class DeviceRuntimeState
{
    noDevice,
    starting,
    running,
    stopping,
    stopped,
    error
};

struct AudioStatus
{
    DeviceRuntimeState state {DeviceRuntimeState::noDevice};
    bool toneEnabled {false};
    std::string deviceName;
    std::string deviceType;
    double sampleRate {0.0};
    int bufferSize {0};
    double cpuUsage {0.0};
    int xrunCount {0};
    float outputPeak {0.0f};
    std::string errorMessage;
    std::string preferencesPath;
    std::string compileError;
    std::string projectStatus;
    std::uint64_t snapshotGeneration {0};
    int preparedClipCount {0};
    int samplerSourceCount {0};
    int samplerVoiceCount {0};
    bool liveMidiPlayable {false};
    bool liveMidiInputEnabled {false};
    bool liveMidiInputUnavailable {false};
    std::uint64_t liveMidiActivity {0};
    std::string liveMidiDeviceName;
    TransportSnapshot transport {};
};

[[nodiscard]] const char* toString(DeviceRuntimeState state) noexcept;

[[nodiscard]] DeviceRuntimeState deviceStateAfterOpenAttempt(bool deviceOpen, bool hadError) noexcept;
[[nodiscard]] DeviceRuntimeState deviceStateAfterClose(bool hadError) noexcept;
[[nodiscard]] bool deviceStateImpliesOpenDevice(DeviceRuntimeState state) noexcept;

}

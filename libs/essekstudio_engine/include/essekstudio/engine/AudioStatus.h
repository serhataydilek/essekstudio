#pragma once

#include <string>

namespace essekstudio::engine {

enum class DeviceRuntimeState
{
    noDevice,
    starting,
    running,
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
};

[[nodiscard]] const char* toString(DeviceRuntimeState state) noexcept;

}

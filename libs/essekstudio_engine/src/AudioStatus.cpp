#include <essekstudio/engine/AudioStatus.h>

namespace essekstudio::engine {

const char* toString(DeviceRuntimeState state) noexcept
{
    switch (state)
    {
        case DeviceRuntimeState::noDevice: return "No device";
        case DeviceRuntimeState::starting: return "Starting";
        case DeviceRuntimeState::running:  return "Running";
        case DeviceRuntimeState::stopped:  return "Stopped";
        case DeviceRuntimeState::error:    return "Error";
    }

    return "Unknown";
}

}

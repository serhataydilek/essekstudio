#include <essekstudio/engine/AudioStatus.h>

namespace essekstudio::engine {

const char* toString(DeviceRuntimeState state) noexcept
{
    switch (state)
    {
        case DeviceRuntimeState::noDevice:  return "No device";
        case DeviceRuntimeState::starting:  return "Starting";
        case DeviceRuntimeState::running:   return "Running";
        case DeviceRuntimeState::stopping:  return "Stopping";
        case DeviceRuntimeState::stopped:   return "Stopped";
        case DeviceRuntimeState::error:     return "Error";
    }

    return "Unknown";
}

DeviceRuntimeState deviceStateAfterOpenAttempt(bool deviceOpen, bool hadError) noexcept
{
    if (deviceOpen)
        return DeviceRuntimeState::starting;

    return hadError ? DeviceRuntimeState::error : DeviceRuntimeState::noDevice;
}

DeviceRuntimeState deviceStateAfterClose(bool hadError) noexcept
{
    return hadError ? DeviceRuntimeState::error : DeviceRuntimeState::stopped;
}

bool deviceStateImpliesOpenDevice(DeviceRuntimeState state) noexcept
{
    return state == DeviceRuntimeState::starting || state == DeviceRuntimeState::running;
}

}

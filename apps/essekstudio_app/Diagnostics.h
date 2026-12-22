#pragma once

#include <juce_core/juce_core.h>

namespace essekstudio::app {

// A log file and, after a crash, a crash report. Both stay on this computer.
[[nodiscard]] juce::File logFolder();
void startDiagnostics(const juce::String& applicationName, const juce::String& version);
void stopDiagnostics();
void logLine(const juce::String& text);

}

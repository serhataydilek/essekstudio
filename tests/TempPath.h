#pragma once

#include <juce_core/juce_core.h>

namespace essekstudio::tests {

// Tests may run in several processes at once. File::getNonexistentChildFile() only picks a name
// that is free at that moment, so two processes can choose the same one. A random name cannot clash.
inline juce::File uniqueTempPath(const juce::String& stem, const juce::String& extension = {})
{
    return juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile(stem + "-" + juce::Uuid().toString() + extension);
}

} // namespace essekstudio::tests

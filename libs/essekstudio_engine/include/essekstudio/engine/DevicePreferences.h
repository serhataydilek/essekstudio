#pragma once

#include <juce_core/juce_core.h>

#include <memory>

namespace essekstudio::engine {

class DevicePreferences final
{
public:
    DevicePreferences() = delete;

    [[nodiscard]] static juce::File file();
    [[nodiscard]] static std::unique_ptr<juce::XmlElement> load();
    [[nodiscard]] static std::unique_ptr<juce::XmlElement> load(const juce::File& file);
    static bool save(const juce::XmlElement& xml);
    static bool save(const juce::XmlElement& xml, const juce::File& file);

private:
    static void stripMidi(juce::XmlElement& xml);
};

}

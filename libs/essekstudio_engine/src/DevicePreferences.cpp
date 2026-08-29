#include <essekstudio/engine/DevicePreferences.h>

namespace essekstudio::engine {

juce::File DevicePreferences::file()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("essekstudio")
        .getChildFile("audio-device.xml");
}

void DevicePreferences::stripMidi(juce::XmlElement& xml)
{
    for (auto* child = xml.getFirstChildElement(); child != nullptr;)
    {
        auto* next = child->getNextElement();
        if (child->hasTagName("MIDIINPUT"))
            xml.removeChildElement(child, true);
        child = next;
    }

    xml.removeAttribute("defaultMidiOutput");
    xml.removeAttribute("defaultMidiOutputDevice");
}

std::unique_ptr<juce::XmlElement> DevicePreferences::load()
{
    return load(file());
}

std::unique_ptr<juce::XmlElement> DevicePreferences::load(const juce::File& file)
{
    if (!file.existsAsFile())
        return nullptr;

    auto xml = juce::XmlDocument::parse(file);
    if (xml == nullptr || !xml->hasTagName("DEVICESETUP"))
        return nullptr;

    stripMidi(*xml);
    return xml;
}

bool DevicePreferences::save(const juce::XmlElement& xml)
{
    return save(xml, file());
}

bool DevicePreferences::save(const juce::XmlElement& xml, const juce::File& file)
{
    if (!file.getParentDirectory().createDirectory())
        return false;

    juce::XmlElement copy(xml);
    stripMidi(copy);
    return copy.writeTo(file);
}

}

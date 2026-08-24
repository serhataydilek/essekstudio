#include <essekstudio/engine/DevicePreferences.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("device preferences path is under local app data, not a project file")
{
    const auto file = essekstudio::engine::DevicePreferences::file();
    REQUIRE(file.getFileName() == "audio-device.xml");
    REQUIRE(file.getParentDirectory().getFileName() == "essekstudio");

    const auto appData = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
    REQUIRE(file.isAChildOf(appData));
    REQUIRE_FALSE(file.getFullPathName().containsIgnoreCase(".essekstudio"));
    REQUIRE(file.getFullPathName().containsIgnoreCase("essekstudio"));
}

TEST_CASE("missing or invalid preference files load as empty")
{
    const auto missing = juce::File::createTempFile("missing-audio-device");
    missing.deleteFile();
    REQUIRE(essekstudio::engine::DevicePreferences::load(missing) == nullptr);

    const auto garbage = juce::File::createTempFile("garbage-audio-device");
    REQUIRE(garbage.replaceWithText("not xml at all"));
    REQUIRE(essekstudio::engine::DevicePreferences::load(garbage) == nullptr);
    garbage.deleteFile();
}

TEST_CASE("corrupt xml and wrong root tag fail safely without throwing")
{
    const auto truncated = juce::File::createTempFile("truncated-audio-device");
    REQUIRE(truncated.replaceWithText("<<<<<< not-xml & unclosed"));
    REQUIRE(essekstudio::engine::DevicePreferences::load(truncated) == nullptr);
    truncated.deleteFile();

    const auto wrongRoot = juce::File::createTempFile("wrong-root-audio-device");
    REQUIRE(wrongRoot.replaceWithText("<NOTSETUP deviceType=\"Windows Audio\"/>"));
    REQUIRE(essekstudio::engine::DevicePreferences::load(wrongRoot) == nullptr);
    wrongRoot.deleteFile();
}

TEST_CASE("valid device setup xml round-trips and midi is stripped")
{
    juce::XmlElement xml("DEVICESETUP");
    xml.setAttribute("deviceType", "Windows Audio");
    xml.setAttribute("audioOutputDeviceName", "Speakers");
    xml.setAttribute("audioDeviceRate", "48000.0");
    xml.setAttribute("audioDeviceBufferSize", "480");
    xml.setAttribute("defaultMidiOutput", "MIDI Out");
    xml.setAttribute("defaultMidiOutputDevice", "midi-id");
    xml.createNewChildElement("MIDIINPUT")->setAttribute("name", "Controller");

    const auto file = juce::File::createTempFile("audio-device");
    REQUIRE(essekstudio::engine::DevicePreferences::save(xml, file));

    const auto loaded = essekstudio::engine::DevicePreferences::load(file);
    REQUIRE(loaded != nullptr);
    REQUIRE(loaded->hasTagName("DEVICESETUP"));
    REQUIRE(loaded->getStringAttribute("deviceType") == "Windows Audio");
    REQUIRE(loaded->getStringAttribute("audioOutputDeviceName") == "Speakers");
    REQUIRE(loaded->getStringAttribute("audioDeviceRate") == "48000.0");
    REQUIRE(loaded->getStringAttribute("audioDeviceBufferSize") == "480");
    REQUIRE_FALSE(loaded->hasAttribute("defaultMidiOutput"));
    REQUIRE_FALSE(loaded->hasAttribute("defaultMidiOutputDevice"));
    REQUIRE(loaded->getChildByName("MIDIINPUT") == nullptr);

    file.deleteFile();
}

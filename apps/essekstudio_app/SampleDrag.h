#pragma once

#include <essekstudio/engine/SampleWorkflow.h>

#include <juce_gui_basics/juce_gui_basics.h>

namespace essekstudio::app {

inline constexpr const char* sampleDragTypeId = "essekstudio.sample";
inline constexpr const char* midiDragTypeId = "essekstudio.midi";

[[nodiscard]] inline juce::var makeSampleDragDescription(const engine::SampleSource& source)
{
    auto* object = new juce::DynamicObject();
    object->setProperty("type", sampleDragTypeId);
    if (source.kind == engine::SampleSource::Kind::ProjectAsset)
    {
        object->setProperty("kind", "asset");
        object->setProperty("assetId", juce::String::fromUTF8(source.assetId.value.c_str()));
    }
    else
    {
        object->setProperty("kind", "file");
        object->setProperty("path", juce::String::fromUTF8(source.filesystemPath.c_str()));
    }
    return juce::var(object);
}

[[nodiscard]] inline bool parseSampleDragDescription(const juce::var& description, engine::SampleSource& source)
{
    auto* object = description.getDynamicObject();
    if (object == nullptr)
        return false;
    if (object->getProperty("type").toString() != sampleDragTypeId)
        return false;

    const auto kind = object->getProperty("kind").toString();
    if (kind == "asset")
    {
        source = engine::projectAssetSampleSource(
            core::EntityId {object->getProperty("assetId").toString().toStdString()});
        return !source.assetId.empty();
    }
    if (kind == "file")
    {
        source = engine::filesystemSampleSource(object->getProperty("path").toString().toStdString());
        return !source.filesystemPath.empty();
    }
    return false;
}

[[nodiscard]] inline juce::var makeMidiFileDragDescription(const std::string& path)
{
    auto* object = new juce::DynamicObject();
    object->setProperty("type", midiDragTypeId);
    object->setProperty("kind", "file");
    object->setProperty("path", juce::String::fromUTF8(path.c_str()));
    return juce::var(object);
}

[[nodiscard]] inline bool parseMidiFileDragDescription(const juce::var& description, std::string& path)
{
    auto* object = description.getDynamicObject();
    if (object == nullptr)
        return false;
    if (object->getProperty("type").toString() != midiDragTypeId)
        return false;
    if (object->getProperty("kind").toString() != "file")
        return false;
    path = object->getProperty("path").toString().toStdString();
    return !path.empty();
}

} // namespace essekstudio::app

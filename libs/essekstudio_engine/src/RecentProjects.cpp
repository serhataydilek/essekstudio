#include <essekstudio/engine/RecentProjects.h>

#include <algorithm>

namespace essekstudio::engine {

RecentProjects::RecentProjects(juce::File listFile)
    : file(std::move(listFile))
{
    reload();
}

juce::File RecentProjects::defaultFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("essekstudio")
        .getChildFile("recent-projects.json");
}

void RecentProjects::reload()
{
    entries.clear();
    const auto parsed = juce::JSON::parse(file.loadFileAsString());
    if (const auto* items = parsed.getArray())
        for (const auto& item : *items)
            if (item.isString() && static_cast<int>(entries.size()) < maxRecentProjects)
                entries.push_back(item.toString().toStdString());
}

void RecentProjects::add(const std::string& projectDirectory)
{
    if (projectDirectory.empty())
        return;
    reload(); // another window may have changed the list
    entries.erase(std::remove(entries.begin(), entries.end(), projectDirectory), entries.end());
    entries.insert(entries.begin(), projectDirectory);
    if (static_cast<int>(entries.size()) > maxRecentProjects)
        entries.resize(static_cast<std::size_t>(maxRecentProjects));
    save();
}

void RecentProjects::remove(const std::string& projectDirectory)
{
    reload();
    entries.erase(std::remove(entries.begin(), entries.end(), projectDirectory), entries.end());
    save();
}

void RecentProjects::save() const
{
    juce::Array<juce::var> items;
    for (const auto& entry : entries)
        items.add(juce::String::fromUTF8(entry.c_str()));
    file.getParentDirectory().createDirectory();
    file.replaceWithText(juce::JSON::toString(juce::var(items)));
}

}

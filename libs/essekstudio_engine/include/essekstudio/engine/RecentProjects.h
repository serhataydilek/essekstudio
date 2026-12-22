#pragma once

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace essekstudio::engine {

inline constexpr int maxRecentProjects = 10;

// Newest-first list of project folders, kept in one small file on this computer.
class RecentProjects final
{
public:
    explicit RecentProjects(juce::File listFile);

    [[nodiscard]] const std::vector<std::string>& list() const noexcept { return entries; }
    void add(const std::string& projectDirectory);
    void remove(const std::string& projectDirectory);

    [[nodiscard]] static juce::File defaultFile();

private:
    void reload();
    void save() const;

    juce::File file;
    std::vector<std::string> entries;
};

}

#pragma once

#include <essekstudio/core/ProjectDocument.h>

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace essekstudio::engine {

inline constexpr const char* projectVersionsFolder = "backups";
inline constexpr int maxProjectVersions = 10;

struct ProjectIoResult
{
    bool ok {false};
    std::string error;
    core::ProjectDocument document;
};

[[nodiscard]] std::string resolveAssetPath(const std::string& projectDirectory, const std::string& storedPath);
[[nodiscard]] std::string storedAssetPath(const std::string& projectDirectory, const std::string& sourcePath);
[[nodiscard]] std::string serializeProjectJson(const core::ProjectDocument& document,
                                               const std::string& projectDirectory = {});
[[nodiscard]] ProjectIoResult parseProjectJson(const std::string& jsonText, const std::string& projectDirectory);
[[nodiscard]] ProjectIoResult loadProject(const std::string& projectDirectory);
[[nodiscard]] ProjectIoResult saveProject(const std::string& projectDirectory, const core::ProjectDocument& document);

// Reads a project file that does not have to be named project.json. Relative sample paths resolve
// against projectDirectory.
[[nodiscard]] ProjectIoResult loadProjectFile(const juce::File& file, const std::string& projectDirectory);
// Writes beside the destination and then swaps, so the old file survives a failed write.
[[nodiscard]] bool writeFileAtomically(const juce::File& destination, const std::string& text, std::string& error);

// saveProject() keeps the project files it replaces, up to maxProjectVersions of them.
struct ProjectVersion
{
    juce::File file;
    juce::Time savedAt;
};
[[nodiscard]] std::vector<ProjectVersion> listProjectVersions(const std::string& projectDirectory); // newest first
[[nodiscard]] ProjectIoResult loadProjectVersion(const std::string& projectDirectory, const ProjectVersion& version);

// Turns what the user typed or picked in a save dialog into the project folder to use.
[[nodiscard]] juce::File projectFolderFromChoice(const juce::File& chosen);

}

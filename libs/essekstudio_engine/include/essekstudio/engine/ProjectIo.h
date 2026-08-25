#pragma once

#include <essekstudio/core/ProjectDocument.h>

#include <string>

namespace essekstudio::engine {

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

}

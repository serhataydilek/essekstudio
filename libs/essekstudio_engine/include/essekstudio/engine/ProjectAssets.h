#pragma once

#include <essekstudio/core/ProjectDocument.h>

#include <string>
#include <vector>

namespace essekstudio::engine {

inline constexpr const char* projectSamplesFolder = "samples";

struct CollectAssetsResult
{
    int copied {0};
    std::vector<std::string> failed; // file names that are missing or could not be copied
};

// Copies every sample that lives outside targetDirectory into its samples folder and points the
// document at the copies. currentDirectory is where relative paths in the document resolve today.
// A sample that cannot be copied keeps a path to its original place.
CollectAssetsResult collectProjectAssets(core::ProjectDocument& document,
                                         const std::string& currentDirectory,
                                         const std::string& targetDirectory);

struct RelocateAssetResult
{
    bool ok {false};
    std::string error;
    std::vector<core::EntityId> relinked;
};

// Points a missing sample at a file the user chose, then relinks other missing samples found in the
// same folder. Those must match by name, length, rate and channels, so no wrong sound slips in.
RelocateAssetResult relocateAsset(core::ProjectDocument& document,
                                  const core::EntityId& assetId,
                                  const std::string& chosenFile);

// A copy of the document that no longer depends on which folder it is opened from.
[[nodiscard]] core::ProjectDocument withAbsoluteAssetPaths(const core::ProjectDocument& document,
                                                           const std::string& projectDirectory);

}

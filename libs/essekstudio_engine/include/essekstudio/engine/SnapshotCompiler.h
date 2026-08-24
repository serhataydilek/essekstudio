#pragma once

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/PreparedAsset.h>

#include <string>
#include <unordered_map>

namespace essekstudio::engine {

struct CompileResult
{
    bool ok {false};
    EngineSnapshot snapshot;
    std::string error;
    std::string warning;
};

[[nodiscard]] CompileResult compileSnapshot(const core::ProjectDocument& document,
                                            const std::unordered_map<std::string, PreparedAsset>& preparedAssets,
                                            double renderSampleRate,
                                            std::uint64_t generation);

}

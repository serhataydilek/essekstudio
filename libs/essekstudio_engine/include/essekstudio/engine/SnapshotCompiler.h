#pragma once

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/PreparedAsset.h>

#include <essekstudio/engine/PluginRuntimeHost.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace essekstudio::engine {

struct SamplerTriggerSpec
{
    core::EntityId assetId;
    std::int64_t startSample {0};
};

struct SamplerCompileInput
{
    std::vector<core::EntityId> sourceAssetIds;
    std::vector<SamplerTriggerSpec> triggers;
};

struct PatternCompileInput
{
    const core::Pattern* pattern {nullptr};
    std::int64_t milliBpm {core::defaultMilliBpm};
    std::int64_t milliPercent {core::defaultMilliPercent};
    PlaybackMode mode {PlaybackMode::Pattern};
    const core::PianoRollSequence* pianoRoll {nullptr};
};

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
                                            std::uint64_t generation,
                                            const SamplerCompileInput& sampler = {},
                                            const PatternCompileInput& pattern = {},
                                            PluginRuntimeHost* hosted = nullptr);

}

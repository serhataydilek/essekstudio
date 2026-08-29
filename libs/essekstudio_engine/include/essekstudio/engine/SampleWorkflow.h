#pragma once

#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/ProjectDocument.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace essekstudio::engine {

inline constexpr int arrangementLaneOriginX = 4;
inline constexpr int playlistLaneOriginX = 8;
inline constexpr double defaultArrangementPixelsPerSecond = 80.0;

struct SampleSource
{
    enum class Kind
    {
        FilesystemFile,
        ProjectAsset
    };

    Kind kind {Kind::FilesystemFile};
    std::string filesystemPath;
    core::EntityId assetId;
};

struct SampleDropResult
{
    bool ok {false};
    std::string error;
    core::EntityId assetId;
    core::EntityId createdId;
};

[[nodiscard]] bool isSupportedAudioFileName(std::string_view name) noexcept;
[[nodiscard]] bool isSupportedAudioPath(const std::string& path);

[[nodiscard]] SampleSource filesystemSampleSource(std::string path);
[[nodiscard]] SampleSource projectAssetSampleSource(core::EntityId assetId);

[[nodiscard]] SampleDropResult importFilesystemAsset(core::ProjectDocument& document, const std::string& path);
[[nodiscard]] SampleDropResult dropSampleToSelectedPattern(core::ProjectDocument& document, const SampleSource& source);
[[nodiscard]] SampleDropResult dropSampleToArrangement(core::ProjectDocument& document,
                                                       const SampleSource& source,
                                                       std::int64_t timelineStartTicks);

[[nodiscard]] std::int64_t timelineTicksFromArrangementX(int x, int originX, double pixelsPerSecond) noexcept;
[[nodiscard]] core::MusicalTick musicalTicksFromArrangementX(int x,
                                                             int originX,
                                                             double pixelsPerSecond,
                                                             std::int64_t milliBpm) noexcept;

} // namespace essekstudio::engine

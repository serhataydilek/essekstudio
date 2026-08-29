#pragma once

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/HostPlayHead.h>
#include <essekstudio/engine/PluginRuntimeHost.h>
#include <essekstudio/engine/PreparedAsset.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace essekstudio::engine {

inline constexpr int exportChannelCount = 2;
inline constexpr int exportBitsPerSample = 24;
inline constexpr int defaultOfflineBlockSize = 512;
inline constexpr double minExportSampleRate = 8000.0;
inline constexpr double maxExportSampleRate = 192000.0;

enum class OfflineExportFault
{
    none,
    failTempCreate,
    failWriter,
    failReplace
};

struct OfflineRenderConfig
{
    std::int64_t startTicks {0};
    std::int64_t endTicks {0};
    double sampleRate {48000.0};
    int blockSize {defaultOfflineBlockSize};
    std::optional<core::Pattern> pattern;
    std::int64_t milliBpm {core::defaultMilliBpm};
    std::int64_t milliPercent {core::defaultMilliPercent};
    PlaybackMode mode {PlaybackMode::Pattern};
    std::optional<core::PianoRollSequence> pianoRoll;
};

struct OfflineRenderBuffers
{
    std::vector<float> left;
    std::vector<float> right;
};

struct OfflineRenderResult
{
    bool ok {false};
    bool cancelled {false};
    std::string error;
    std::string warning;
    std::int64_t frameCount {0};
    double sampleRate {0.0};
    int channelCount {0};
    int bitsPerSample {0};
};

using OfflineProgressCallback = std::function<void(std::int64_t renderedFrames, std::int64_t totalFrames)>;

[[nodiscard]] bool isSupportedExportSampleRate(double sampleRate) noexcept;
[[nodiscard]] std::int64_t integerExportSampleRate(double sampleRate) noexcept;
[[nodiscard]] bool convertExportRange(std::int64_t startTicks,
                                      std::int64_t endTicks,
                                      std::int64_t sampleRate,
                                      std::int64_t& startSample,
                                      std::int64_t& frameCount,
                                      std::string& error);

[[nodiscard]] OfflineRenderResult renderOfflineToBuffers(const EngineSnapshot& snapshot,
                                                         std::int64_t startSample,
                                                         std::int64_t frameCount,
                                                         int blockSize,
                                                         OfflineRenderBuffers& out,
                                                         const std::atomic<bool>* cancelFlag = nullptr,
                                                         OfflineProgressCallback progress = {},
                                                         PluginRuntimeHost* hosted = nullptr);

[[nodiscard]] OfflineRenderResult renderProjectOffline(const core::ProjectDocument& document,
                                                       const std::unordered_map<std::string, PreparedAsset>& preparedAssets,
                                                       const OfflineRenderConfig& config,
                                                       OfflineRenderBuffers& out,
                                                       const std::atomic<bool>* cancelFlag = nullptr,
                                                       OfflineProgressCallback progress = {},
                                                       HostedProcessorFactory* hostedFactory = nullptr);

[[nodiscard]] OfflineRenderResult exportOfflineWav(const core::ProjectDocument& document,
                                                   const std::string& projectDirectory,
                                                   const OfflineRenderConfig& config,
                                                   const std::string& destinationPath,
                                                   const std::atomic<bool>* cancelFlag = nullptr,
                                                   OfflineProgressCallback progress = {},
                                                   OfflineExportFault fault = OfflineExportFault::none,
                                                   HostedProcessorFactory* hostedFactory = nullptr);

}

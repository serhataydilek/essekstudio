#pragma once

#include <essekstudio/core/EntityId.h>
#include <essekstudio/engine/PreparedAsset.h>

#include <string>

namespace essekstudio::engine {

struct WavDecodeResult
{
    bool ok {false};
    PreparedAsset asset;
    std::string error;
};

[[nodiscard]] WavDecodeResult decodeWavFile(const std::string& path, const core::EntityId& assetId);

}

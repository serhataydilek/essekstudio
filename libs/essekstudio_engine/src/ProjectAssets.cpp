#include <essekstudio/engine/ProjectAssets.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/WavDecoder.h>

#include <juce_core/juce_core.h>

#include <cmath>

namespace essekstudio::engine {
namespace {

[[nodiscard]] juce::File fileAt(const std::string& path)
{
    return juce::File(juce::String::fromUTF8(path.c_str()));
}

[[nodiscard]] std::string pathOf(const juce::File& file)
{
    return file.getFullPathName().toStdString();
}

[[nodiscard]] juce::File resolve(const std::string& directory, const std::string& stored)
{
    const auto path = resolveAssetPath(directory, stored);
    return juce::File::isAbsolutePath(juce::String::fromUTF8(path.c_str())) ? fileAt(path) : juce::File();
}

// Finds a free name, or a file that already holds the same sound.
[[nodiscard]] juce::File destinationFor(const juce::File& source, const juce::File& folder, bool& alreadyThere)
{
    alreadyThere = false;
    for (int copy = 1;; ++copy)
    {
        const auto name = copy == 1 ? source.getFileName()
                                    : source.getFileNameWithoutExtension() + " " + juce::String(copy)
                                          + source.getFileExtension();
        const auto candidate = folder.getChildFile(name);
        if (!candidate.exists())
            return candidate;
        if (candidate.hasIdenticalContentTo(source))
        {
            alreadyThere = true;
            return candidate;
        }
    }
}

// Copies through a temporary name, so an interrupted copy is never mistaken for the sample.
[[nodiscard]] bool copySafely(const juce::File& source, const juce::File& destination)
{
    const auto partial = destination.getSiblingFile(destination.getFileName() + ".part");
    if (source.copyFileTo(partial) && partial.getSize() == source.getSize() && partial.moveFileTo(destination))
        return true;
    partial.deleteFile();
    return false;
}

} // namespace

CollectAssetsResult collectProjectAssets(core::ProjectDocument& document,
                                         const std::string& currentDirectory,
                                         const std::string& targetDirectory)
{
    CollectAssetsResult result;
    const auto target = fileAt(targetDirectory);
    const auto folder = target.getChildFile(projectSamplesFolder);

    std::vector<core::EntityId> ids;
    for (const auto& asset : document.assets())
        ids.push_back(asset.id);

    for (const auto& id : ids)
    {
        auto* asset = document.findAsset(id);
        if (asset->sourcePath.empty())
            continue;

        const auto source = resolve(currentDirectory, asset->sourcePath);
        if (!source.existsAsFile())
        {
            result.failed.push_back(asset->originalFileName);
            if (source != juce::File() && currentDirectory != targetDirectory)
                asset->sourcePath = pathOf(source);
            continue;
        }

        if (source.isAChildOf(target))
        {
            asset->sourcePath = storedAssetPath(targetDirectory, pathOf(source));
            continue;
        }

        bool alreadyThere = false;
        const auto ready = folder.createDirectory().wasOk();
        const auto destination = destinationFor(source, folder, alreadyThere);
        if (!ready || (!alreadyThere && !copySafely(source, destination)))
        {
            result.failed.push_back(asset->originalFileName);
            asset->sourcePath = pathOf(source);
            continue;
        }

        if (!alreadyThere)
            ++result.copied;
        asset->sourcePath = storedAssetPath(targetDirectory, pathOf(destination));
    }
    return result;
}

RelocateAssetResult relocateAsset(core::ProjectDocument& document,
                                  const core::EntityId& assetId,
                                  const std::string& chosenFile)
{
    RelocateAssetResult result;
    auto* chosen = document.findAsset(assetId);
    if (chosen == nullptr)
    {
        result.error = "project asset does not exist";
        return result;
    }

    const auto file = fileAt(chosenFile);
    const auto decoded = decodeWavFile(chosenFile, assetId);
    if (!decoded.ok)
    {
        result.error = decoded.error.empty() ? "audio file could not be read" : decoded.error;
        return result;
    }

    const auto link = [&](core::AudioAsset& asset, const juce::File& source, const PreparedAsset& audio)
    {
        asset.sourcePath = pathOf(source);
        asset.sourceSampleRate = audio.sourceSampleRate;
        asset.sourceChannelCount = audio.channelCount;
        asset.sourceFrameCount = audio.frameCount;
        asset.missing = false;
        result.relinked.push_back(asset.id);
    };
    link(*chosen, file, decoded.asset);

    std::vector<core::EntityId> missing;
    for (const auto& asset : document.assets())
        if (asset.missing)
            missing.push_back(asset.id);

    for (const auto& id : missing)
    {
        auto* asset = document.findAsset(id);
        if (asset->originalFileName.empty() || asset->sourceFrameCount <= 0)
            continue;
        const auto candidate = file.getSiblingFile(juce::String::fromUTF8(asset->originalFileName.c_str()));
        if (!candidate.existsAsFile())
            continue;
        const auto audio = decodeWavFile(pathOf(candidate), id);
        if (audio.ok
            && audio.asset.frameCount == asset->sourceFrameCount
            && audio.asset.channelCount == asset->sourceChannelCount
            && std::abs(audio.asset.sourceSampleRate - asset->sourceSampleRate) < 0.5)
            link(*asset, candidate, audio.asset);
    }

    result.ok = true;
    return result;
}

core::ProjectDocument withAbsoluteAssetPaths(const core::ProjectDocument& document,
                                             const std::string& projectDirectory)
{
    auto copy = document;
    for (const auto& asset : document.assets())
        if (!asset.sourcePath.empty())
            copy.findAsset(asset.id)->sourcePath = resolveAssetPath(projectDirectory, asset.sourcePath);
    return copy;
}

}

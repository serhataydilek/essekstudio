#pragma once

#include <essekstudio/core/Mixer.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace essekstudio::engine {

struct PluginCatalogEntry
{
    core::MixerFxPluginDescriptor descriptor;
    bool instrument {false};
    bool compatibleEffect {false};
};

class PluginCatalog final
{
public:
    PluginCatalog();
    ~PluginCatalog();

    PluginCatalog(const PluginCatalog&) = delete;
    PluginCatalog& operator=(const PluginCatalog&) = delete;

    void addScanFolder(const std::string& path);
    void scanAsync();
    void scanBlocking();
    [[nodiscard]] bool scanning() const noexcept { return scanningFlag.load(); }
    [[nodiscard]] std::string status() const;
    [[nodiscard]] std::vector<PluginCatalogEntry> effects() const;
    [[nodiscard]] std::vector<PluginCatalogEntry> all() const;
    [[nodiscard]] bool findExact(const core::MixerFxPluginDescriptor& descriptor,
                                 juce::PluginDescription& out) const;
    [[nodiscard]] juce::AudioPluginFormatManager& formats() noexcept { return formatManager; }
    [[nodiscard]] const juce::AudioPluginFormatManager& formats() const noexcept { return formatManager; }

    using ChangedCallback = std::function<void()>;
    void setChangedCallback(ChangedCallback callback);

    static juce::File catalogFile();
    static juce::File deadMansPedalFile();

private:
    void scanOnThread();
    void loadPersisted();
    void savePersisted();
    void rebuildEntries();

    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList known;
    juce::FileSearchPath extraFolders;
    std::vector<PluginCatalogEntry> entries;
    mutable std::mutex mutex;
    std::thread scanThread;
    std::atomic<bool> scanningFlag {false};
    std::atomic<bool> stopFlag {false};
    std::string statusText {"Idle"};
    ChangedCallback changed;
};

[[nodiscard]] core::MixerFxPluginDescriptor descriptorFromDescription(const juce::PluginDescription& description);
[[nodiscard]] bool isCompatibleVst3AudioEffect(const juce::PluginDescription& description);

} // namespace essekstudio::engine

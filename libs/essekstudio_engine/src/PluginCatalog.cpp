#include <essekstudio/engine/PluginCatalog.h>

namespace essekstudio::engine {
namespace {

[[nodiscard]] juce::File catalogDirectory()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("essekstudio");
}

} // namespace

core::MixerFxPluginDescriptor descriptorFromDescription(const juce::PluginDescription& description)
{
    core::MixerFxPluginDescriptor descriptor;
    descriptor.role = description.isInstrument ? core::PluginRole::Instrument : core::PluginRole::AudioEffect;
    descriptor.format = core::pluginFormatVst3;
    descriptor.name = description.name.toStdString();
    descriptor.manufacturer = description.manufacturerName.toStdString();
    descriptor.uniqueId = std::to_string(description.uniqueId);
    descriptor.fileOrIdentifier = description.fileOrIdentifier.toStdString();
    descriptor.identifierString = description.createIdentifierString().toStdString();
    descriptor.version = description.version.toStdString();
    descriptor.descriptiveName = description.descriptiveName.toStdString();
    if (descriptor.descriptiveName.empty())
        descriptor.descriptiveName = descriptor.name;
    return descriptor;
}

bool isCompatibleVst3AudioEffect(const juce::PluginDescription& description)
{
    if (description.pluginFormatName != juce::VST3PluginFormat::getFormatName())
        return false;
    if (description.isInstrument)
        return false;
    return true;
}

juce::File PluginCatalog::catalogFile()
{
    return catalogDirectory().getChildFile("plugin-catalog.xml");
}

juce::File PluginCatalog::deadMansPedalFile()
{
    return catalogDirectory().getChildFile("plugin-scan-failures.txt");
}

PluginCatalog::PluginCatalog()
{
    formatManager.addFormat(std::make_unique<juce::VST3PluginFormat>());
    loadPersisted();
}

PluginCatalog::~PluginCatalog()
{
    stopFlag.store(true);
    if (scanThread.joinable())
        scanThread.join();
}

void PluginCatalog::addScanFolder(const std::string& path)
{
    const juce::File folder(juce::String::fromUTF8(path.c_str()));
    if (!folder.isDirectory())
        return;
    extraFolders.addIfNotAlreadyThere(folder);
}

void PluginCatalog::setChangedCallback(ChangedCallback callback)
{
    std::lock_guard<std::mutex> lock(mutex);
    changed = std::move(callback);
}

std::string PluginCatalog::status() const
{
    std::lock_guard<std::mutex> lock(mutex);
    return statusText;
}

std::vector<PluginCatalogEntry> PluginCatalog::effects() const
{
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<PluginCatalogEntry> out;
    for (const auto& entry : entries)
    {
        if (entry.compatibleEffect)
            out.push_back(entry);
    }
    return out;
}

std::vector<PluginCatalogEntry> PluginCatalog::all() const
{
    std::lock_guard<std::mutex> lock(mutex);
    return entries;
}

bool PluginCatalog::findExact(const core::MixerFxPluginDescriptor& descriptor, juce::PluginDescription& out) const
{
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& type : known.getTypes())
    {
        const auto mapped = descriptorFromDescription(type);
        if (core::pluginDescriptorsMatch(mapped, descriptor) && type.pluginFormatName == juce::VST3PluginFormat::getFormatName())
        {
            out = type;
            return true;
        }
    }
    return false;
}

void PluginCatalog::scanAsync()
{
    if (scanningFlag.exchange(true))
        return;
    stopFlag.store(false);
    if (scanThread.joinable())
        scanThread.join();
    scanThread = std::thread([this] { scanOnThread(); });
}

void PluginCatalog::scanBlocking()
{
    if (scanningFlag.exchange(true))
        return;
    stopFlag.store(false);
    scanOnThread();
}

void PluginCatalog::loadPersisted()
{
    const auto file = catalogFile();
    if (!file.existsAsFile())
        return;
    if (auto xml = juce::XmlDocument::parse(file))
        known.recreateFromXml(*xml);
    rebuildEntries();
}

void PluginCatalog::savePersisted()
{
    catalogDirectory().createDirectory();
    if (auto xml = known.createXml())
        xml->writeTo(catalogFile());
}

void PluginCatalog::rebuildEntries()
{
    entries.clear();
    for (const auto& type : known.getTypes())
    {
        PluginCatalogEntry entry;
        entry.descriptor = descriptorFromDescription(type);
        entry.instrument = type.isInstrument;
        entry.compatibleEffect = isCompatibleVst3AudioEffect(type);
        entries.push_back(std::move(entry));
    }
}

void PluginCatalog::scanOnThread()
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        statusText = "Scanning VST3...";
    }

    auto* format = formatManager.getFormat(0);
    if (format == nullptr)
    {
        std::lock_guard<std::mutex> lock(mutex);
        statusText = "VST3 format unavailable";
        scanningFlag.store(false);
        return;
    }

    juce::FileSearchPath paths = format->getDefaultLocationsToSearch();
    for (int i = 0; i < extraFolders.getNumPaths(); ++i)
        paths.addIfNotAlreadyThere(extraFolders[i]);

    juce::KnownPluginList scanned;
    juce::PluginDirectoryScanner scanner(scanned,
                                         *format,
                                         paths,
                                         true,
                                         deadMansPedalFile(),
                                         false);
    juce::String name;
    while (!stopFlag.load() && scanner.scanNextFile(true, name))
    {
        std::lock_guard<std::mutex> lock(mutex);
        statusText = "Scanning " + name.toStdString();
    }

    const auto failed = scanner.getFailedFiles();
    {
        std::lock_guard<std::mutex> lock(mutex);
        known.clear();
        for (const auto& type : scanned.getTypes())
        {
            if (type.pluginFormatName == juce::VST3PluginFormat::getFormatName())
                known.addType(type);
        }
        rebuildEntries();
        std::size_t effectCount = 0;
        for (const auto& entry : entries)
        {
            if (entry.compatibleEffect)
                ++effectCount;
        }
        if (failed.isEmpty())
            statusText = "Found " + std::to_string(effectCount) + " VST3 effects";
        else
            statusText = std::to_string(failed.size()) + " plugin(s) failed to scan";
        savePersisted();
    }

    scanningFlag.store(false);
    ChangedCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex);
        callback = changed;
    }
    if (callback)
        callback();
}

} // namespace essekstudio::engine

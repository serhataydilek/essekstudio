#include "BrowserComponent.h"
#include "SampleDrag.h"

#include <essekstudio/engine/MidiImport.h>

#include <memory>

namespace essekstudio::app {
namespace {

const auto browserFace = juce::Colour(0xff14171b);
const auto browserBorder = juce::Colour(0xff2c3138);
const auto sectionFill = juce::Colour(0xff1a1d22);
const auto missingColour = juce::Colour(0xffd08080);

[[nodiscard]] juce::String shortenPath(const juce::File& folder)
{
    auto text = folder.getFullPathName();
    if (text.length() > 42)
        return "..." + text.substring(text.length() - 39);
    return text;
}

} // namespace

BrowserComponent::AssetListModel::AssetListModel(BrowserComponent& ownerComponent)
    : owner(ownerComponent)
{
}

int BrowserComponent::AssetListModel::getNumRows()
{
    return static_cast<int>(visible.size());
}

void BrowserComponent::AssetListModel::paintListBoxItem(int row,
                                                           juce::Graphics& graphics,
                                                           int width,
                                                           int height,
                                                           bool selected)
{
    if (row < 0 || row >= static_cast<int>(visible.size()))
        return;
    graphics.fillAll(selected ? juce::Colour(0xff2a4a3a) : sectionFill);
    graphics.setColour(missing[static_cast<std::size_t>(row)] ? missingColour : juce::Colours::white);
    graphics.setFont(12.0f);
    graphics.drawText(labels[static_cast<std::size_t>(row)],
                       6,
                       0,
                       width - 12,
                       height,
                       juce::Justification::centredLeft);
}

juce::var BrowserComponent::AssetListModel::getDragSourceDescription(const juce::SparseSet<int>& rows)
{
    if (rows.size() <= 0)
        return {};
    const auto row = rows[0];
    if (row < 0 || row >= static_cast<int>(visible.size()))
        return {};
    return makeSampleDragDescription(engine::projectAssetSampleSource(visible[static_cast<std::size_t>(row)]));
}

void BrowserComponent::AssetListModel::rebuild()
{
    visible.clear();
    labels.clear();
    missing.clear();
    for (const auto& asset : owner.document.assets())
    {
        if (asset.id.empty())
            continue;
        auto label = asset.originalFileName.empty() ? juce::String("asset")
                                                    : juce::String::fromUTF8(asset.originalFileName.c_str());
        if (asset.missing)
            label += " (missing)";
        if (!owner.matchesSearch(label))
            continue;
        visible.push_back(asset.id);
        labels.push_back(label);
        missing.push_back(asset.missing);
    }
}

BrowserComponent::FileListModel::FileListModel(BrowserComponent& ownerComponent)
    : owner(ownerComponent)
{
}

int BrowserComponent::FileListModel::getNumRows()
{
    return static_cast<int>(visible.size());
}

void BrowserComponent::FileListModel::paintListBoxItem(int row,
                                                         juce::Graphics& graphics,
                                                         int width,
                                                         int height,
                                                         bool selected)
{
    if (row < 0 || row >= static_cast<int>(visible.size()))
        return;
    const auto& item = visible[static_cast<std::size_t>(row)];
    graphics.fillAll(selected ? juce::Colour(0xff2a4a3a) : sectionFill);
    juce::Colour colour = juce::Colours::white;
    if (item.directory)
        colour = juce::Colour(0xffc4a35a);
    else if (engine::isSupportedMidiPath(item.file.getFullPathName().toStdString()))
        colour = juce::Colour(0xff8fb4d4);
    graphics.setColour(colour);
    graphics.setFont(12.0f);
    auto name = item.file.getFileName();
    if (item.directory)
        name = "[ " + name + " ]";
    else if (engine::isSupportedMidiFileName(name.toStdString()))
        name += "  MIDI";
    graphics.drawText(name, 6, 0, width - 12, height, juce::Justification::centredLeft);
}

juce::var BrowserComponent::FileListModel::getDragSourceDescription(const juce::SparseSet<int>& rows)
{
    if (rows.size() <= 0)
        return {};
    const auto row = rows[0];
    if (row < 0 || row >= static_cast<int>(visible.size()))
        return {};
    const auto& item = visible[static_cast<std::size_t>(row)];
    if (item.directory)
        return {};
    const auto path = item.file.getFullPathName().toStdString();
    if (engine::isSupportedMidiPath(path))
        return makeMidiFileDragDescription(path);
    if (!engine::isSupportedAudioPath(path))
        return {};
    return makeSampleDragDescription(engine::filesystemSampleSource(path));
}

void BrowserComponent::FileListModel::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= static_cast<int>(visible.size()))
        return;
    const auto& item = visible[static_cast<std::size_t>(row)];
    if (item.directory)
        owner.setFolder(item.file);
}

void BrowserComponent::FileListModel::rebuild()
{
    visible.clear();
    for (int i = 0; i < owner.directoryList.getNumFiles(); ++i)
    {
        juce::DirectoryContentsList::FileInfo info;
        if (!owner.directoryList.getFileInfo(i, info))
            continue;
        const auto file = owner.directoryList.getFile(i);
        if (!owner.matchesSearch(info.filename))
            continue;
        if (!info.isDirectory
            && !engine::isSupportedAudioFileName(info.filename.toStdString())
            && !engine::isSupportedMidiFileName(info.filename.toStdString()))
            continue;
        visible.push_back(Row {file, info.isDirectory});
    }
}

void BrowserComponent::FileListModel::changeListenerCallback(juce::ChangeBroadcaster*)
{
    rebuild();
    owner.fileList.updateContent();
    owner.fileList.repaint();
}

BrowserComponent::PluginListModel::PluginListModel(BrowserComponent& ownerComponent)
    : owner(ownerComponent)
{
}

int BrowserComponent::PluginListModel::getNumRows()
{
    return static_cast<int>(visible.size());
}

void BrowserComponent::PluginListModel::paintListBoxItem(int row,
                                                         juce::Graphics& graphics,
                                                         int width,
                                                         int height,
                                                         bool selected)
{
    if (row < 0 || row >= static_cast<int>(visible.size()))
        return;
    graphics.fillAll(selected ? juce::Colour(0xff2a4a3a) : sectionFill);
    graphics.setColour(juce::Colours::white);
    graphics.setFont(12.0f);
    const auto& entry = visible[static_cast<std::size_t>(row)];
    auto label = juce::String::fromUTF8(entry.descriptor.name.c_str());
    if (!entry.descriptor.manufacturer.empty())
        label += juce::String::fromUTF8("  —  ") + juce::String::fromUTF8(entry.descriptor.manufacturer.c_str());
    graphics.drawText(label, 6, 0, width - 12, height, juce::Justification::centredLeft);
}

void BrowserComponent::PluginListModel::rebuild()
{
    visible.clear();
    for (const auto& entry : owner.catalog.effects())
    {
        auto label = juce::String::fromUTF8(entry.descriptor.name.c_str());
        if (!entry.descriptor.manufacturer.empty())
            label += " " + juce::String::fromUTF8(entry.descriptor.manufacturer.c_str());
        if (!owner.matchesSearch(label))
            continue;
        visible.push_back(entry);
    }
}

BrowserComponent::BrowserComponent(core::ProjectDocument& projectDocument, engine::PluginCatalog& pluginCatalog)
    : document(projectDocument),
      catalog(pluginCatalog),
      directoryList(&mediaFilter, directoryThread),
      assetModel(*this),
      fileModel(*this),
      pluginModel(*this)
{
    directoryThread.startThread(juce::Thread::Priority::low);
    directoryList.addChangeListener(&fileModel);

    headerLabel.setText("Browser", juce::dontSendNotification);
    headerLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    headerLabel.setFont(juce::FontOptions(13.0f));
    addAndMakeVisible(headerLabel);
    collapseButton.onClick = [this]
    {
        setCollapsed(true);
    };
    addAndMakeVisible(collapseButton);

    searchEditor.setTextToShowWhenEmpty("Search", juce::Colours::grey);
    searchEditor.onTextChange = [this]
    {
        searchText = searchEditor.getText();
        applySearch();
    };
    addAndMakeVisible(searchEditor);

    assetsCaption.setText("Project Assets", juce::dontSendNotification);
    assetsCaption.setColour(juce::Label::textColourId, juce::Colour(0xff8fd5b0));
    addAndMakeVisible(assetsCaption);
    assetList.setModel(&assetModel);
    assetList.setRowHeight(20);
    assetList.setColour(juce::ListBox::backgroundColourId, sectionFill);
    addAndMakeVisible(assetList);

    filesCaption.setText("Files", juce::dontSendNotification);
    filesCaption.setColour(juce::Label::textColourId, juce::Colour(0xff8fd5b0));
    addAndMakeVisible(filesCaption);
    parentButton.onClick = [this] { goToParent(); };
    folderButton.onClick = [this] { chooseFolder(); };
    addAndMakeVisible(parentButton);
    addAndMakeVisible(folderButton);
    pathLabel.setColour(juce::Label::textColourId, juce::Colours::grey);
    pathLabel.setFont(juce::FontOptions(11.0f));
    addAndMakeVisible(pathLabel);
    fileList.setModel(&fileModel);
    fileList.setRowHeight(20);
    fileList.setColour(juce::ListBox::backgroundColourId, sectionFill);
    addAndMakeVisible(fileList);

    pluginsCaption.setText("Plugins", juce::dontSendNotification);
    pluginsCaption.setColour(juce::Label::textColourId, juce::Colour(0xff8fd5b0));
    addAndMakeVisible(pluginsCaption);
    pluginScanButton.onClick = [this] { catalog.scanAsync(); };
    pluginFolderButton.onClick = [this] { choosePluginFolder(); };
    addAndMakeVisible(pluginScanButton);
    addAndMakeVisible(pluginFolderButton);
    pluginStatus.setColour(juce::Label::textColourId, juce::Colours::grey);
    pluginStatus.setFont(juce::FontOptions(11.0f));
    addAndMakeVisible(pluginStatus);
    pluginList.setModel(&pluginModel);
    pluginList.setRowHeight(20);
    pluginList.setColour(juce::ListBox::backgroundColourId, sectionFill);
    addAndMakeVisible(pluginList);

    setFolder(juce::File::getSpecialLocation(juce::File::userHomeDirectory));
    refreshFromModel();
    refreshPlugins();
}

BrowserComponent::~BrowserComponent()
{
    directoryList.removeChangeListener(&fileModel);
    directoryList.clear();
    directoryThread.stopThread(2000);
}

void BrowserComponent::resized()
{
    auto bounds = getLocalBounds().reduced(6, 6);
    auto header = bounds.removeFromTop(22);
    collapseButton.setBounds(header.removeFromRight(52));
    headerLabel.setBounds(header);
    bounds.removeFromTop(4);
    searchEditor.setBounds(bounds.removeFromTop(22));
    bounds.removeFromTop(6);
    assetsCaption.setBounds(bounds.removeFromTop(18));
    assetList.setBounds(bounds.removeFromTop(juce::jmax(64, bounds.getHeight() / 4)));
    bounds.removeFromTop(6);
    filesCaption.setBounds(bounds.removeFromTop(18));
    auto nav = bounds.removeFromTop(22);
    parentButton.setBounds(nav.removeFromLeft(64));
    nav.removeFromLeft(4);
    folderButton.setBounds(nav.removeFromLeft(64));
    bounds.removeFromTop(2);
    pathLabel.setBounds(bounds.removeFromTop(18));
    const auto pluginHeight = juce::jlimit(96, 180, bounds.getHeight() / 3);
    auto pluginArea = bounds.removeFromBottom(pluginHeight);
    fileList.setBounds(bounds);
    bounds.removeFromBottom(0);
    pluginArea.removeFromTop(6);
    pluginsCaption.setBounds(pluginArea.removeFromTop(18));
    auto pluginNav = pluginArea.removeFromTop(22);
    pluginScanButton.setBounds(pluginNav.removeFromLeft(56));
    pluginNav.removeFromLeft(4);
    pluginFolderButton.setBounds(pluginNav.removeFromLeft(56));
    pluginArea.removeFromTop(2);
    pluginStatus.setBounds(pluginArea.removeFromTop(16));
    pluginList.setBounds(pluginArea);
}

void BrowserComponent::paint(juce::Graphics& graphics)
{
    graphics.fillAll(browserFace);
    graphics.setColour(browserBorder);
    graphics.drawRect(getLocalBounds());
    graphics.setColour(juce::Colour(0xff3a4048));
    graphics.fillRect(getWidth() - 3, 0, 3, getHeight());
}

void BrowserComponent::mouseDown(const juce::MouseEvent& event)
{
    resizing = event.x >= getWidth() - 6;
    resizeStartWidth = getWidth();
}

void BrowserComponent::mouseDrag(const juce::MouseEvent& event)
{
    if (!resizing || onWidthChanged == nullptr)
        return;
    onWidthChanged(juce::jlimit(180, 420, resizeStartWidth + event.getDistanceFromDragStartX()));
}

void BrowserComponent::mouseMove(const juce::MouseEvent& event)
{
    setMouseCursor(event.x >= getWidth() - 6 ? juce::MouseCursor::LeftRightResizeCursor
                                              : juce::MouseCursor::NormalCursor);
}

void BrowserComponent::refreshFromModel()
{
    assetModel.rebuild();
    assetList.updateContent();
    assetList.repaint();
}

void BrowserComponent::refreshPlugins()
{
    pluginModel.rebuild();
    pluginList.updateContent();
    pluginList.repaint();
    pluginStatus.setText(juce::String::fromUTF8(catalog.status().c_str()), juce::dontSendNotification);
}

void BrowserComponent::setCollapsed(bool collapsed)
{
    if (collapsedState == collapsed)
        return;
    collapsedState = collapsed;
    setVisible(!collapsed);
    if (onCollapsedChanged)
        onCollapsedChanged(collapsed);
}

void BrowserComponent::applySearch()
{
    assetModel.rebuild();
    assetList.updateContent();
    fileModel.rebuild();
    fileList.updateContent();
    assetList.repaint();
    fileList.repaint();
    refreshPlugins();
}

void BrowserComponent::chooseFolder()
{
    folderChooser = std::make_unique<juce::FileChooser>("Browser folder", currentFolder);
    const auto browserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories;
    folderChooser->launchAsync(browserFlags, [this](const juce::FileChooser& chooser)
    {
        const auto folder = chooser.getResult();
        if (folder.isDirectory())
            setFolder(folder);
    });
}

void BrowserComponent::choosePluginFolder()
{
    folderChooser = std::make_unique<juce::FileChooser>("VST3 folder", juce::File{});
    const auto browserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories;
    folderChooser->launchAsync(browserFlags, [this](const juce::FileChooser& chooser)
    {
        const auto folder = chooser.getResult();
        if (folder.isDirectory())
        {
            catalog.addScanFolder(folder.getFullPathName().toStdString());
            catalog.scanAsync();
        }
    });
}

void BrowserComponent::goToParent()
{
    const auto parent = currentFolder.getParentDirectory();
    if (parent != currentFolder)
        setFolder(parent);
}

void BrowserComponent::setFolder(const juce::File& folder)
{
    if (!folder.isDirectory())
        return;
    currentFolder = folder;
    pathLabel.setText(shortenPath(currentFolder), juce::dontSendNotification);
    directoryList.setDirectory(currentFolder, true, true);
}

bool BrowserComponent::matchesSearch(const juce::String& text) const
{
    if (searchText.isEmpty())
        return true;
    return text.containsIgnoreCase(searchText);
}

} // namespace essekstudio::app

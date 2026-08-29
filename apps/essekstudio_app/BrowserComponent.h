#pragma once

#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/PluginCatalog.h>
#include <essekstudio/engine/SampleWorkflow.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace essekstudio::app {

class BrowserComponent final : public juce::Component
{
public:
    BrowserComponent(core::ProjectDocument& document, engine::PluginCatalog& catalog);
    ~BrowserComponent() override;

    void resized() override;
    void paint(juce::Graphics& graphics) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    void refreshFromModel();
    void refreshPlugins();
    void setCollapsed(bool collapsed);
    [[nodiscard]] bool collapsed() const noexcept { return collapsedState; }

    std::function<void(int)> onWidthChanged;
    std::function<void(bool)> onCollapsedChanged;

private:
    class AssetListModel final : public juce::ListBoxModel
    {
    public:
        explicit AssetListModel(BrowserComponent& owner);
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& graphics, int width, int height, bool selected) override;
        juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override;

        void rebuild();

    private:
        BrowserComponent& owner;
        std::vector<core::EntityId> visible;
        std::vector<juce::String> labels;
        std::vector<bool> missing;
    };

    class FileListModel final : public juce::ListBoxModel,
                                 public juce::ChangeListener
    {
    public:
        explicit FileListModel(BrowserComponent& owner);
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& graphics, int width, int height, bool selected) override;
        juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override;
        void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override;

        void rebuild();
        void changeListenerCallback(juce::ChangeBroadcaster* source) override;

        struct Row
        {
            juce::File file;
            bool directory {false};
        };

        std::vector<Row> visible;

    private:
        BrowserComponent& owner;
    };

    class PluginListModel final : public juce::ListBoxModel
    {
    public:
        explicit PluginListModel(BrowserComponent& owner);
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& graphics, int width, int height, bool selected) override;
        void rebuild();

    private:
        BrowserComponent& owner;
        std::vector<engine::PluginCatalogEntry> visible;
    };

    void applySearch();
    void chooseFolder();
    void choosePluginFolder();
    void goToParent();
    void setFolder(const juce::File& folder);
    [[nodiscard]] bool matchesSearch(const juce::String& text) const;

    core::ProjectDocument& document;
    engine::PluginCatalog& catalog;
    juce::TimeSliceThread directoryThread {"Browser files"};
    juce::WildcardFileFilter mediaFilter {"*.wav;*.mid;*.midi", "*", "WAV and MIDI"};
    juce::DirectoryContentsList directoryList;
    juce::Label headerLabel;
    juce::TextButton collapseButton { "Hide" };
    juce::TextEditor searchEditor;
    juce::Label assetsCaption;
    juce::ListBox assetList;
    AssetListModel assetModel;
    juce::Label filesCaption;
    juce::TextButton parentButton { "Parent" };
    juce::TextButton folderButton { "Folder" };
    juce::Label pathLabel;
    juce::ListBox fileList;
    FileListModel fileModel;
    juce::Label pluginsCaption;
    juce::TextButton pluginScanButton { "Scan" };
    juce::TextButton pluginFolderButton { "Folder" };
    juce::Label pluginStatus;
    juce::ListBox pluginList;
    PluginListModel pluginModel;
    juce::File currentFolder;
    juce::String searchText;
    bool collapsedState {false};
    bool resizing {false};
    int resizeStartWidth {0};
    std::unique_ptr<juce::FileChooser> folderChooser;
};

} // namespace essekstudio::app

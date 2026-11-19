#pragma once

#include "../Network/RepoManager.h"
#include "../Profiles/TranslationPresets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace openref
{

class ProfileBrowser final : public juce::Component,
                             public juce::FileDragAndDropTarget,
                             private juce::ListBoxModel
{
public:
    enum class TargetDestination
    {
        Calibration = 0,
        TranslationInverted
    };

    using ProfileChosenCallback = std::function<void(const ProfileData&, TargetDestination)>;

    ProfileBrowser(RepoManager& repoRef, ProfileChosenCallback onChosen);
    ~ProfileBrowser() override = default;

    void openWithDestination(TargetDestination dest);

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    enum class FilterTab
    {
        All = 0,
        AutoEq,
        Spinorama,
        Local
    };

    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override;

    void rebuildFilteredList();
    void loadSelectedRow();
    void importLocalFile(const juce::File& file);
    void setFilterTab(FilterTab tab);

    RepoManager& repo;
    ProfileChosenCallback onProfileChosen;

    TargetDestination destination = TargetDestination::Calibration;
    FilterTab activeTab = FilterTab::All;

    std::vector<RepoEntry> fullCatalog;
    std::vector<RepoEntry> filtered;
    bool isDragHovered = false;

    juce::Label titleLabel;
    juce::TextButton btnDestCal { "To Calibration" };
    juce::TextButton btnDestTrans { "To Translation (Inverted)" };
    juce::TextButton btnClose { "Close" };

    juce::TextButton tabAll { "All" };
    juce::TextButton tabAutoEq { "AutoEq" };
    juce::TextButton tabSpinorama { "Spinorama" };
    juce::TextButton tabLocal { "Local" };

    juce::TextEditor searchBox;
    juce::TextButton btnRefresh { "Refresh Index" };
    juce::TextButton btnImportFile { "Import File..." };
    juce::TextButton btnLoadSelected { "Load Selected" };

    juce::ListBox listBox { "ProfileList", this };

    juce::Label apiKeyLabel;
    juce::TextEditor apiKeyEditor;
    juce::TextButton btnSaveApiKey { "Save Key" };
    juce::Label statusLabel;

    std::unique_ptr<juce::FileChooser> fileChooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProfileBrowser)
};

} // namespace openref

#include "ProfileBrowser.h"

namespace openref
{

ProfileBrowser::ProfileBrowser(RepoManager& repoRef, ProfileChosenCallback onChosen)
    : repo(repoRef),
      onProfileChosen(std::move(onChosen))
{
    setWantsKeyboardFocus(true);

    titleLabel.setText("Profile Browser & Online Repository", juce::dontSendNotification);
    titleLabel.setFont(juce::Font(juce::FontOptions(17.0f, juce::Font::bold)));
    titleLabel.setColour(juce::Label::textColourId, juce::Colour(0xfff1f5f9));
    addAndMakeVisible(titleLabel);

    auto styleToggle = [this](juce::TextButton& b, int radioId, juce::Colour accent)
    {
        b.setClickingTogglesState(true);
        b.setRadioGroupId(radioId);
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e242e));
        b.setColour(juce::TextButton::buttonOnColourId, accent.withAlpha(0.28f));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(0xff94a3b8));
        b.setColour(juce::TextButton::textColourOnId, accent);
        addAndMakeVisible(b);
    };

    styleToggle(btnDestCal, 101, juce::Colour(0xff38bdf8));
    styleToggle(btnDestTrans, 101, juce::Colour(0xfff59e0b));
    btnDestCal.setToggleState(true, juce::dontSendNotification);
    btnDestCal.onClick = [this]() { destination = TargetDestination::Calibration; };
    btnDestTrans.onClick = [this]() { destination = TargetDestination::TranslationInverted; };

    btnClose.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff272e3a));
    btnClose.onClick = [this]() { setVisible(false); };
    addAndMakeVisible(btnClose);

    styleToggle(tabAll, 102, juce::Colour(0xff38bdf8));
    styleToggle(tabAutoEq, 102, juce::Colour(0xff38bdf8));
    styleToggle(tabSpinorama, 102, juce::Colour(0xff10b981));
    styleToggle(tabLocal, 102, juce::Colour(0xfff59e0b));
    tabAll.setToggleState(true, juce::dontSendNotification);
    tabAll.onClick = [this]() { setFilterTab(FilterTab::All); };
    tabAutoEq.onClick = [this]() { setFilterTab(FilterTab::AutoEq); };
    tabSpinorama.onClick = [this]() { setFilterTab(FilterTab::Spinorama); };
    tabLocal.onClick = [this]() { setFilterTab(FilterTab::Local); };

    searchBox.setFont(juce::Font(juce::FontOptions(14.0f)));
    searchBox.setTextToShowWhenEmpty("Search headphones, studio monitors, or local profiles...", juce::Colour(0xff64748b));
    searchBox.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff12151a));
    searchBox.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff2d3645));
    searchBox.setColour(juce::TextEditor::textColourId, juce::Colour(0xfff1f5f9));
    searchBox.onTextChange = [this]() { rebuildFilteredList(); };
    addAndMakeVisible(searchBox);

    btnRefresh.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff253041));
    btnRefresh.onClick = [this]()
    {
        statusLabel.setText("Refreshing AutoEq & Spinorama index...", juce::dontSendNotification);
        juce::Component::SafePointer<ProfileBrowser> safeThis(this);
        repo.refreshIndexAsync(true, [safeThis](bool, const juce::String& msg)
        {
            if (safeThis == nullptr)
                return;
            safeThis->fullCatalog = safeThis->repo.getCatalogSnapshot();
            safeThis->rebuildFilteredList();
            safeThis->statusLabel.setText(msg, juce::dontSendNotification);
        });
    };
    addAndMakeVisible(btnRefresh);

    btnImportFile.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff253041));
    btnImportFile.onClick = [this]()
    {
        fileChooser = std::make_unique<juce::FileChooser>(
            "Import EQ Profile or Impulse Response",
            juce::File(),
            "*.txt;*.csv;*.wav;*.cal;*.xml");

        juce::Component::SafePointer<ProfileBrowser> safeThis(this);
        fileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                 [safeThis](const juce::FileChooser& fc)
                                 {
                                     if (safeThis == nullptr)
                                         return;
                                     const auto file = fc.getResult();
                                     if (file.existsAsFile())
                                         safeThis->importLocalFile(file);
                                 });
    };
    addAndMakeVisible(btnImportFile);

    btnLoadSelected.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0284c7));
    btnLoadSelected.onClick = [this]() { loadSelectedRow(); };
    addAndMakeVisible(btnLoadSelected);

    listBox.setRowHeight(30);
    listBox.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff12151a));
    listBox.setColour(juce::ListBox::outlineColourId, juce::Colour(0xff28303d));
    listBox.setOutlineThickness(1);
    addAndMakeVisible(listBox);

    apiKeyLabel.setText("Spinorama Key (opt):", juce::dontSendNotification);
    apiKeyLabel.setFont(juce::Font(juce::FontOptions(12.0f)));
    apiKeyLabel.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    addAndMakeVisible(apiKeyLabel);

    apiKeyEditor.setFont(juce::Font(juce::FontOptions(12.5f)));
    apiKeyEditor.setTextToShowWhenEmpty("Optional api.spinorama.org key", juce::Colour(0xff526072));
    apiKeyEditor.setText(repo.getSpinoramaApiKey(), juce::dontSendNotification);
    apiKeyEditor.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff12151a));
    apiKeyEditor.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff2d3645));
    addAndMakeVisible(apiKeyEditor);

    btnSaveApiKey.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff253041));
    btnSaveApiKey.onClick = [this]()
    {
        repo.setSpinoramaApiKey(apiKeyEditor.getText());
        statusLabel.setText("Spinorama API key saved. Click 'Refresh Index' to query v1 API.", juce::dontSendNotification);
    };
    addAndMakeVisible(btnSaveApiKey);

    statusLabel.setFont(juce::Font(juce::FontOptions(12.5f)));
    statusLabel.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    statusLabel.setText("Drag & drop .txt / .csv / .wav / .cal anywhere, or search catalog above.", juce::dontSendNotification);
    addAndMakeVisible(statusLabel);

    fullCatalog = repo.getCatalogSnapshot();
    rebuildFilteredList();
}

void ProfileBrowser::openWithDestination(TargetDestination dest)
{
    destination = dest;
    btnDestCal.setToggleState(dest == TargetDestination::Calibration, juce::dontSendNotification);
    btnDestTrans.setToggleState(dest == TargetDestination::TranslationInverted, juce::dontSendNotification);

    fullCatalog = repo.getCatalogSnapshot();
    rebuildFilteredList();

    setVisible(true);
    toFront(true);
    searchBox.grabKeyboardFocus();

    // Auto-refresh weekly if catalog empty or stale
    juce::Component::SafePointer<ProfileBrowser> safeThis(this);
    repo.refreshIndexAsync(false, [safeThis](bool, const juce::String& msg)
    {
        if (safeThis == nullptr)
            return;
        safeThis->fullCatalog = safeThis->repo.getCatalogSnapshot();
        safeThis->rebuildFilteredList();
        safeThis->statusLabel.setText(msg, juce::dontSendNotification);
    });
}

void ProfileBrowser::setFilterTab(FilterTab tab)
{
    activeTab = tab;
    rebuildFilteredList();
}

void ProfileBrowser::rebuildFilteredList()
{
    const auto query = searchBox.getText().trim().toLowerCase();
    filtered.clear();
    filtered.reserve(fullCatalog.size());

    for (const auto& entry : fullCatalog)
    {
        if (activeTab == FilterTab::AutoEq && entry.repo != RepoKind::AutoEq)
            continue;
        if (activeTab == FilterTab::Spinorama && entry.repo != RepoKind::Spinorama)
            continue;
        if (activeTab == FilterTab::Local && entry.repo != RepoKind::Local)
            continue;

        if (query.isNotEmpty())
        {
            const bool matchName = entry.name.toLowerCase().contains(query);
            const bool matchSrc = entry.measurementSource.toLowerCase().contains(query);
            if (!matchName && !matchSrc)
                continue;
        }

        filtered.push_back(entry);
    }

    listBox.updateContent();
    if (!filtered.empty())
        listBox.selectRow(0);
    repaint();
}

int ProfileBrowser::getNumRows()
{
    return static_cast<int>(filtered.size());
}

void ProfileBrowser::paintListBoxItem(int rowNumber,
                                      juce::Graphics& g,
                                      int width,
                                      int height,
                                      bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= static_cast<int>(filtered.size()))
        return;

    const auto& item = filtered[static_cast<size_t>(rowNumber)];

    g.fillAll(rowIsSelected ? juce::Colour(0xff1f344d)
                            : (rowNumber % 2 == 0 ? juce::Colour(0xff13171d) : juce::Colour(0xff161b22)));

    g.setFont(juce::Font(juce::FontOptions(13.5f, rowIsSelected ? juce::Font::bold : juce::Font::plain)));
    g.setColour(juce::Colour(0xffe2e8f0));
    g.drawText(item.name, 12, 0, width - 270, height, juce::Justification::centredLeft, true);

    g.setFont(juce::Font(juce::FontOptions(11.5f)));
    const auto badgeCol = item.repo == RepoKind::AutoEq
                              ? juce::Colour(0xff38bdf8)
                              : (item.repo == RepoKind::Spinorama ? juce::Colour(0xff10b981)
                                                                  : juce::Colour(0xfff59e0b));

    g.setColour(badgeCol);
    g.drawText(item.measurementSource, width - 252, 0, 155, height, juce::Justification::centredRight, true);

    g.setColour(item.isCached ? juce::Colour(0xff10b981) : juce::Colour(0xff64748b));
    g.drawText(item.isCached ? "CACHED" : "ONLINE", width - 88, 0, 76, height, juce::Justification::centredRight);
}

void ProfileBrowser::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    if (row >= 0 && row < static_cast<int>(filtered.size()))
        loadSelectedRow();
}

void ProfileBrowser::loadSelectedRow()
{
    const int row = listBox.getSelectedRow();
    if (row < 0 || row >= static_cast<int>(filtered.size()))
        return;

    const auto entry = filtered[static_cast<size_t>(row)];
    statusLabel.setText("Loading '" + entry.name + "'...", juce::dontSendNotification);

    juce::Component::SafePointer<ProfileBrowser> safeThis(this);
    const auto dest = destination;
    repo.loadOrDownloadProfileAsync(entry, [safeThis, dest](bool ok, const ProfileData& prof, const juce::String& err)
    {
        if (safeThis == nullptr)
            return;
        if (ok)
        {
            safeThis->fullCatalog = safeThis->repo.getCatalogSnapshot();
            safeThis->rebuildFilteredList();
            safeThis->statusLabel.setText("Loaded: " + prof.name, juce::dontSendNotification);
            if (safeThis->onProfileChosen)
                safeThis->onProfileChosen(prof, dest);
            safeThis->setVisible(false);
        }
        else
        {
            safeThis->statusLabel.setText("Error: " + err, juce::dontSendNotification);
        }
    });
}

void ProfileBrowser::importLocalFile(const juce::File& file)
{
    ProfileData prof;
    juce::String error;

    if (file.hasFileExtension(".xml"))
    {
        if (auto xml = juce::parseXML(file))
            prof = ProfileData::fromXml(*xml);
        if (!prof.isValid())
            error = "Invalid OpenRef profile XML.";
    }
    else
    {
        auto res = ProfileParser::parseFile(file);
        if (res.ok)
            prof = std::move(res.profile);
        else
            error = res.error;
    }

    if (prof.isValid())
    {
        repo.saveLocalProfile(prof);
        fullCatalog = repo.getCatalogSnapshot();
        rebuildFilteredList();
        statusLabel.setText("Imported: " + prof.name, juce::dontSendNotification);
        if (onProfileChosen)
            onProfileChosen(prof, destination);
        setVisible(false);
    }
    else
    {
        statusLabel.setText("Import failed: " + error, juce::dontSendNotification);
    }
}

bool ProfileBrowser::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        setVisible(false);
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        loadSelectedRow();
        return true;
    }
    return false;
}

bool ProfileBrowser::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        const auto lower = f.toLowerCase();
        if (lower.endsWith(".txt") || lower.endsWith(".csv") ||
            lower.endsWith(".wav") || lower.endsWith(".cal") || lower.endsWith(".xml"))
            return true;
    }
    return false;
}

void ProfileBrowser::fileDragEnter(const juce::StringArray&, int, int)
{
    isDragHovered = true;
    repaint();
}

void ProfileBrowser::fileDragExit(const juce::StringArray&)
{
    isDragHovered = false;
    repaint();
}

void ProfileBrowser::filesDropped(const juce::StringArray& files, int, int)
{
    isDragHovered = false;
    repaint();
    if (!files.isEmpty())
        importLocalFile(juce::File(files[0]));
}

void ProfileBrowser::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xd90b0d11));

    const auto card = getLocalBounds().reduced(48, 36).toFloat();
    g.setColour(juce::Colour(0xff181c23));
    g.fillRoundedRectangle(card, 10.0f);
    g.setColour(isDragHovered ? juce::Colour(0xff38bdf8) : juce::Colour(0xff2c3442));
    g.drawRoundedRectangle(card, 10.0f, isDragHovered ? 2.0f : 1.0f);
}

void ProfileBrowser::resized()
{
    auto card = getLocalBounds().reduced(64, 50);

    auto header = card.removeFromTop(32);
    btnClose.setBounds(header.removeFromRight(74));
    header.removeFromRight(8);
    btnDestTrans.setBounds(header.removeFromRight(180));
    header.removeFromRight(6);
    btnDestCal.setBounds(header.removeFromRight(130));
    titleLabel.setBounds(header);

    card.removeFromTop(10);

    auto filterRow = card.removeFromTop(28);
    tabAll.setBounds(filterRow.removeFromLeft(64));
    filterRow.removeFromLeft(6);
    tabAutoEq.setBounds(filterRow.removeFromLeft(84));
    filterRow.removeFromLeft(6);
    tabSpinorama.setBounds(filterRow.removeFromLeft(96));
    filterRow.removeFromLeft(6);
    tabLocal.setBounds(filterRow.removeFromLeft(74));
    filterRow.removeFromLeft(12);
    btnLoadSelected.setBounds(filterRow.removeFromRight(120));
    filterRow.removeFromRight(8);
    btnImportFile.setBounds(filterRow.removeFromRight(112));
    filterRow.removeFromRight(8);
    btnRefresh.setBounds(filterRow.removeFromRight(116));
    filterRow.removeFromRight(10);
    searchBox.setBounds(filterRow);

    card.removeFromTop(10);

    auto footer = card.removeFromBottom(26);
    btnSaveApiKey.setBounds(footer.removeFromRight(76));
    footer.removeFromRight(6);
    apiKeyEditor.setBounds(footer.removeFromRight(185));
    footer.removeFromRight(6);
    apiKeyLabel.setBounds(footer.removeFromRight(132));
    statusLabel.setBounds(footer);

    card.removeFromBottom(8);
    listBox.setBounds(card);
}

} // namespace openref

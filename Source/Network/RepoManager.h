#pragma once

#include "../Profiles/ProfileModels.h"
#include "../Profiles/ProfileParser.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace openref
{

enum class RepoKind
{
    AutoEq = 0,
    Spinorama,
    Local
};

struct RepoEntry
{
    juce::String id;
    juce::String name;
    juce::String measurementSource;
    RepoKind repo = RepoKind::Local;
    DeviceCategory category = DeviceCategory::Unknown;
    juce::String relativePath;
    juce::String peqUrl;
    juce::String csvUrl;
    juce::File localFile;
    bool isCached = false;
};

class RepoManager
{
public:
    using IndexCallback = std::function<void(bool success, const juce::String& statusMessage)>;
    using ProfileCallback = std::function<void(bool success, const ProfileData& profile, const juce::String& error)>;

    RepoManager();
    ~RepoManager();

    juce::File getRootCacheDir() const;
    juce::File getLocalProfilesDir() const;

    void setSpinoramaApiKey(const juce::String& apiKey);
    juce::String getSpinoramaApiKey() const;

    void loadLocalAndCachedCatalog();
    void refreshIndexAsync(bool forceRemote, IndexCallback callback);
    void loadOrDownloadProfileAsync(const RepoEntry& entry, ProfileCallback callback);

    juce::File saveLocalProfile(const ProfileData& profile);
    std::vector<RepoEntry> getCatalogSnapshot() const;

    bool isBusy() const noexcept { return activeJobs.load(std::memory_order_acquire) > 0; }

    static juce::String encodeUrlPathSegments(const juce::String& rawPath);
    static std::vector<RepoEntry> parseAutoEqReadme(const juce::String& markdown);
    static std::vector<RepoEntry> parseSpinoramaGitHubTree(const juce::String& jsonText,
                                                           const juce::String& branch = "develop");

private:
    bool downloadUrlToString(const juce::String& urlStr,
                             juce::String& outBody,
                             const juce::String& extraHeaders = {},
                             int* outStatusCode = nullptr) const;

    void loadSettings();
    void saveSettings() const;
    void scanLocalProfilesLocked(std::vector<RepoEntry>& entries) const;
    juce::File getCachedProfileXmlFile(const RepoEntry& entry) const;
    void markEntryCached(const juce::String& entryId);

    juce::ThreadPool pool { 2 };
    std::shared_ptr<std::atomic<bool>> aliveFlag = std::make_shared<std::atomic<bool>>(true);
    std::atomic<int> activeJobs { 0 };

    mutable std::mutex dataMutex;
    std::vector<RepoEntry> catalog;
    juce::int64 lastIndexUpdateMs = 0;
    juce::String spinoramaApiKey;
};

} // namespace openref

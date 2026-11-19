#include "RepoManager.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <cstdio>

namespace openref
{

namespace
{
constexpr juce::int64 kWeeklyRefreshMs = 7LL * 24LL * 60LL * 60LL * 1000LL;

bool isRfc3986Unreserved(unsigned char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') ||
           c == '-' || c == '_' || c == '.' || c == '~';
}

juce::String sanitizeFileName(const juce::String& name)
{
    juce::String out;
    for (int i = 0; i < name.length(); ++i)
    {
        const auto ch = name[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')
            out << ch;
        else
            out << '_';
    }
    return out.isNotEmpty() ? out : "profile";
}
} // namespace

RepoManager::RepoManager()
{
    getRootCacheDir().createDirectory();
    getLocalProfilesDir().createDirectory();
    getRootCacheDir().getChildFile("cache/autoeq").createDirectory();
    getRootCacheDir().getChildFile("cache/spinorama").createDirectory();
    loadSettings();
    loadLocalAndCachedCatalog();
}

RepoManager::~RepoManager()
{
    aliveFlag->store(false, std::memory_order_release);
    pool.removeAllJobs(true, 4000);
}

juce::File RepoManager::getRootCacheDir() const
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("OpenRefStudio");
}

juce::File RepoManager::getLocalProfilesDir() const
{
    return getRootCacheDir().getChildFile("local_profiles");
}

void RepoManager::loadSettings()
{
    const auto settingsFile = getRootCacheDir().getChildFile("settings.xml");
    if (!settingsFile.existsAsFile())
        return;

    if (auto xml = juce::parseXML(settingsFile))
    {
        std::lock_guard<std::mutex> lock(dataMutex);
        lastIndexUpdateMs = xml->getStringAttribute("lastIndexUpdateMs", "0").getLargeIntValue();
        spinoramaApiKey = xml->getStringAttribute("spinoramaApiKey");
    }
}

void RepoManager::saveSettings() const
{
    juce::XmlElement xml("OpenRefSettings");
    {
        std::lock_guard<std::mutex> lock(dataMutex);
        xml.setAttribute("lastIndexUpdateMs", juce::String(lastIndexUpdateMs));
        xml.setAttribute("spinoramaApiKey", spinoramaApiKey);
    }
    xml.writeTo(getRootCacheDir().getChildFile("settings.xml"));
}

void RepoManager::setSpinoramaApiKey(const juce::String& apiKey)
{
    {
        std::lock_guard<std::mutex> lock(dataMutex);
        spinoramaApiKey = apiKey.trim();
    }
    saveSettings();
}

juce::String RepoManager::getSpinoramaApiKey() const
{
    std::lock_guard<std::mutex> lock(dataMutex);
    return spinoramaApiKey;
}

juce::String RepoManager::encodeUrlPathSegments(const juce::String& rawPath)
{
    auto normalized = rawPath.replaceCharacter('\\', '/');
    while (normalized.startsWith("./"))
        normalized = normalized.substring(2);

    auto segments = juce::StringArray::fromTokens(normalized, "/", "");
    juce::String encoded;

    for (int i = 0; i < segments.size(); ++i)
    {
        if (i > 0)
            encoded << '/';

        const auto decodedSeg = juce::URL::removeEscapeChars(segments[i]);
        const auto utf8 = decodedSeg.toRawUTF8();
        for (size_t b = 0; utf8[b] != '\0'; ++b)
        {
            const auto ub = static_cast<unsigned char>(utf8[b]);
            if (isRfc3986Unreserved(ub))
            {
                encoded << static_cast<char>(ub);
            }
            else
            {
                char hex[4];
                std::snprintf(hex, sizeof(hex), "%%%02X", static_cast<unsigned int>(ub));
                encoded << hex;
            }
        }
    }

    return encoded;
}

std::vector<RepoEntry> RepoManager::parseAutoEqReadme(const juce::String& markdown)
{
    std::vector<RepoEntry> out;
    auto lines = juce::StringArray::fromLines(markdown);
    out.reserve(static_cast<size_t>(lines.size()));

    for (const auto& rawLine : lines)
    {
        const auto line = rawLine.trim();
        if (!line.startsWith("- ["))
            continue;

        const int closeBracket = line.indexOf("](");
        const int lastParen = line.lastIndexOfChar(')');
        if (closeBracket < 3 || lastParen <= closeBracket + 2)
            continue;

        const auto modelName = line.substring(3, closeBracket).trim();
        auto relPath = line.substring(closeBracket + 2, lastParen).trim();
        if (modelName.isEmpty() || relPath.isEmpty())
            continue;

        while (relPath.startsWith("./"))
            relPath = relPath.substring(2);

        const auto decodedRel = juce::URL::removeEscapeChars(relPath);
        const auto segs = juce::StringArray::fromTokens(decodedRel, "/", "");
        const auto measSource = segs.size() >= 1 ? segs[0] : juce::String("AutoEq");

        const auto encodedFolder = encodeUrlPathSegments(relPath);
        const auto encodedPeqFile = encodeUrlPathSegments(modelName + " ParametricEQ.txt");
        const auto encodedCsvFile = encodeUrlPathSegments(modelName + ".csv");

        const juce::String baseRaw = "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/";

        RepoEntry e;
        e.id = "autoeq:" + decodedRel;
        e.name = modelName;
        e.measurementSource = measSource;
        e.repo = RepoKind::AutoEq;
        e.category = DeviceCategory::Headphone;
        e.relativePath = decodedRel;
        e.peqUrl = baseRaw + encodedFolder + "/" + encodedPeqFile;
        e.csvUrl = baseRaw + encodedFolder + "/" + encodedCsvFile;
        out.push_back(std::move(e));
    }

    return out;
}

std::vector<RepoEntry> RepoManager::parseSpinoramaGitHubTree(const juce::String& jsonText,
                                                              const juce::String& branch)
{
    std::vector<RepoEntry> out;
    const auto parsed = juce::JSON::parse(jsonText);
    if (!parsed.isObject())
        return out;

    const auto treeVar = parsed.getProperty("tree", {});
    if (!treeVar.isArray())
        return out;

    const auto* arr = treeVar.getArray();
    if (arr == nullptr)
        return out;

    const juce::String rawPrefix = "https://raw.githubusercontent.com/pierreaubert/spinorama/"
                                   + branch + "/";

    for (const auto& item : *arr)
    {
        const auto path = item.getProperty("path", "").toString();
        if (!path.startsWith("datas/eq/") || !path.endsWith("iir-autoeq.txt"))
            continue;

        const auto inner = path.fromFirstOccurrenceOf("datas/eq/", false, false);
        const auto speakerName = inner.upToFirstOccurrenceOf("/", false, false).trim();
        if (speakerName.isEmpty())
            continue;

        RepoEntry e;
        e.id = "spinorama:" + path;
        e.name = speakerName;
        e.measurementSource = "Spinorama EQ";
        e.repo = RepoKind::Spinorama;
        e.category = DeviceCategory::Speaker;
        e.relativePath = path;
        e.peqUrl = rawPrefix + encodeUrlPathSegments(path);
        out.push_back(std::move(e));
    }

    return out;
}

juce::File RepoManager::getCachedProfileXmlFile(const RepoEntry& entry) const
{
    const auto subDir = entry.repo == RepoKind::AutoEq ? "cache/autoeq/profiles"
                                                       : "cache/spinorama/profiles";
    const auto hashHex = juce::String::toHexString(entry.id.hashCode64());
    const auto fileName = sanitizeFileName(entry.name) + "_" + hashHex + ".xml";
    return getRootCacheDir().getChildFile(subDir).getChildFile(fileName);
}

void RepoManager::scanLocalProfilesLocked(std::vector<RepoEntry>& entries) const
{
    const auto localDir = getLocalProfilesDir();
    if (!localDir.isDirectory())
        return;

    const auto files = localDir.findChildFiles(juce::File::findFiles, false, "*.xml;*.txt;*.csv;*.wav");
    for (const auto& f : files)
    {
        RepoEntry e;
        e.id = "local:" + f.getFullPathName();
        e.name = f.getFileNameWithoutExtension();
        e.measurementSource = "Local";
        e.repo = RepoKind::Local;
        e.category = DeviceCategory::Unknown;
        e.localFile = f;
        e.isCached = true;
        entries.push_back(std::move(e));
    }
}

void RepoManager::loadLocalAndCachedCatalog()
{
    std::vector<RepoEntry> loaded;

    const auto readmeFile = getRootCacheDir().getChildFile("cache/autoeq/index_readme.md");
    if (readmeFile.existsAsFile())
    {
        auto ae = parseAutoEqReadme(readmeFile.loadFileAsString());
        loaded.insert(loaded.end(), std::make_move_iterator(ae.begin()), std::make_move_iterator(ae.end()));
    }

    const auto spinTreeFile = getRootCacheDir().getChildFile("cache/spinorama/tree.json");
    if (spinTreeFile.existsAsFile())
    {
        auto sp = parseSpinoramaGitHubTree(spinTreeFile.loadFileAsString(), "develop");
        loaded.insert(loaded.end(), std::make_move_iterator(sp.begin()), std::make_move_iterator(sp.end()));
    }

    const auto demoFile = getRootCacheDir().getChildFile("cache/spinorama/demo_speakers.json");
    if (demoFile.existsAsFile())
    {
        const auto parsed = juce::JSON::parse(demoFile.loadFileAsString());
        if (parsed.isArray())
        {
            for (const auto& item : *parsed.getArray())
            {
                const auto spkName = item.isString() ? item.toString() : item.getProperty("name", "").toString();
                if (spkName.isEmpty())
                    continue;
                RepoEntry e;
                e.id = "spinorama_api:" + spkName;
                e.name = spkName;
                e.measurementSource = "Spinorama API";
                e.repo = RepoKind::Spinorama;
                e.category = DeviceCategory::Speaker;
                e.peqUrl = "https://raw.githubusercontent.com/pierreaubert/spinorama/develop/datas/eq/"
                           + encodeUrlPathSegments(spkName) + "/iir-autoeq.txt";
                loaded.push_back(std::move(e));
            }
        }
    }

    for (auto& e : loaded)
        e.isCached = getCachedProfileXmlFile(e).existsAsFile();

    scanLocalProfilesLocked(loaded);

    std::lock_guard<std::mutex> lock(dataMutex);
    catalog = std::move(loaded);
}

bool RepoManager::downloadUrlToString(const juce::String& urlStr,
                                      juce::String& outBody,
                                      const juce::String& extraHeaders,
                                      int* outStatusCode) const
{
    int status = 0;
    const auto opts = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                          .withConnectionTimeoutMs(8000)
                          .withExtraHeaders(extraHeaders)
                          .withStatusCode(&status);

    auto stream = juce::URL(urlStr).createInputStream(opts);
    if (outStatusCode != nullptr)
        *outStatusCode = status;

    if (stream == nullptr || (status >= 400 && status != 0))
        return false;

    outBody = stream->readEntireStreamAsString();
    return outBody.isNotEmpty();
}

void RepoManager::refreshIndexAsync(bool forceRemote, IndexCallback callback)
{
    const juce::int64 nowMs = juce::Time::currentTimeMillis();
    {
        std::lock_guard<std::mutex> lock(dataMutex);
        if (!forceRemote && !catalog.empty() && (nowMs - lastIndexUpdateMs) < kWeeklyRefreshMs)
        {
            if (callback)
            {
                auto alive = aliveFlag;
                juce::MessageManager::callAsync([alive, callback]()
                {
                    if (alive->load(std::memory_order_acquire))
                        callback(true, "Loaded cached profile index.");
                });
            }
            return;
        }
    }

    activeJobs.fetch_add(1, std::memory_order_acq_rel);
    auto alive = aliveFlag;
    const auto apiKey = getSpinoramaApiKey();

    pool.addJob([this, alive, apiKey, callback = std::move(callback)]() mutable
    {
        std::vector<RepoEntry> merged;
        int aeCount = 0;
        int spinCount = 0;
        juce::String statusMsg;

        // 1. AutoEq README index
        {
            juce::String md;
            int code = 0;
            const bool ok = downloadUrlToString(
                "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/README.md",
                md, {}, &code);
            if (ok)
            {
                getRootCacheDir().getChildFile("cache/autoeq").createDirectory();
                getRootCacheDir().getChildFile("cache/autoeq/index_readme.md").replaceWithText(md);
                auto entries = parseAutoEqReadme(md);
                aeCount = static_cast<int>(entries.size());
                merged.insert(merged.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
            }
            else
            {
                const auto cached = getRootCacheDir().getChildFile("cache/autoeq/index_readme.md");
                if (cached.existsAsFile())
                {
                    auto entries = parseAutoEqReadme(cached.loadFileAsString());
                    aeCount = static_cast<int>(entries.size());
                    merged.insert(merged.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
                }
                statusMsg << "AutoEq remote unavailable (using cache). ";
            }
        }

        // 2. Spinorama GitHub tree (develop fallback master)
        {
            juce::String jsonText;
            int code = 0;
            juce::String usedBranch = "develop";
            bool ok = downloadUrlToString(
                "https://api.github.com/repos/pierreaubert/spinorama/git/trees/develop?recursive=1",
                jsonText, "User-Agent: OpenRefStudio/1.0\r\nAccept: application/vnd.github+json", &code);

            if (!ok)
            {
                usedBranch = "master";
                ok = downloadUrlToString(
                    "https://api.github.com/repos/pierreaubert/spinorama/git/trees/master?recursive=1",
                    jsonText, "User-Agent: OpenRefStudio/1.0\r\nAccept: application/vnd.github+json", &code);
            }

            if (ok)
            {
                getRootCacheDir().getChildFile("cache/spinorama").createDirectory();
                getRootCacheDir().getChildFile("cache/spinorama/tree.json").replaceWithText(jsonText);
                auto entries = parseSpinoramaGitHubTree(jsonText, usedBranch);
                spinCount += static_cast<int>(entries.size());
                merged.insert(merged.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
            }
            else
            {
                const auto cached = getRootCacheDir().getChildFile("cache/spinorama/tree.json");
                if (cached.existsAsFile())
                {
                    auto entries = parseSpinoramaGitHubTree(cached.loadFileAsString(), "develop");
                    spinCount += static_cast<int>(entries.size());
                    merged.insert(merged.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
                }
            }
        }

        // 3. Spinorama REST API (demo or authenticated v1)
        {
            juce::String apiJson;
            int code = 0;
            const juce::String endpoint = apiKey.isNotEmpty()
                                              ? "https://api.spinorama.org/v1/speakers"
                                              : "https://api.spinorama.org/demo/v1/speakers";
            const juce::String hdrs = apiKey.isNotEmpty()
                                          ? ("X-API-Key: " + apiKey + "\r\nUser-Agent: OpenRefStudio/1.0")
                                          : "User-Agent: OpenRefStudio/1.0";

            if (downloadUrlToString(endpoint, apiJson, hdrs, &code))
            {
                getRootCacheDir().getChildFile("cache/spinorama/demo_speakers.json").replaceWithText(apiJson);
                const auto parsed = juce::JSON::parse(apiJson);
                if (parsed.isArray())
                {
                    for (const auto& item : *parsed.getArray())
                    {
                        const auto spkName = item.isString() ? item.toString() : item.getProperty("name", "").toString();
                        if (spkName.isEmpty())
                            continue;
                        RepoEntry e;
                        e.id = "spinorama_api:" + spkName;
                        e.name = spkName;
                        e.measurementSource = "Spinorama API";
                        e.repo = RepoKind::Spinorama;
                        e.category = DeviceCategory::Speaker;
                        e.peqUrl = "https://raw.githubusercontent.com/pierreaubert/spinorama/develop/datas/eq/"
                                   + encodeUrlPathSegments(spkName) + "/iir-autoeq.txt";
                        merged.push_back(std::move(e));
                        ++spinCount;
                    }
                }
            }
        }

        for (auto& e : merged)
            e.isCached = getCachedProfileXmlFile(e).existsAsFile();

        scanLocalProfilesLocked(merged);

        {
            std::lock_guard<std::mutex> lock(dataMutex);
            catalog = std::move(merged);
            lastIndexUpdateMs = juce::Time::currentTimeMillis();
        }
        saveSettings();

        const bool anySuccess = (aeCount > 0 || spinCount > 0);
        if (statusMsg.isEmpty())
            statusMsg = "Indexed " + juce::String(aeCount) + " AutoEq + " + juce::String(spinCount) + " Spinorama profiles.";
        else
            statusMsg << "Indexed " << aeCount << " AutoEq, " << spinCount << " Spinorama.";

        activeJobs.fetch_sub(1, std::memory_order_acq_rel);

        if (callback)
        {
            juce::MessageManager::callAsync([alive, anySuccess, statusMsg, cb = std::move(callback)]()
            {
                if (alive->load(std::memory_order_acquire))
                    cb(anySuccess, statusMsg);
            });
        }
    });
}

void RepoManager::markEntryCached(const juce::String& entryId)
{
    std::lock_guard<std::mutex> lock(dataMutex);
    for (auto& e : catalog)
    {
        if (e.id == entryId)
        {
            e.isCached = true;
            break;
        }
    }
}

void RepoManager::loadOrDownloadProfileAsync(const RepoEntry& entry, ProfileCallback callback)
{
    activeJobs.fetch_add(1, std::memory_order_acq_rel);
    auto alive = aliveFlag;

    pool.addJob([this, alive, entry, callback = std::move(callback)]() mutable
    {
        bool ok = false;
        ProfileData profile;
        juce::String error;

        if (entry.repo == RepoKind::Local && entry.localFile.existsAsFile())
        {
            if (entry.localFile.hasFileExtension(".xml"))
            {
                if (auto xml = juce::parseXML(entry.localFile))
                {
                    profile = ProfileData::fromXml(*xml);
                    ok = profile.isValid();
                    if (!ok)
                        error = "Invalid cached profile XML.";
                }
                else
                {
                    error = "Failed to parse local profile XML.";
                }
            }
            else
            {
                auto res = ProfileParser::parseFile(entry.localFile);
                ok = res.ok;
                profile = std::move(res.profile);
                error = res.error;
            }
        }
        else
        {
            const auto cacheFile = getCachedProfileXmlFile(entry);
            if (cacheFile.existsAsFile())
            {
                if (auto xml = juce::parseXML(cacheFile))
                {
                    profile = ProfileData::fromXml(*xml);
                    ok = profile.isValid();
                }
            }

            if (!ok)
            {
                juce::String peqText, csvText;
                const bool gotPeq = entry.peqUrl.isNotEmpty() && downloadUrlToString(entry.peqUrl, peqText);
                const bool gotCsv = entry.csvUrl.isNotEmpty() && downloadUrlToString(entry.csvUrl, csvText);

                if (gotPeq)
                {
                    auto peqRes = ProfileParser::parseEqualizerApo(peqText, entry.name);
                    if (peqRes.ok)
                    {
                        profile = std::move(peqRes.profile);
                        profile.source = entry.repo == RepoKind::AutoEq
                                             ? ("AutoEq (" + entry.measurementSource + ")")
                                             : "Spinorama EQ";
                        profile.category = entry.category;
                        if (gotCsv)
                        {
                            auto csvRes = ProfileParser::parseAutoEqCsv(csvText, entry.name);
                            if (csvRes.ok)
                                ProfileParser::mergeCsvWithParametricEq(profile, csvRes.profile);
                        }
                        ok = true;
                    }
                }

                if (!ok && gotCsv)
                {
                    auto csvRes = ProfileParser::parseAutoEqCsv(csvText, entry.name);
                    if (csvRes.ok)
                    {
                        profile = std::move(csvRes.profile);
                        profile.source = "AutoEq (" + entry.measurementSource + ")";
                        profile.category = entry.category;
                        ok = true;
                    }
                    else
                    {
                        error = csvRes.error;
                    }
                }

                if (ok)
                {
                    cacheFile.getParentDirectory().createDirectory();
                    if (auto xml = profile.toXml("Profile"))
                        xml->writeTo(cacheFile);
                    markEntryCached(entry.id);
                }
                else if (error.isEmpty())
                {
                    error = "Download failed (offline or profile missing remotely).";
                }
            }
        }

        activeJobs.fetch_sub(1, std::memory_order_acq_rel);

        if (callback)
        {
            juce::MessageManager::callAsync([alive, ok, profile, error, cb = std::move(callback)]()
            {
                if (alive->load(std::memory_order_acquire))
                    cb(ok, profile, error);
            });
        }
    });
}

juce::File RepoManager::saveLocalProfile(const ProfileData& profile)
{
    auto dir = getLocalProfilesDir();
    dir.createDirectory();
    const auto file = dir.getChildFile(sanitizeFileName(profile.name) + ".xml");
    if (auto xml = profile.toXml("Profile"))
        xml->writeTo(file);

    loadLocalAndCachedCatalog();
    return file;
}

std::vector<RepoEntry> RepoManager::getCatalogSnapshot() const
{
    std::lock_guard<std::mutex> lock(dataMutex);
    return catalog;
}

} // namespace openref

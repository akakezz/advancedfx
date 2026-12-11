#include "DemoLibrary.h"
#include "DemoLibraryCache.h"
#include "DemoLibraryInternal.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <system_error>

namespace advancedfx
{
namespace DemoLibrary
{
namespace
{
using Internal::IsWeaponSuggestionValue;
using Internal::Lower;

const char ManifestMagic[8] = {'H', 'L', 'I', 'B', 'R', 'O', 'O', 'T'};
const char SelectionMagic[8] = {'H', 'L', 'I', 'B', 'S', 'E', 'L', '1'};


} // namespace

const char *StateName(EntryState state)
{
    switch (state)
    {
    case EntryState::Discovered: return "Not indexed";
    case EntryState::Indexed: return "Indexed";
    case EntryState::Stale: return "Needs re-index";
    case EntryState::Indexing: return "Indexing";
    case EntryState::Failed: return "Failed";
    case EntryState::Missing: return "Missing";
    }
    return "Unknown";
}

Library::~Library()
{
    Cancel();
    if (m_Worker.valid())
        m_Worker.wait();
}

void Library::Initialize(const std::filesystem::path &cacheDirectory)
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_CacheDirectory.empty())
            return;
        m_CacheDirectory = cacheDirectory;
    }
    std::error_code error;
    std::filesystem::create_directories(cacheDirectory, error);
    LoadManifest();
    LoadIndexSelection();
    LoadIndexOptions();
}

void Library::LoadManifest()
{
    std::ifstream stream(m_CacheDirectory / "library.roots", std::ios::binary);
    if (!stream)
        return;
    char magic[sizeof(ManifestMagic)]{};
    std::uint32_t count = 0;
    if (!stream.read(magic, sizeof(magic)) || std::memcmp(magic, ManifestMagic, sizeof(magic)) ||
        !CacheStorage::ReadValue(stream, count) || count > 4096)
        return;
    std::vector<std::filesystem::path> roots;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string value;
        if (!CacheStorage::ReadString(stream, value))
            return;
        roots.push_back(std::filesystem::u8path(value));
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Roots = std::move(roots);
}

void Library::SaveManifest() const
{
    std::vector<std::filesystem::path> roots;
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        roots = m_Roots;
        directory = m_CacheDirectory;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error)
        return;
    auto temporary = directory / "library.roots.tmp";
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream)
        return;
    stream.write(ManifestMagic, sizeof(ManifestMagic));
    const auto count = static_cast<std::uint32_t>(roots.size());
    if (!CacheStorage::WriteValue(stream, count))
        return;
    for (const auto &root : roots)
        if (!CacheStorage::WriteString(stream, CacheStorage::PathText(root)))
            return;
    stream.close();
    if (!stream)
        return;
    auto destination = directory / "library.roots";
    std::filesystem::remove(destination, error);
    error.clear();
    std::filesystem::rename(temporary, destination, error);
}

void Library::LoadIndexSelection()
{
    std::ifstream stream(m_CacheDirectory / "library.index-selection", std::ios::binary);
    if (!stream) return;
    char magic[sizeof(SelectionMagic)]{};
    std::uint32_t count = 0;
    if (!stream.read(magic, sizeof(magic)) || std::memcmp(magic, SelectionMagic, sizeof(magic)) ||
        !CacheStorage::ReadValue(stream, count) || count > 1000000)
        return;
    std::unordered_set<std::string> disabled;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string path;
        if (!CacheStorage::ReadString(stream, path)) return;
        disabled.insert(CacheStorage::PathKey(std::filesystem::u8path(path)));
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_DisabledIndexFiles = std::move(disabled);
}

void Library::SaveIndexSelection() const
{
    std::unordered_set<std::string> disabled;
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        disabled = m_DisabledIndexFiles;
        directory = m_CacheDirectory;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return;
    const auto temporary = directory / "library.index-selection.tmp";
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) return;
    stream.write(SelectionMagic, sizeof(SelectionMagic));
    const auto count = static_cast<std::uint32_t>(disabled.size());
    if (!CacheStorage::WriteValue(stream, count)) return;
    std::vector<std::string> ordered(disabled.begin(), disabled.end());
    std::sort(ordered.begin(), ordered.end());
    for (const auto &path : ordered)
        if (!CacheStorage::WriteString(stream, path)) return;
    stream.close();
    if (!stream) return;
    const auto destination = directory / "library.index-selection";
    std::filesystem::remove(destination, error);
    error.clear();
    std::filesystem::rename(temporary, destination, error);
}

void Library::LoadIndexOptions()
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    std::ifstream stream(directory / "library.index-options", std::ios::binary);
    if (!stream) return;
    const char magic[8] = {'H', 'L', 'I', 'D', 'X', 'O', 'P', 'T'};
    char actual[8]{};
    std::uint32_t version = 0;
    if (!stream.read(actual, sizeof(actual)) || std::memcmp(actual, magic, sizeof(magic)) ||
        !CacheStorage::ReadValue(stream, version) || version < 1 || version > 6) return;

    DemoTimeline::IndexOptions options;
    const std::size_t storedCategoryCount = version >= 6 ? DemoTimeline::CategoryCount :
        version >= 3 ? DemoTimeline::CategoryCount - 1 : 9;
    const std::size_t optionCount = 3 + (version >= 4 ? 1 : 0) + (version >= 6 ? 1 : 0);
    std::uint8_t values[DemoTimeline::CategoryCount + 5]{};
    if (!stream.read(reinterpret_cast<char *>(values),
        static_cast<std::streamsize>(storedCategoryCount + optionCount))) return;

    if (version >= 6)
    {
        for (std::size_t i = 0; i < DemoTimeline::CategoryCount; ++i)
            options.Categories[i] = values[i] != 0;
    }
    else if (version >= 5)
    {
        // v5 stored: Status, Rounds, Objectives, Players, Buildings, Combat,
        // Support, Movement, Special, Other. Deaths now has its own slot.
        for (std::size_t i = 0; i < 6; ++i) options.Categories[i] = values[i] != 0;
        options.Categories[6] = true;
        for (std::size_t i = 6; i < storedCategoryCount; ++i)
            options.Categories[i + 1] = values[i] != 0;
    }
    else
    {
        // Older files put Deaths in slot 0 and did not have Status effects.
        options.Categories[0] = true;
        options.Categories[1] = values[1] != 0;
        options.Categories[2] = values[2] != 0;
        options.Categories[3] = values[3] != 0;
        options.Categories[4] = values[4] != 0;
        options.Categories[5] = values[5] != 0;
        options.Categories[6] = values[0] != 0;
        for (std::size_t i = 6; i < storedCategoryCount; ++i)
            options.Categories[i + 1] = values[i] != 0;
        if (storedCategoryCount == 9) options.Categories[10] = true;
    }

    const std::size_t optionOffset = storedCategoryCount;
    options.IncludeRoutineDamage = values[optionOffset] != 0;
    options.IncludeRoutineHealing = values[optionOffset + 1] != 0;
    options.IncludeFrequentEvents = values[optionOffset + 2] != 0;
    options.EnableNetworkReconstruction = version < 4 || values[optionOffset + 3] != 0;
    options.CollectPropertyCoverageDiagnostics = version >= 6 && values[optionOffset + 4] != 0;
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_IndexOptions = options;
    ++m_CatalogGeneration;
    m_NetworkDiagnosticsDirty = true;
}

void Library::SaveIndexOptions() const
{
    std::filesystem::path directory;
    DemoTimeline::IndexOptions options;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
        options = m_IndexOptions;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return;

    const auto temporary = directory / "library.index-options.tmp";
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) return;
    const char magic[8] = {'H', 'L', 'I', 'D', 'X', 'O', 'P', 'T'};
    const std::uint32_t version = 6;
    const std::uint8_t values[DemoTimeline::CategoryCount + 5] = {
        std::uint8_t(options.Categories[0]), std::uint8_t(options.Categories[1]),
        std::uint8_t(options.Categories[2]), std::uint8_t(options.Categories[3]),
        std::uint8_t(options.Categories[4]), std::uint8_t(options.Categories[5]),
        std::uint8_t(options.Categories[6]), std::uint8_t(options.Categories[7]),
        std::uint8_t(options.Categories[8]), std::uint8_t(options.Categories[9]),
        std::uint8_t(options.Categories[10]),
        std::uint8_t(options.IncludeRoutineDamage),
        std::uint8_t(options.IncludeRoutineHealing), std::uint8_t(options.IncludeFrequentEvents),
        std::uint8_t(options.EnableNetworkReconstruction),
        std::uint8_t(options.CollectPropertyCoverageDiagnostics)
    };
    stream.write(magic, sizeof(magic));
    if (!CacheStorage::WriteValue(stream, version)) return;
    stream.write(reinterpret_cast<const char *>(values), sizeof(values));
    stream.close();
    if (!stream) return;

    const auto destination = directory / "library.index-options";
    std::filesystem::remove(destination, error);
    error.clear();
    std::filesystem::rename(temporary, destination, error);
    if (error) std::filesystem::remove(temporary, error);
}

DemoTimeline::IndexOptions Library::GetIndexOptions() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_IndexOptions;
}

void Library::SetIndexOptions(const DemoTimeline::IndexOptions &options)
{
    if (IsBusy()) return;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_IndexOptions.Fingerprint() == options.Fingerprint()) return;
        m_IndexOptions = options;
        ++m_CatalogGeneration;
        m_NetworkDiagnosticsDirty = true;
        m_SearchSessionIndex.reset();
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    }
    SaveIndexOptions();
    Refresh();
}

std::vector<DemoTimeline::EventTypeInfo> Library::EventCatalog(const std::filesystem::path &sourceRoot) const
{
    const auto scopeKey = sourceRoot.empty() ? std::string() : CacheStorage::PathKey(sourceRoot);
    std::vector<Entry> entries;
    std::filesystem::path cacheDirectory;
    std::uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        generation = m_CatalogGeneration;
        auto cached = m_EventCatalogs.find(scopeKey);
        if (cached != m_EventCatalogs.end() && cached->second.first == generation)
            return cached->second.second;
        entries = m_Entries;
        cacheDirectory = m_CacheDirectory;
    }
    const auto fingerprint = GetIndexOptions().Fingerprint();
    std::map<std::string, DemoTimeline::EventTypeInfo> merged;
    for (const auto &entry : entries)
    {
        if (entry.State != EntryState::Indexed ||
            (!scopeKey.empty() && CacheStorage::PathKey(entry.SourceRoot) != scopeKey))
            continue;
        CacheStorage::CacheHeader header;
        if (!CacheStorage::ReadCacheFile(CacheStorage::CacheFile(cacheDirectory, entry.File), entry.File, nullptr, &header, fingerprint))
            continue;
        for (const auto &item : header.EventTypes)
        {
            auto &target = merged[item.Name];
            target.Name = item.Name;
            target.Kind = item.Kind;
            auto addSaturated = [](std::uint32_t &total, std::uint32_t value) {
                total = value > (std::numeric_limits<std::uint32_t>::max)() - total
                    ? (std::numeric_limits<std::uint32_t>::max)() : total + value;
            };
            addSaturated(target.Count, item.Count);
            addSaturated(target.SeenCount, item.SeenCount);
            addSaturated(target.DescriptorDemoCount, item.DescriptorDemoCount);
        }
    }
    std::vector<DemoTimeline::EventTypeInfo> result;
    result.reserve(merged.size());
    for (auto &item : merged) result.push_back(std::move(item.second));
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_CatalogGeneration == generation)
            m_EventCatalogs[scopeKey] = std::make_pair(generation, result);
    }
    return result;
}

NetworkDiagnosticsSummary Library::NetworkDiagnostics() const
{
    std::vector<Entry> entries;
    std::filesystem::path cacheDirectory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_NetworkDiagnosticsDirty) return m_NetworkDiagnostics;
        entries = m_Entries;
        cacheDirectory = m_CacheDirectory;
    }

    NetworkDiagnosticsSummary result;
    std::map<std::string, std::uint64_t> properties;
    const auto fingerprint = GetIndexOptions().Fingerprint();
    auto add = [](std::uint64_t &total, std::uint64_t value) {
        total = value > (std::numeric_limits<std::uint64_t>::max)() - total
            ? (std::numeric_limits<std::uint64_t>::max)() : total + value;
    };
    for (const auto &entry : entries)
    {
        if (entry.State != EntryState::Indexed) continue;
        CacheStorage::CacheHeader header;
        if (!CacheStorage::ReadCacheFile(CacheStorage::CacheFile(cacheDirectory, entry.File), entry.File, nullptr, &header, fingerprint))
            continue;
        add(result.IndexedDemos, 1);
        add(result.ReadProcessingMilliseconds, header.ReadProcessingMilliseconds);
        add(result.CacheWriteMilliseconds, header.CacheWriteMilliseconds);
        add(result.NativeParseMilliseconds, header.NativeParseMilliseconds);
        if (!header.EntityStateParsed)
        {
            if (header.EntityStateError == DemoTimeline::NetworkReconstructionDisabledMessage)
                add(result.DisabledDemos, 1);
            else
                add(result.UnavailableDemos, 1);
            continue;
        }
        add(result.ParsedDemos, 1);
        add(result.ServerClasses, header.EntityServerClassCount);
        add(result.EntityChanges, header.EntityChangeCount);
        add(result.TrackedPlayers, header.EntityPlayerCount);
        add(result.DerivedEventsGenerated, header.EntityDerivedEventCount);
        add(result.DerivedEventsMerged, header.EntityDerivedEventMerged);
        add(result.DerivedEventsDropped, header.EntityDerivedEventDropped);
        add(result.TemporaryEntitiesDecoded, header.EntityTempEntityCount);
        add(result.SoundsDecoded, header.EntitySoundCount);
        add(result.SubdecodeWarnings, header.EntitySubdecodeErrors);
        add(result.UnmappedPropertyChanges, header.EntityUnmappedPropertyChanges);
        add(result.NetworkParseMilliseconds, header.EntityParseMilliseconds);
        add(result.NetworkFinalizeMilliseconds, header.EntityFinalizeMilliseconds);
        for (const auto &property : header.EntityUnmappedProperties)
            add(properties[property.Name], property.ChangeCount);
    }

    std::vector<std::pair<std::string, std::uint64_t>> ranked(properties.begin(), properties.end());
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
    });
    const std::size_t propertyLimit = (std::min)(ranked.size(), std::size_t(12));
    result.UnmappedProperties.reserve(propertyLimit);
    for (std::size_t i = 0; i < propertyLimit; ++i)
    {
        DemoTimeline::EntityPropertyStat item;
        item.Name = ranked[i].first;
        item.ChangeCount = static_cast<std::uint32_t>((std::min)(ranked[i].second,
            static_cast<std::uint64_t>((std::numeric_limits<std::uint32_t>::max)())));
        result.UnmappedProperties.push_back(std::move(item));
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_NetworkDiagnostics = result;
        m_NetworkDiagnosticsDirty = false;
    }
    return result;
}

SuggestionCatalog Library::AutocompleteCatalog(const std::filesystem::path &sourceRoot) const
{
    const auto scopeKey = sourceRoot.empty() ? std::string() : CacheStorage::PathKey(sourceRoot);
    std::vector<Entry> entries;
    std::filesystem::path cacheDirectory;
    std::uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        generation = m_CatalogGeneration;
        auto cached = m_AutocompleteCatalogs.find(scopeKey);
        if (cached != m_AutocompleteCatalogs.end() && cached->second.first == generation)
            return cached->second.second;
        entries = m_Entries;
        cacheDirectory = m_CacheDirectory;
    }

    std::map<std::string, std::string> demos, maps, players, weapons, conditions;
    const auto fingerprint = GetIndexOptions().Fingerprint();
    for (const auto &entry : entries)
    {
        if (entry.State != EntryState::Indexed ||
            (!scopeKey.empty() && CacheStorage::PathKey(entry.SourceRoot) != scopeKey))
            continue;
        CacheStorage::CacheHeader header;
        if (!CacheStorage::ReadCacheFile(CacheStorage::CacheFile(cacheDirectory, entry.File), entry.File, nullptr, &header, fingerprint))
            continue;
        const auto filename = entry.File.filename().u8string();
        if (!filename.empty()) demos.emplace(Lower(filename), filename);
        if (!header.Map.empty()) maps.emplace(Lower(header.Map), header.Map);
        auto addPlayerSuggestion = [&](const std::string &value) {
            if (!DemoTimeline::IsPlayerNameValue(value)) return;
            const std::string lowered = Lower(value);
            const bool weaponValue = std::any_of(header.WeaponValues.begin(), header.WeaponValues.end(),
                [&](const std::string &weapon) { return Lower(weapon) == lowered; });
            if (!weaponValue) players.emplace(lowered, value);
        };
        for (const auto &value : header.PlayerNames)
        {
            // Version-7 caches may have been built by the old broad "*_name"
            // collector. Remove kill-feed sentences and weapon labels, and split
            // old comma-joined capper names, without invalidating existing caches.
            std::size_t begin = 0;
            while (begin < value.size())
            {
                const auto end = value.find(", ", begin);
                addPlayerSuggestion(value.substr(begin, end == std::string::npos ? end : end - begin));
                if (end == std::string::npos) break;
                begin = end + 2;
            }
        }
        for (const auto &value : header.WeaponValues)
            if (IsWeaponSuggestionValue(value)) weapons.emplace(Lower(value), value);
        for (const auto &value : header.ConditionValues)
            if (!value.empty()) conditions.emplace(Lower(value), value);
    }

    SuggestionCatalog result;
    for (const auto &item : demos) result.Demos.push_back(item.second);
    for (const auto &item : maps) result.Maps.push_back(item.second);
    for (const auto &item : players) result.Players.push_back(item.second);
    for (const auto &item : weapons) result.Weapons.push_back(item.second);
    for (const auto &item : conditions) result.Conditions.push_back(item.second);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_CatalogGeneration == generation)
            m_AutocompleteCatalogs[scopeKey] = std::make_pair(generation, result);
    }
    return result;
}

bool Library::AddFolder(const std::filesystem::path &folder, std::string *errorText)
{
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error) || error)
    {
        if (errorText) *errorText = "The selected path is not an accessible directory.";
        return false;
    }
    const auto root = CacheStorage::Canonical(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto key = CacheStorage::PathKey(root);
        const bool exists = std::any_of(m_Roots.begin(), m_Roots.end(), [&](const auto &item) {
            return CacheStorage::PathKey(item) == key;
        });
        if (!exists)
            m_Roots.push_back(root);
    }
    SaveManifest();
    Refresh();
    return true;
}

bool Library::RemoveFolder(const std::filesystem::path &folder, std::string *errorText)
{
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }
    const auto key = CacheStorage::PathKey(folder);
    bool removed = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto found = std::remove_if(m_Roots.begin(), m_Roots.end(), [&](const auto &root) {
            return CacheStorage::PathKey(root) == key;
        });
        removed = found != m_Roots.end();
        m_Roots.erase(found, m_Roots.end());
    }
    if (!removed)
    {
        if (errorText) *errorText = "That folder is not registered in the demo library.";
        return false;
    }
    SaveManifest();
    Refresh();
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        // Entries that are still found through another configured root remain
        // in the refreshed list. Remove only the now-untracked missing entries.
        m_Entries.erase(std::remove_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &entry) {
            return CacheStorage::PathKey(entry.SourceRoot) == key && entry.State == EntryState::Missing;
        }), m_Entries.end());
    }
    return true;
}

void Library::SetEntryIndexEnabled(const std::filesystem::path &file, bool enabled)
{
    const auto key = CacheStorage::PathKey(file);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (enabled) m_DisabledIndexFiles.erase(key);
        else m_DisabledIndexFiles.insert(key);
        for (auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.File) == key)
            {
                entry.IndexEnabled = enabled;
                break;
            }
    }
    SaveIndexSelection();
}

void Library::SetFolderIndexEnabled(const std::filesystem::path &folder, bool enabled)
{
    const auto key = CacheStorage::PathKey(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.SourceRoot) == key)
            {
                const auto fileKey = CacheStorage::PathKey(entry.File);
                if (enabled) m_DisabledIndexFiles.erase(fileKey);
                else m_DisabledIndexFiles.insert(fileKey);
                entry.IndexEnabled = enabled;
            }
    }
    SaveIndexSelection();
}

bool Library::DeleteCacheForFile(const std::filesystem::path &file, std::string *errorText)
{
    if (IsBusy())
    {
        if (errorText) *errorText = "Wait for the current library operation to finish.";
        return false;
    }
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    std::error_code error;
    const auto cacheFile = CacheStorage::CacheFile(directory, file);
    const bool removed = std::filesystem::remove(cacheFile, error);
    if (error)
    {
        if (errorText) *errorText = "Could not delete cache file: " + error.message();
        return false;
    }
    (void)removed; // An already absent cache is also a successful clear operation.
    EntryState newState = EntryState::Missing;
    error.clear();
    if (std::filesystem::is_regular_file(file, error) && !error)
        newState = EntryState::Discovered;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ++m_CatalogGeneration;
        m_NetworkDiagnosticsDirty = true;
        m_SearchSessionIndex.reset();
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
        for (auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.File) == CacheStorage::PathKey(file))
            {
                entry.State = newState;
                entry.EventCount = 0;
                entry.CacheBytes = 0;
                entry.CategoryCounts = {};
                entry.Map.clear();
                entry.Error.clear();
                break;
            }
    }
    return true;
}

std::size_t Library::DeleteCachesForFolder(const std::filesystem::path &folder, std::size_t *failed)
{
    if (failed) *failed = 0;
    if (IsBusy())
    {
        if (failed) *failed = 1;
        return 0;
    }
    std::vector<std::filesystem::path> files;
    const auto key = CacheStorage::PathKey(folder);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (const auto &entry : m_Entries)
            if (CacheStorage::PathKey(entry.SourceRoot) == key)
                files.push_back(entry.File);
    }
    std::size_t removed = 0;
    for (const auto &file : files)
    {
        std::error_code error;
        const bool hadCache = std::filesystem::exists(CacheStorage::CacheFile(m_CacheDirectory, file), error) && !error;
        std::string reason;
        if (!DeleteCacheForFile(file, &reason))
        {
            if (failed) ++*failed;
        }
        else if (hadCache)
            ++removed;
    }
    return removed;
}

std::size_t Library::DeleteCachesForEnabledDemos(std::size_t *failed)
{
    if (failed) *failed = 0;
    if (IsBusy())
    {
        if (failed) *failed = 1;
        return 0;
    }
    std::vector<std::filesystem::path> files;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (const auto &entry : m_Entries)
            if (entry.IndexEnabled)
                files.push_back(entry.File);
    }
    std::size_t removed = 0;
    for (const auto &file : files)
    {
        std::error_code error;
        const bool hadCache = std::filesystem::exists(CacheStorage::CacheFile(m_CacheDirectory, file), error) && !error;
        std::string reason;
        if (!DeleteCacheForFile(file, &reason))
        {
            if (failed) ++*failed;
        }
        else if (hadCache)
            ++removed;
    }
    return removed;
}

void Library::Refresh()
{
    if (IsBusy())
        return;
    const auto roots = Roots();
    const auto optionsFingerprint = GetIndexOptions().Fingerprint();
    std::unordered_set<std::string> disabledFiles;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        disabledFiles = m_DisabledIndexFiles;
    }
    std::map<std::string, Entry> discovered;
    for (const auto &root : roots)
    {
        std::error_code error;
        if (!std::filesystem::is_directory(root, error) || error)
            continue;
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, error), end;
        for (; it != end; it.increment(error))
        {
            if (error)
            {
                error.clear();
                continue;
            }
            if (!it->is_regular_file(error) || error)
            {
                error.clear();
                continue;
            }
            auto extension = Lower(it->path().extension().string());
            if (extension != ".dem")
                continue;
            Entry entry;
            entry.File = CacheStorage::Canonical(it->path());
            entry.SourceRoot = CacheStorage::BestMatchingRoot(roots, entry.File);
            entry.IndexEnabled = disabledFiles.count(CacheStorage::PathKey(entry.File)) == 0;
            try
            {
                entry.Size = std::filesystem::file_size(entry.File);
                entry.Modified = CacheStorage::ModifiedTime(entry.File);
                CacheStorage::CacheHeader header;
                const auto cacheFile = CacheStorage::CacheFile(m_CacheDirectory, entry.File);
                if (CacheStorage::ReadCacheFile(cacheFile, entry.File, nullptr, &header, optionsFingerprint))
                {
                    entry.State = EntryState::Indexed;
                    entry.EventCount = header.EventCount;
                    entry.Map = header.Map;
                    entry.CategoryCounts = header.CategoryCounts;
                    entry.CacheBytes = std::filesystem::file_size(cacheFile);
                }
                else
                {
                    entry.State = std::filesystem::exists(CacheStorage::CacheFile(m_CacheDirectory, entry.File))
                                      ? EntryState::Stale : EntryState::Discovered;
                }
            }
            catch (const std::exception &e)
            {
                entry.State = EntryState::Failed;
                entry.Error = e.what();
            }
            const auto entryKey = CacheStorage::PathKey(entry.File);
            auto existing = discovered.find(entryKey);
            if (existing == discovered.end() ||
                CacheStorage::PathKey(entry.SourceRoot).size() > CacheStorage::PathKey(existing->second.SourceRoot).size())
                discovered[entryKey] = std::move(entry);
        }
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_CatalogGeneration;
    m_NetworkDiagnosticsDirty = true;
    m_SearchSessionIndex.reset();
    m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    for (auto &old : m_Entries)
        if (!discovered.count(CacheStorage::PathKey(old.File)))
        {
            old.State = EntryState::Missing;
            old.Error.clear();
        }
    for (auto &item : discovered)
    {
        auto found = std::find_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &entry) {
            return CacheStorage::PathKey(entry.File) == item.first;
        });
        if (found == m_Entries.end())
            m_Entries.push_back(std::move(item.second));
        else
            *found = std::move(item.second);
    }
    std::sort(m_Entries.begin(), m_Entries.end(), [](const Entry &a, const Entry &b) {
        return CacheStorage::PathKey(a.File) < CacheStorage::PathKey(b.File);
    });
}

bool Library::StartIndexing()
{
    Poll();
    std::vector<std::filesystem::path> files;
    DemoTimeline::IndexOptions options;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Worker.valid())
            return false;
        for (const auto &entry : m_Entries)
            if (entry.IndexEnabled && (entry.State == EntryState::Discovered ||
                entry.State == EntryState::Stale || entry.State == EntryState::Failed))
                files.push_back(entry.File);
        if (files.empty())
            return false;
        m_Cancel = std::make_shared<std::atomic_bool>(false);
        m_Progress = std::make_shared<std::atomic<float>>(0.0f);
        m_CurrentFile.clear();
        m_Completed = 0;
        m_Total = files.size();
        options = m_IndexOptions;
    }
    auto cancel = m_Cancel;
    auto progress = m_Progress;
    try
    {
        m_Worker = std::async(std::launch::async, [this, files, cancel, progress, options]() {
            IndexFiles(files, cancel, progress, options);
        });
    }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_CurrentFile = "Could not start the indexing worker.";
        m_Total = 0;
        return false;
    }
    return true;
}

void Library::IndexFiles(const std::vector<std::filesystem::path> &files,
                         const std::shared_ptr<std::atomic_bool> &cancel,
                         const std::shared_ptr<std::atomic<float>> &progress,
                         const DemoTimeline::IndexOptions &options)
{
    for (std::size_t i = 0; i < files.size(); ++i)
    {
        if (cancel->load())
            break;
        const auto &file = files[i];
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_CurrentFile = CacheStorage::PathText(file);
            for (auto &entry : m_Entries)
                if (CacheStorage::PathKey(entry.File) == CacheStorage::PathKey(file))
                {
                    entry.State = EntryState::Indexing;
                    entry.Error.clear();
                    break;
                }
        }
        progress->store(0.0f);
        try
        {
            auto index = DemoTimeline::Read(file, *cancel, *progress, options);
            if (cancel->load() || index.Error == "Indexing cancelled")
            {
                UpdateEntry(file, EntryState::Stale, 0, std::string(), "Cancelled");
                break;
            }
            if (!index.Error.empty())
            {
                UpdateEntry(file, EntryState::Failed, 0, std::string(), index.Error);
            }
            else
            {
                std::string cacheError;
                if (SaveCached(index, &cacheError))
                    UpdateEntry(file, EntryState::Indexed, index.Events.size(), index.Map);
                else
                    UpdateEntry(file, EntryState::Failed, 0, std::string(), cacheError.empty()
                        ? "Could not write the persistent event index (unspecified cache error)." : cacheError);
            }
        }
        catch (const std::exception &error)
        {
            // A filesystem/allocation exception outside DemoTimeline::Read's
            // parser guard must fail this file, not strand it as Indexing while
            // the async worker exits and Poll() suppresses the exception.
            UpdateEntry(file, EntryState::Failed, 0, std::string(), error.what());
        }
        catch (...)
        {
            UpdateEntry(file, EntryState::Failed, 0, std::string(), "Unexpected error while indexing this demo.");
        }
        progress->store(1.0f);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Completed = i + 1;
        }
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_CurrentFile.clear();
}

void Library::UpdateEntry(const std::filesystem::path &file, EntryState state,
                          std::size_t eventCount, const std::string &map, const std::string &error)
{
    std::filesystem::path cacheDirectory;
    std::uint64_t fingerprint = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        cacheDirectory = m_CacheDirectory;
        fingerprint = m_IndexOptions.Fingerprint();
    }
    CacheStorage::CacheHeader header;
    std::uint64_t cacheBytes = 0;
    const bool haveHeader = state == EntryState::Indexed &&
        CacheStorage::ReadCacheFile(CacheStorage::CacheFile(cacheDirectory, file), file, nullptr, &header, fingerprint);
    if (haveHeader)
    {
        std::error_code ec;
        cacheBytes = std::filesystem::file_size(CacheStorage::CacheFile(cacheDirectory, file), ec);
        if (ec) cacheBytes = 0;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_CatalogGeneration;
    m_NetworkDiagnosticsDirty = true;
    for (auto &entry : m_Entries)
        if (CacheStorage::PathKey(entry.File) == CacheStorage::PathKey(file))
        {
            entry.State = state;
            entry.EventCount = eventCount;
            if (!map.empty()) entry.Map = map;
            entry.Error = error;
            entry.CacheBytes = haveHeader ? cacheBytes : 0;
            entry.CategoryCounts = haveHeader ? header.CategoryCounts : std::array<std::uint32_t, DemoTimeline::CategoryCount>{};
            if (haveHeader && !header.Map.empty()) entry.Map = header.Map;
            if (state == EntryState::Indexed)
            {
                std::error_code ec;
                entry.Size = std::filesystem::file_size(file, ec);
                try { entry.Modified = CacheStorage::ModifiedTime(file); } catch (...) {}
            }
            break;
        }
}

void Library::Cancel()
{
    auto cancel = m_Cancel;
    if (cancel)
        cancel->store(true);
}

void Library::Poll()
{
    if (m_Worker.valid() && m_Worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try { m_Worker.get(); }
        catch (...) {}
    }
}

bool Library::IsBusy() const
{
    return m_Worker.valid() && m_Worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

float Library::Progress() const
{
    auto progress = m_Progress;
    return progress ? progress->load() : 0.0f;
}

std::string Library::CurrentFile() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CurrentFile;
}

std::size_t Library::CompletedCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Completed;
}

std::size_t Library::TotalCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Total;
}

std::vector<std::filesystem::path> Library::Roots() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Roots;
}

std::vector<Entry> Library::Entries() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Entries;
}



bool Library::LoadCached(const std::filesystem::path &file, DemoTimeline::Index &out) const
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    const auto fingerprint = GetIndexOptions().Fingerprint();
    CacheStorage::CacheHeader header;
    const auto cacheFile = CacheStorage::CacheFile(directory, file);
    if (!CacheStorage::ReadCacheFile(cacheFile, file, &out, &header, fingerprint))
        return false;
    // Versions 20 through 25 remain readable when their index fingerprint still
    // matches. Rewrite a compatible cache in the current format without reparsing.
    if (header.Version < CacheStorage::CacheVersion)
    {
        std::string ignoredFailure;
        CacheStorage::WriteCacheFile(cacheFile, out, &ignoredFailure);
    }
    return true;
}

bool Library::SaveCached(const DemoTimeline::Index &index, std::string *failureReason) const
{
    std::filesystem::path directory;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        directory = m_CacheDirectory;
    }
    return CacheStorage::WriteCacheFile(CacheStorage::CacheFile(directory, index.File), index, failureReason);
}

std::filesystem::path Library::CacheDirectory() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CacheDirectory;
}

} // namespace DemoLibrary
} // namespace advancedfx

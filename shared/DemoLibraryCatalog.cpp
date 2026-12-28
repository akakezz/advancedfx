#include "DemoLibrary.h"
#include "DemoLibraryCache.h"
#include "DemoLibraryInternal.h"

#include <algorithm>
#include <limits>
#include <map>
#include <utility>

namespace advancedfx
{
namespace DemoLibrary
{
namespace
{
using Internal::IsWeaponSuggestionValue;
using Internal::Lower;
} // namespace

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
    std::uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_NetworkDiagnosticsDirty) return m_NetworkDiagnostics;
        generation = m_CatalogGeneration;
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
        // A refresh/profile change may publish a new catalog while the worker
        // is reading cache headers. Never let that older snapshot become the
        // internal "clean" diagnostics cache for the newer catalog.
        if (m_CatalogGeneration == generation)
        {
            m_NetworkDiagnostics = result;
            m_NetworkDiagnosticsDirty = false;
        }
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

} // namespace DemoLibrary
} // namespace advancedfx

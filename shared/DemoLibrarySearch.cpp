#include "DemoLibrary.h"
#include "DemoLibraryCache.h"
#include "DemoLibraryInternal.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace advancedfx
{
namespace DemoLibrary
{
namespace
{
using Internal::IsWeaponSuggestionValue;
using Internal::Lower;

constexpr std::size_t SearchResultPageCacheBudgetBytes = 32u * 1024u * 1024u;

void AppendSearchCacheKeyPart(std::string &key, const std::string &value)
{
    key += std::to_string(value.size());
    key.push_back(':');
    key += value;
    key.push_back('\0');
}

std::string SearchResultPageCacheKey(const SearchFilters &filters,
                                     const SearchCursor &cursor,
                                     std::size_t limit,
                                     std::uint64_t catalogGeneration)
{
    std::string key;
    key.reserve(256);
    AppendSearchCacheKeyPart(key, filters.Text);
    AppendSearchCacheKeyPart(key, filters.Demo);
    AppendSearchCacheKeyPart(key, filters.SourceRoot.empty()
        ? std::string() : CacheStorage::PathKey(filters.SourceRoot));
    AppendSearchCacheKeyPart(key, filters.Map);
    AppendSearchCacheKeyPart(key, filters.Event);
    AppendSearchCacheKeyPart(key, filters.Player);
    AppendSearchCacheKeyPart(key, filters.Weapon);
    AppendSearchCacheKeyPart(key, filters.AttackerClass);
    AppendSearchCacheKeyPart(key, filters.VictimClass);
    AppendSearchCacheKeyPart(key, filters.AssisterClass);
    AppendSearchCacheKeyPart(key, filters.AttackerTeam);
    AppendSearchCacheKeyPart(key, filters.VictimTeam);
    AppendSearchCacheKeyPart(key, filters.AssisterTeam);
    AppendSearchCacheKeyPart(key, filters.SpecialKill);
    AppendSearchCacheKeyPart(key, filters.DeathType);
    AppendSearchCacheKeyPart(key, filters.DeathCritical);
    AppendSearchCacheKeyPart(key, filters.Condition);
    AppendSearchCacheKeyPart(key, filters.MedigunType);
    AppendSearchCacheKeyPart(key, filters.Moment);
    AppendSearchCacheKeyPart(key, filters.PlayerClass);
    AppendSearchCacheKeyPart(key, filters.PlayerTeam);
    AppendSearchCacheKeyPart(key, filters.Attacker);
    AppendSearchCacheKeyPart(key, filters.Victim);
    AppendSearchCacheKeyPart(key, filters.Assister);
    for (bool selected : filters.Categories)
        key.push_back(selected ? '1' : '0');
    key.push_back(filters.AirshotsOnly ? '1' : '0');
    key.push_back(filters.RecorderDeathsOnly ? '1' : '0');
    key += std::to_string(filters.MinTick);
    key.push_back(':');
    key += std::to_string(filters.MaxTick);
    key.push_back(':');
    key += std::to_string(cursor.EntryIndex);
    key.push_back(':');
    key += std::to_string(cursor.EventIndex);
    key.push_back(cursor.Complete ? '1' : '0');
    key += std::to_string(limit);
    key.push_back(':');
    key += std::to_string(catalogGeneration);
    return key;
}


void AddSearchTrigramTerms(const std::string &value, const char *prefix,
                             std::vector<std::string> &terms)
{
    if (value.size() < 3) return;
    const auto lowered = Lower(value);
    for (std::size_t i = 0; i + 2 < lowered.size(); ++i)
        terms.push_back(std::string(prefix) + lowered.substr(i, 3));
}

void AddSearchTextLookupTerms(const std::string &value, std::vector<std::string> &terms)
{
    AddSearchTrigramTerms(value, "T", terms);
}

std::string CompactWeaponLookupValue(std::string value)
{
    value = Lower(std::move(value));
    value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) {
        return c == ' ' || c == '_' || c == '-' || c == '\\t';
    }), value.end());
    return value;
}

void AddRoleLookupTerm(std::vector<std::string> &terms, const char *role,
                       char kind, const std::string &value,
                       const std::vector<std::string> &supported)
{
    if (value.empty()) return;
    const auto lowered = Lower(value);
    if (std::find(supported.begin(), supported.end(), lowered) == supported.end())
        return; // Unknown aliases retain the authoritative event-by-event fallback.
    terms.push_back(std::string("R:") + role + ":" + kind + ":" + lowered);
}

std::vector<std::string> BuildSearchLookupTerms(
    const SearchFilters &filters,
    const std::string &textNeedle,
    const std::string &eventNeedle,
    const std::string &playerNeedle,
    const std::string &weaponValueNeedle,
    const std::string &attackerNeedle,
    const std::string &victimNeedle,
    const std::string &assisterNeedle,
    const std::string &deathType,
    const std::string &deathCritical,
    const std::string &moment,
    const std::string &medigunType,
    const std::string &attackerClass,
    const std::string &victimClass,
    const std::string &assisterClass,
    const std::string &playerClass,
    const std::string &attackerTeam,
    const std::string &victimTeam,
    const std::string &assisterTeam,
    const std::string &playerTeam)
{
    std::vector<std::string> terms;
    AddSearchTextLookupTerms(textNeedle, terms);
    AddSearchTextLookupTerms(eventNeedle, terms);
    AddSearchTextLookupTerms(playerNeedle, terms);
    if (!filters.Weapon.empty() && filters.Weapon[0] == '#')
    {
        if (!weaponValueNeedle.empty())
            terms.push_back("WID:" + Lower(weaponValueNeedle));
    }
    else
        AddSearchTrigramTerms(CompactWeaponLookupValue(weaponValueNeedle), "WN:", terms);
    AddSearchTextLookupTerms(attackerNeedle, terms);
    AddSearchTextLookupTerms(victimNeedle, terms);
    AddSearchTextLookupTerms(assisterNeedle, terms);

    if (!filters.Condition.empty())
        terms.push_back("COND"); // Includes derived condition-change records outside StatusEffects.
    if (!filters.SpecialKill.empty() || !deathType.empty() || !deathCritical.empty())
        terms.push_back("N:player_death");
    if (!deathType.empty())
        terms.push_back("D:" + Lower(deathType));
    if (!deathCritical.empty())
        terms.push_back("K:" + deathCritical);
    if (!moment.empty())
        terms.push_back("M:" + moment);
    if (filters.AirshotsOnly)
        terms.push_back("M:airshot");
    if (!medigunType.empty())
    {
        terms.push_back("M:medigun_charge_drop");
        if (medigunType != "unknown")
            terms.push_back("G:" + medigunType);
    }

    static const std::vector<std::string> supportedClasses = {
        "scout", "sniper", "soldier", "demoman", "medic", "heavy", "pyro", "spy", "engineer"
    };
    static const std::vector<std::string> supportedTeams = {
        "unassigned", "spectator", "red", "blue"
    };
    AddRoleLookupTerm(terms, "attacker", 'C', attackerClass, supportedClasses);
    AddRoleLookupTerm(terms, "victim", 'C', victimClass, supportedClasses);
    AddRoleLookupTerm(terms, "assister", 'C', assisterClass, supportedClasses);
    AddRoleLookupTerm(terms, "player", 'C', playerClass, supportedClasses);
    AddRoleLookupTerm(terms, "attacker", 'T', attackerTeam, supportedTeams);
    AddRoleLookupTerm(terms, "victim", 'T', victimTeam, supportedTeams);
    AddRoleLookupTerm(terms, "assister", 'T', assisterTeam, supportedTeams);
    AddRoleLookupTerm(terms, "player", 'T', playerTeam, supportedTeams);

    std::sort(terms.begin(), terms.end());
    terms.erase(std::unique(terms.begin(), terms.end()), terms.end());
    return terms;
}

std::size_t EstimateSearchResultPageMemory(const SearchBatch &batch,
                                           std::size_t sourceCount,
                                           std::size_t sourcePathBytes)
{
    std::size_t bytes = sizeof(batch);
    const auto add = [&](std::size_t amount) {
        if (amount > (std::numeric_limits<std::size_t>::max)() - bytes)
            bytes = (std::numeric_limits<std::size_t>::max)();
        else
            bytes += amount;
    };
    const auto addString = [&](const std::string &value) {
        add(value.capacity() + 1);
    };
    add(batch.Results.capacity() * sizeof(SearchResult));
    for (const auto &result : batch.Results)
    {
        addString(result.File.u8string());
        addString(result.SourceRoot.u8string());
        addString(result.Map);
        addString(result.EventValue.Name);
        addString(result.EventValue.Summary);
        add(result.EventValue.Fields.size() *
            (sizeof(std::pair<const std::string, std::string>) + 4 * sizeof(void *)));
        for (const auto &field : result.EventValue.Fields)
        {
            addString(field.first);
            addString(field.second);
        }
        add(result.EventValue.EnrichedFields.capacity() * sizeof(DemoTimeline::EnrichedField));
        for (const auto &field : result.EventValue.EnrichedFields)
        {
            addString(field.Name);
            addString(field.Value);
        }
    }
    add(sourceCount * (2 * sizeof(std::filesystem::path) +
        2 * sizeof(std::uintmax_t) + 2 * sizeof(std::int64_t)));
    add(sourcePathBytes);
    return bytes;
}


} // namespace

void Library::RemoveSearchResultPageCacheEntryLocked(const std::string &cacheKey)
{
    const auto found = m_SearchResultPageCache.find(cacheKey);
    if (found == m_SearchResultPageCache.end()) return;
    m_SearchResultPageCacheBytes -= (std::min)(
        m_SearchResultPageCacheBytes, found->second.EstimatedBytes);
    m_SearchResultPageLru.erase(found->second.LruPosition);
    m_SearchResultPageCache.erase(found);
}

void Library::ClearSearchResultPageCacheLocked()
{
    m_SearchResultPageCache.clear();
    m_SearchResultPageLru.clear();
    m_SearchResultPageCacheBytes = 0;
}

std::vector<SearchResult> Library::Search(const std::string &query, std::size_t limit)
{
    if (query.empty())
        return {};
    SearchFilters filters;
    filters.Text = query;
    return Search(filters, limit);
}

SearchBatch Library::SearchNext(const SearchFilters &filters, const SearchCursor &cursor, std::size_t limit)
{
    SearchBatch batch;
    batch.Next = cursor;
    const auto searchStart = std::chrono::steady_clock::now();
    auto finish = [&]() {
        batch.Diagnostics.TotalMilliseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - searchStart).count());
        return batch;
    };
    if (!limit || cursor.Complete)
        return finish();

    std::vector<Entry> entries;
    std::filesystem::path cacheDirectory;
    std::uint64_t optionsFingerprint = 0;
    std::uint64_t catalogGeneration = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        entries = m_Entries;
        cacheDirectory = m_CacheDirectory;
        optionsFingerprint = m_IndexOptions.Fingerprint();
        catalogGeneration = m_CatalogGeneration;
    }
    std::string resultPageCacheKey;
    bool resultPageCacheEnabled = true;
    try
    {
        resultPageCacheKey = SearchResultPageCacheKey(filters, cursor, limit, catalogGeneration);
    }
    catch (...)
    {
        resultPageCacheEnabled = false;
    }

    std::shared_ptr<const SearchBatch> cachedPage;
    std::shared_ptr<const std::vector<SearchSourceStamp>> cachedSources;
    if (resultPageCacheEnabled)
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto found = m_SearchResultPageCache.find(resultPageCacheKey);
        if (found != m_SearchResultPageCache.end())
        {
            cachedPage = found->second.Value;
            cachedSources = found->second.Sources;
        }
    }
    if (cachedPage && cachedSources)
    {
        bool sourceUnchanged = true;
        for (const auto &source : *cachedSources)
        {
            try
            {
                if (std::filesystem::file_size(source.File) != source.Size ||
                    CacheStorage::ModifiedTime(source.File) != source.Modified ||
                    std::filesystem::file_size(source.CacheFile) != source.CacheSize ||
                    CacheStorage::ModifiedTime(source.CacheFile) != source.CacheModified)
                {
                    sourceUnchanged = false;
                    break;
                }
            }
            catch (...)
            {
                sourceUnchanged = false;
                break;
            }
        }
        if (sourceUnchanged)
        {
            try
            {
                SearchBatch cached = *cachedPage;
                cached.Diagnostics = SearchDiagnostics{};
                cached.Diagnostics.ResultCacheHits = 1;
                std::lock_guard<std::mutex> lock(m_Mutex);
                if (m_CatalogGeneration == catalogGeneration)
                {
                    const auto found = m_SearchResultPageCache.find(resultPageCacheKey);
                    if (found != m_SearchResultPageCache.end())
                        m_SearchResultPageLru.splice(m_SearchResultPageLru.begin(),
                            m_SearchResultPageLru, found->second.LruPosition);
                    cached.Diagnostics.TotalMilliseconds = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - searchStart).count());
                    return cached;
                }
            }
            catch (...)
            {
                // Recompute normally if copying a cached page cannot be completed.
            }
        }
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            RemoveSearchResultPageCacheEntryLocked(resultPageCacheKey);
        }
    }

    std::vector<SearchSourceStamp> sourceStamps;
    bool sourceStampCollectionFailed = false;
    auto finishAndCache = [&]() {
        batch.Diagnostics.TotalMilliseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - searchStart).count());
        if (resultPageCacheEnabled && !sourceStampCollectionFailed)
        {
            try
            {
                std::size_t sourcePathBytes = 0;
                for (const auto &source : sourceStamps)
                sourcePathBytes += source.File.u8string().capacity() +
                    source.CacheFile.u8string().capacity() + 2;
                const auto estimatedBytes = EstimateSearchResultPageMemory(
                    batch, sourceStamps.size(), sourcePathBytes);
                if (estimatedBytes <= SearchResultPageCacheBudgetBytes)
                {
                    auto value = std::make_shared<const SearchBatch>(batch);
                    auto sources = std::make_shared<const std::vector<SearchSourceStamp>>(sourceStamps);
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    if (m_CatalogGeneration == catalogGeneration)
                    {
                        RemoveSearchResultPageCacheEntryLocked(resultPageCacheKey);
                        while (m_SearchResultPageCacheBytes >
                                   SearchResultPageCacheBudgetBytes - estimatedBytes &&
                               !m_SearchResultPageLru.empty())
                        {
                            const auto oldestKey = m_SearchResultPageLru.back();
                            RemoveSearchResultPageCacheEntryLocked(oldestKey);
                        }
                        m_SearchResultPageLru.push_front(resultPageCacheKey);
                        try
                        {
                            SearchResultPageCacheEntry entry;
                            entry.Value = std::move(value);
                            entry.Sources = std::move(sources);
                            entry.EstimatedBytes = estimatedBytes;
                            entry.LruPosition = m_SearchResultPageLru.begin();
                            const auto inserted = m_SearchResultPageCache.emplace(
                                resultPageCacheKey, std::move(entry));
                            if (inserted.second)
                                m_SearchResultPageCacheBytes += estimatedBytes;
                            else
                                m_SearchResultPageLru.pop_front();
                        }
                        catch (...)
                        {
                            m_SearchResultPageLru.pop_front();
                            throw;
                        }
                    }
                }
            }
            catch (...)
            {
                // Result caching is optional. Preserve the completed search if it fails.
            }
        }
        return batch;
    };

    const auto textNeedle = Lower(filters.Text);
    DemoTimeline::TextMatcher textMatcher(textNeedle);
    const auto demoNeedle = Lower(filters.Demo);
    const auto sourceRootKey = filters.SourceRoot.empty() ? std::string() : CacheStorage::PathKey(filters.SourceRoot);
    const auto mapNeedle = Lower(filters.Map);
    const auto eventNeedle = Lower(filters.Event);
    const auto playerNeedle = Lower(filters.Player);
    const auto weaponNeedle = Lower(filters.Weapon);
    const bool numericWeaponIdentifierQuery = !weaponNeedle.empty() && weaponNeedle[0] == '#';
    const std::string weaponValueNeedle = numericWeaponIdentifierQuery ? weaponNeedle.substr(1) : weaponNeedle;
    auto compactWeaponValue = [](const std::string &value) {
        std::string compact = Lower(value);
        compact.erase(std::remove_if(compact.begin(), compact.end(), [](unsigned char c) {
            return c == ' ' || c == '_' || c == '-' || c == '\t';
        }), compact.end());
        return compact;
    };
    const auto compactWeaponNeedle = compactWeaponValue(weaponValueNeedle);
    const auto attackerClass = Lower(filters.AttackerClass);
    const auto victimClass = Lower(filters.VictimClass);
    const auto assisterClass = Lower(filters.AssisterClass);
    const auto attackerTeam = Lower(filters.AttackerTeam);
    const auto victimTeam = Lower(filters.VictimTeam);
    const auto assisterTeam = Lower(filters.AssisterTeam);
    const auto specialKill = Lower(filters.SpecialKill);
    const auto deathType = Lower(filters.DeathType);
    const auto deathCritical = Lower(filters.DeathCritical);
    const auto condition = filters.Condition;
    const auto medigunType = Lower(filters.MedigunType);
    const auto playerClass = Lower(filters.PlayerClass);
    const auto playerTeam = Lower(filters.PlayerTeam);
    const auto attackerNeedle = Lower(filters.Attacker);
    const auto victimNeedle = Lower(filters.Victim);
    const auto assisterNeedle = Lower(filters.Assister);
    const bool needsPlayerStates = !attackerClass.empty() || !victimClass.empty() ||
        !assisterClass.empty() || !playerClass.empty() || !attackerTeam.empty() ||
        !victimTeam.empty() || !assisterTeam.empty() || !playerTeam.empty();
    CacheStorage::SearchBlockFilter blockFilter;
    for (std::size_t category = 0; category < DemoTimeline::CategoryCount; ++category)
        blockFilter.Categories[category] = filters.Categories[category];
    blockFilter.MinTick = filters.MinTick;
    blockFilter.MaxTick = filters.MaxTick;
    blockFilter.RecorderDeathsOnly = filters.RecorderDeathsOnly;
    if (!textNeedle.empty()) blockFilter.TextNeedles.push_back(textNeedle);
    if (!eventNeedle.empty()) blockFilter.TextNeedles.push_back(eventNeedle);
    if (!playerNeedle.empty()) blockFilter.TextNeedles.push_back(playerNeedle);
    if (!attackerNeedle.empty()) blockFilter.TextNeedles.push_back(attackerNeedle);
    if (!victimNeedle.empty()) blockFilter.TextNeedles.push_back(victimNeedle);
    if (!assisterNeedle.empty()) blockFilter.TextNeedles.push_back(assisterNeedle);
    blockFilter.LookupTerms = BuildSearchLookupTerms(filters, textNeedle, eventNeedle,
        playerNeedle, weaponValueNeedle, attackerNeedle, victimNeedle, assisterNeedle,
        deathType, deathCritical, Lower(filters.Moment), medigunType,
        attackerClass, victimClass, assisterClass, playerClass,
        attackerTeam, victimTeam, assisterTeam, playerTeam);
    std::vector<CacheStorage::DecodedEventBlock> decodedEventBlocks;
    std::vector<std::uint32_t> candidateEventIndices;
    CacheStorage::BlockReadDiagnostics blockReadDiagnostics;
    const auto firstEntry = (std::min)(cursor.EntryIndex, entries.size());
    for (std::size_t entryIndex = firstEntry; entryIndex < entries.size(); ++entryIndex)
    {
        ++batch.Diagnostics.EntriesVisited;
        decodedEventBlocks.clear();
        candidateEventIndices.clear();
        blockReadDiagnostics = CacheStorage::BlockReadDiagnostics{};
        const auto &entry = entries[entryIndex];
        if (entry.State != EntryState::Indexed)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        bool hasSelectedCategory = false;
        for (std::size_t category = 0; category < DemoTimeline::CategoryCount; ++category)
            if (filters.Categories[category] && entry.CategoryCounts[category] != 0)
            {
                hasSelectedCategory = true;
                break;
            }
        if (!hasSelectedCategory || entry.EventCount == 0)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        const auto demoName = entry.File.filename().u8string();
        if (!demoNeedle.empty() && !Internal::ContainsInsensitiveAscii(demoName, demoNeedle))
            continue;
        // Scope by the exact canonical configured root, never by a folder-name
        // substring (for example, TF2 must not match TF2C).
        if (!sourceRootKey.empty() && CacheStorage::PathKey(entry.SourceRoot) != sourceRootKey)
            continue;

        std::uintmax_t sourceSize = 0;
        std::int64_t sourceModified = 0;
        std::shared_ptr<DemoTimeline::Index> index;
        try
        {
            sourceSize = std::filesystem::file_size(entry.File);
            sourceModified = CacheStorage::ModifiedTime(entry.File);
            const auto cacheFile = CacheStorage::CacheFile(cacheDirectory, entry.File);
            const auto cacheFileSize = std::filesystem::file_size(cacheFile);
            const auto cacheFileModified = CacheStorage::ModifiedTime(cacheFile);
            try
            {
                sourceStamps.push_back({entry.File, sourceSize, sourceModified,
                    cacheFile, cacheFileSize, cacheFileModified});
            }
            catch (...)
            {
                // A failed optional stamp allocation must not fail the search.
                sourceStampCollectionFailed = true;
            }
            if (!mapNeedle.empty())
            {
                // Refresh already carries the validated map name in each indexed
                // entry. Use it first so a map-only mismatch does not reopen the
                // cache header on every query.
                if (!entry.Map.empty())
                {
                    if (!Internal::ContainsInsensitiveAscii(entry.Map, mapNeedle))
                    {
                        batch.Next.EntryIndex = entryIndex + 1;
                        batch.Next.EventIndex = 0;
                        continue;
                    }
                }
                else
                {
                    CacheStorage::CacheHeader header;
                    const auto headerStart = std::chrono::steady_clock::now();
                    ++batch.Diagnostics.CacheHeaderReads;
                    const bool headerValid = CacheStorage::ReadCacheFile(
                        CacheStorage::CacheFile(cacheDirectory, entry.File), entry.File,
                        nullptr, &header, optionsFingerprint);
                    batch.Diagnostics.CacheHeaderReadMilliseconds += static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - headerStart).count());
                    if (!headerValid)
                    {
                        UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                                    "Cached event index is missing, stale, unreadable, or the demo changed during search.");
                        batch.Next.EntryIndex = entryIndex + 1;
                        batch.Next.EventIndex = 0;
                        continue;
                    }
                    if (!Internal::ContainsInsensitiveAscii(header.Map, mapNeedle))
                    {
                        batch.Next.EntryIndex = entryIndex + 1;
                        batch.Next.EventIndex = 0;
                        continue;
                    }
                }
            }

            index = std::make_shared<DemoTimeline::Index>();
            {
                
                const auto indexStart = std::chrono::steady_clock::now();
                CacheStorage::CacheHeader loadedCacheHeader;
                bool loaded = CacheStorage::ReadCacheFile(
                    cacheFile, entry.File, index.get(), &loadedCacheHeader,
                    optionsFingerprint, needsPlayerStates,
                    &blockFilter, &candidateEventIndices, &blockReadDiagnostics, &decodedEventBlocks);
                batch.Diagnostics.FullIndexLoadMilliseconds += static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - indexStart).count());
                batch.Diagnostics.EventBlocksRead += blockReadDiagnostics.BlocksRead;
                batch.Diagnostics.EventBlocksSkipped += blockReadDiagnostics.BlocksSkipped;
                batch.Diagnostics.EventsDecoded += blockReadDiagnostics.EventsDecoded;
                batch.Diagnostics.LookupCandidates += blockReadDiagnostics.LookupCandidates;
                batch.Diagnostics.DirectoryCacheHits += blockReadDiagnostics.DirectoryCacheHits;
                batch.Diagnostics.DirectoryCacheMisses += blockReadDiagnostics.DirectoryCacheMisses;
                batch.Diagnostics.DecodedBlockCacheHits += blockReadDiagnostics.DecodedBlockCacheHits;
                batch.Diagnostics.DecodedBlockCacheMisses += blockReadDiagnostics.DecodedBlockCacheMisses;
                batch.Diagnostics.DecodedBlockCacheMemoryBytes = (std::max)(
                    batch.Diagnostics.DecodedBlockCacheMemoryBytes,
                    blockReadDiagnostics.DecodedBlockCacheMemoryBytes);
                if (loaded && blockReadDiagnostics.BlocksRead)
                {
                    if (blockReadDiagnostics.Partial)
                        ++batch.Diagnostics.PartialIndexLoads;
                    else
                        ++batch.Diagnostics.FullIndexLoads;
                }
                if (!loaded)
                {
                    UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                                "Cached event index is missing, stale, unreadable, or the demo changed during search.");
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                    continue;
                }
                // Promote older caches from their stored event records, never by
                // reparsing the original demo. Version 28 adds the persistent
                // inverted lookup table; reread once so this very query can use it.
                if (loaded && loadedCacheHeader.Version < CacheStorage::CacheVersion)
                {
                    DemoTimeline::Index upgradeIndex;
                    if (LoadCached(entry.File, upgradeIndex, true))
                    {
                        std::string upgradeError;
                        if (SaveCached(upgradeIndex, &upgradeError))
                        {
                            index = std::make_shared<DemoTimeline::Index>();
                            candidateEventIndices.clear();
                            blockReadDiagnostics = CacheStorage::BlockReadDiagnostics{};
                            loadedCacheHeader = CacheStorage::CacheHeader{};
                            const auto upgradedReadStart = std::chrono::steady_clock::now();
                            loaded = CacheStorage::ReadCacheFile(
                                cacheFile, entry.File, index.get(), &loadedCacheHeader,
                                optionsFingerprint, needsPlayerStates,
                                &blockFilter, &candidateEventIndices,
                                &blockReadDiagnostics, &decodedEventBlocks);
                            batch.Diagnostics.FullIndexLoadMilliseconds += static_cast<std::uint64_t>(
                                std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - upgradedReadStart).count());
                            batch.Diagnostics.EventBlocksRead += blockReadDiagnostics.BlocksRead;
                            batch.Diagnostics.EventBlocksSkipped += blockReadDiagnostics.BlocksSkipped;
                            batch.Diagnostics.EventsDecoded += blockReadDiagnostics.EventsDecoded;
                            batch.Diagnostics.LookupCandidates += blockReadDiagnostics.LookupCandidates;
                            batch.Diagnostics.DirectoryCacheHits += blockReadDiagnostics.DirectoryCacheHits;
                            batch.Diagnostics.DirectoryCacheMisses += blockReadDiagnostics.DirectoryCacheMisses;
                            batch.Diagnostics.DecodedBlockCacheHits += blockReadDiagnostics.DecodedBlockCacheHits;
                            batch.Diagnostics.DecodedBlockCacheMisses += blockReadDiagnostics.DecodedBlockCacheMisses;
                            batch.Diagnostics.DecodedBlockCacheMemoryBytes = (std::max)(
                                batch.Diagnostics.DecodedBlockCacheMemoryBytes,
                                blockReadDiagnostics.DecodedBlockCacheMemoryBytes);
                        }
                    }
                }
                if (!loaded)
                {
                    UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                                "Cached event index is missing, stale, unreadable, or the demo changed during search.");
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                    continue;
                }
            }

            if (!mapNeedle.empty() && !Internal::ContainsInsensitiveAscii(index->Map, mapNeedle))
            {
                batch.Next.EntryIndex = entryIndex + 1;
                batch.Next.EventIndex = 0;
                continue;
            }
            if (sourceSize != std::filesystem::file_size(entry.File) || sourceModified != CacheStorage::ModifiedTime(entry.File))
            {
                UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                            "The demo changed while its event index was being searched.");
                batch.Next.EntryIndex = entryIndex + 1;
                batch.Next.EventIndex = 0;
                continue;
            }

        }
        catch (...)
        {
            UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                        "Cached event index is unavailable or the demo file could not be checked.");
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }

        // The lookup table returns source event ordinals. Apply exact tick
        // boundaries now that only candidate blocks are decoded, so pagination
        // does not stop on candidates beyond MaxTick.
        if (filters.MinTick >= 0 || filters.MaxTick >= 0)
        {
            std::vector<std::uint32_t> tickFilteredCandidates;
            tickFilteredCandidates.reserve(candidateEventIndices.size());
            std::size_t tickBlockIndex = 0;
            for (const auto sourceEventIndex : candidateEventIndices)
            {
                while (tickBlockIndex < decodedEventBlocks.size())
                {
                    const auto &candidateBlock = decodedEventBlocks[tickBlockIndex];
                    const std::size_t blockEnd = static_cast<std::size_t>(candidateBlock.FirstEvent) +
                        (candidateBlock.Events ? candidateBlock.Events->size() : 0);
                    if (sourceEventIndex < blockEnd) break;
                    ++tickBlockIndex;
                }
                if (tickBlockIndex >= decodedEventBlocks.size()) break;
                const auto &candidateBlock = decodedEventBlocks[tickBlockIndex];
                if (!candidateBlock.Events || sourceEventIndex < candidateBlock.FirstEvent)
                    continue;
                const std::size_t localIndex = sourceEventIndex - candidateBlock.FirstEvent;
                if (localIndex >= candidateBlock.Events->size()) continue;
                const int tick = (*candidateBlock.Events)[localIndex].Tick;
                if ((filters.MinTick < 0 || tick >= filters.MinTick) &&
                    (filters.MaxTick < 0 || tick <= filters.MaxTick))
                    tickFilteredCandidates.push_back(sourceEventIndex);
            }
            candidateEventIndices.swap(tickFilteredCandidates);
        }

        auto processEvent = [&](const DemoTimeline::Event &event) -> bool {
            const auto category = static_cast<std::size_t>(event.Kind);
            if (category >= DemoTimeline::CategoryCount || !filters.Categories[category])
                return false;
            if (filters.RecorderDeathsOnly && !event.RecorderDeath)
                return false;
            if (!eventNeedle.empty())
            {
                const auto *eventAlias = DemoTimeline::GetField(event, "event_alias");
                const auto *reconstructedName = DemoTimeline::GetField(event, "network_reconstructed_event");
                const bool matchesName = Internal::ContainsInsensitiveAscii(event.Name, eventNeedle);
                const bool matchesAlias = eventAlias && Internal::ContainsInsensitiveAscii(*eventAlias, eventNeedle);
                const bool matchesReconstruction = reconstructedName &&
                    Internal::ContainsInsensitiveAscii(*reconstructedName, eventNeedle);
                if (!matchesName && !matchesAlias && !matchesReconstruction) return false;
            }
            if (!weaponNeedle.empty())
            {
                bool foundWeapon = false;
                static const char *const weaponFields[] = {
                    "weapon", "weapon_name", "weapon_logclassname", "weapon_def_index", "projectile_weapon_id",
                    "deflection_weapon_id", "weaponid", "itemdefindex"
                };
                if (weaponValueNeedle.empty()) return false;

                for (const char *fieldName : weaponFields)
                {
                    const auto *weapon = DemoTimeline::GetField(event, fieldName);
                    if (!weapon) continue;
                    const auto candidate = Lower(*weapon);
                    const std::string_view fieldView(fieldName);
                    const bool isNameField = fieldView == "weapon" || fieldView == "weapon_name";
                    if (numericWeaponIdentifierQuery)
                    {
                        // #N explicitly opts into the raw numeric identifier
                        // catalog. Match the whole value: #1 must not also hit
                        // weapon ID 10, 11, 100, etc. Keep the supported fields
                        // together because their source-specific namespaces are
                        // not yet represented separately in the UI.
                        if (!isNameField && candidate == weaponValueNeedle)
                        { foundWeapon = true; break; }
                    }
                    else if (isNameField && IsWeaponSuggestionValue(*weapon) &&
                             (candidate.find(weaponValueNeedle) != std::string::npos ||
                              compactWeaponValue(candidate).find(compactWeaponNeedle) != std::string::npos))
                    {
                        // Unprefixed searches are for human-readable weapon
                        // names. Numeric identifiers are deliberately kept in
                        // their own #N namespace so searching "1" does not
                        // match unrelated weapon/item definition IDs.
                        foundWeapon = true;
                        break;
                    }
                }
                if (!foundWeapon) return false;
            }
            if (!DemoTimeline::MatchesRoleStateFilters(event, *index, "attacker", attackerClass, attackerTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "victim", victimClass, victimTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "assister", assisterClass, assisterTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "player", playerClass, playerTeam))
                return false;
            auto fieldContains = [&](const char *name, const std::string &needle) {
                if (needle.empty()) return true;
                const auto *value = DemoTimeline::GetField(event, name);
                return value && Internal::ContainsInsensitiveAscii(*value, needle);
            };
            if (!fieldContains("attacker_name", attackerNeedle) ||
                !fieldContains("victim_name", victimNeedle) ||
                !fieldContains("assister_name", assisterNeedle))
                return false;
            if (!specialKill.empty() && !DemoTimeline::MatchesSpecialKill(event, specialKill))
                return false;
            if (!deathType.empty() && !DemoTimeline::MatchesDeathType(event, deathType))
                return false;
            if (!deathCritical.empty() && !DemoTimeline::MatchesDeathCritical(event, deathCritical))
                return false;
            if (!condition.empty() && !DemoTimeline::MatchesCondition(event, condition))
                return false;
            if (!filters.Moment.empty() && !DemoTimeline::MatchesMoment(event, filters.Moment))
                return false;
            if (filters.AirshotsOnly && !DemoTimeline::MatchesMoment(event, "airshot"))
                return false;
            if (!medigunType.empty() &&
                (!DemoTimeline::MatchesMoment(event, "medigun_charge_drop") ||
                 !DemoTimeline::MatchesMedigunType(event, medigunType)))
                return false;
            if (!playerNeedle.empty())
            {
                bool foundPlayer = false;
                auto matchPlayerFields = [&](const std::map<std::string, std::string> &fields) {
                    for (const auto &field : fields)
                        if (DemoTimeline::IsPlayerNameField(field.first) &&
                            DemoTimeline::IsPlayerNameValue(field.second) &&
                            Internal::ContainsInsensitiveAscii(field.second, playerNeedle))
                            return true;
                    return false;
                };
                foundPlayer = matchPlayerFields(event.Fields);
                if (!foundPlayer)
                    for (const auto &field : event.EnrichedFields)
                        if (field.Layer == DemoTimeline::FieldLayer::Context &&
                            DemoTimeline::IsPlayerNameField(field.Name) &&
                            DemoTimeline::IsPlayerNameValue(field.Value) &&
                            Internal::ContainsInsensitiveAscii(field.Value, playerNeedle))
                        { foundPlayer = true; break; }
                if (!foundPlayer) return false;
            }
            // General text matching is the broadest and most expensive test;
            // run it only after structured filters have narrowed the candidates.
            if (!textMatcher.Matches(event))
                return false;

            SearchResult result;
            result.File = index->File;
            result.SourceRoot = entry.SourceRoot;
            result.Map = index->Map;
            result.TotalTicks = index->TotalTicks;
            result.Interval = index->Interval;
            result.SourceSize = sourceSize;
            result.SourceModified = sourceModified;
            result.EventValue = event;
            batch.Results.push_back(std::move(result));
            return batch.Results.size() >= limit;
        };

        std::size_t blockIndex = 0;
        const std::size_t firstCandidate = entryIndex == cursor.EntryIndex
            ? static_cast<std::size_t>(std::lower_bound(candidateEventIndices.begin(),
                candidateEventIndices.end(), cursor.EventIndex) - candidateEventIndices.begin())
            : 0;
        for (std::size_t candidateIndex = firstCandidate;
             candidateIndex < candidateEventIndices.size(); ++candidateIndex)
        {
            const std::size_t sourceEventIndex = candidateEventIndices[candidateIndex];
            while (blockIndex < decodedEventBlocks.size())
            {
                const auto &candidateBlock = decodedEventBlocks[blockIndex];
                const std::size_t blockEnd = static_cast<std::size_t>(candidateBlock.FirstEvent) +
                    (candidateBlock.Events ? candidateBlock.Events->size() : 0);
                if (sourceEventIndex < blockEnd) break;
                ++blockIndex;
            }
            if (blockIndex >= decodedEventBlocks.size()) break;

            const auto &blockView = decodedEventBlocks[blockIndex];
            if (!blockView.Events || sourceEventIndex < blockView.FirstEvent)
                continue;
            const std::size_t localIndex = sourceEventIndex - blockView.FirstEvent;
            if (localIndex >= blockView.Events->size())
                continue;
            const auto &event = (*blockView.Events)[localIndex];
            if ((filters.MinTick >= 0 && event.Tick < filters.MinTick) ||
                (filters.MaxTick >= 0 && event.Tick > filters.MaxTick))
                continue;

            if (processEvent(event))
            {
                const bool endOfCandidates = candidateIndex + 1 >= candidateEventIndices.size();
                if (endOfCandidates)
                {
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                }
                else
                {
                    batch.Next.EntryIndex = entryIndex;
                    batch.Next.EventIndex = sourceEventIndex + 1;
                }
                batch.Next.Complete = batch.Next.EntryIndex >= entries.size();
                return finishAndCache();
            }
        }

        batch.Next.EntryIndex = entryIndex + 1;
        batch.Next.EventIndex = 0;
    }
    batch.Next.EntryIndex = entries.size();
    batch.Next.EventIndex = 0;
    batch.Next.Complete = true;
    return finishAndCache();
}

std::vector<SearchResult> Library::Search(const SearchFilters &filters, std::size_t limit)
{
    SearchCursor cursor;
    auto batch = SearchNext(filters, cursor, limit);
    return std::move(batch.Results);
}

} // namespace DemoLibrary
} // namespace advancedfx

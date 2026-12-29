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

constexpr std::size_t SearchIndexCacheBudgetBytes = 128u * 1024u * 1024u;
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
    add(sourceCount * (sizeof(std::filesystem::path) +
        sizeof(std::uintmax_t) + sizeof(std::int64_t)));
    add(sourcePathBytes);
    return bytes;
}

std::size_t EstimateSearchIndexMemory(const DemoTimeline::Index &index)
{
    std::size_t bytes = 0;
    const auto add = [&](std::size_t amount) {
        if (amount > (std::numeric_limits<std::size_t>::max)() - bytes)
            bytes = (std::numeric_limits<std::size_t>::max)();
        else
            bytes += amount;
    };
    const auto addString = [&](const std::string &value) {
        add(value.capacity() + 1);
    };
    const auto addStringVector = [&](const std::vector<std::string> &values) {
        add(values.capacity() * sizeof(std::string));
        for (const auto &value : values) addString(value);
    };

    add(sizeof(index));
    addString(index.Map);
    addString(index.Recorder);
    addString(index.Error);
    add(index.PlayerStates.capacity() * sizeof(DemoTimeline::PlayerStateSnapshot));
    add(index.Events.capacity() * sizeof(DemoTimeline::Event));
    for (const auto &event : index.Events)
    {
        addString(event.Name);
        addString(event.Summary);
        add(event.Fields.size() *
            (sizeof(std::pair<const std::string, std::string>) + 4 * sizeof(void *)));
        for (const auto &field : event.Fields)
        {
            addString(field.first);
            addString(field.second);
        }
        add(event.EnrichedFields.capacity() * sizeof(DemoTimeline::EnrichedField));
        for (const auto &field : event.EnrichedFields)
        {
            addString(field.Name);
            addString(field.Value);
        }
    }
    add(index.EventTypes.capacity() * sizeof(DemoTimeline::EventTypeInfo));
    for (const auto &eventType : index.EventTypes) addString(eventType.Name);
    addStringVector(index.PlayerNames);
    addStringVector(index.WeaponValues);
    addStringVector(index.ConditionValues);
    add(index.EntityUnmappedProperties.capacity() * sizeof(DemoTimeline::EntityPropertyStat));
    for (const auto &property : index.EntityUnmappedProperties) addString(property.Name);
    addString(index.EntityStateError);
    return bytes;
}

// A partial parsed index is reusable whenever the cache-level block predicate
// is unchanged. Filters applied after decoding (weapon, moment, role state,
// death facets, etc.) deliberately do not participate in this signature.
std::string SearchBlockCacheSignature(const CacheStorage::SearchBlockFilter &filter,
                                      bool needsPlayerStates)
{
    std::string signature;
    signature.reserve(DemoTimeline::CategoryCount + filter.TextNeedles.size() * 24 + 32);
    for (bool selected : filter.Categories)
        signature.push_back(selected ? '\1' : '\0');
    signature += std::to_string(filter.MinTick);
    signature.push_back('\0');
    signature += std::to_string(filter.MaxTick);
    signature.push_back('\0');
    signature.push_back(filter.RecorderDeathsOnly ? '1' : '0');
    signature.push_back(needsPlayerStates ? 'S' : 'N');
    for (const auto &needle : filter.TextNeedles)
    {
        signature.push_back('\0');
        signature += std::to_string(needle.size());
        signature.push_back(':');
        signature += needle;
    }
    return signature;
}

std::string SearchIndexCacheKey(const std::string &fileKey, bool partial,
                                const std::string &blockSignature = {})
{
    std::string key = fileKey;
    key.push_back('\0');
    key.push_back(partial ? 'P' : 'F');
    if (partial) key += blockSignature;
    return key;
}

} // namespace

void Library::RemoveSearchIndexCacheEntryLocked(const std::string &cacheKey)
{
    const auto found = m_SearchIndexCache.find(cacheKey);
    if (found == m_SearchIndexCache.end()) return;
    m_SearchIndexCacheBytes -= (std::min)(m_SearchIndexCacheBytes, found->second.EstimatedBytes);
    m_SearchIndexLru.erase(found->second.LruPosition);
    m_SearchIndexCache.erase(found);
}

void Library::RemoveSearchIndexCacheLocked(const std::string &fileKey)
{
    for (auto it = m_SearchIndexCache.begin(); it != m_SearchIndexCache.end(); )
    {
        if (it->second.SourceKey != fileKey)
        {
            ++it;
            continue;
        }
        m_SearchIndexCacheBytes -= (std::min)(m_SearchIndexCacheBytes, it->second.EstimatedBytes);
        m_SearchIndexLru.erase(it->second.LruPosition);
        it = m_SearchIndexCache.erase(it);
    }
}

void Library::ClearSearchIndexCacheLocked()
{
    m_SearchIndexCache.clear();
    m_SearchIndexLru.clear();
    m_SearchIndexCacheBytes = 0;
}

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
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            batch.Diagnostics.IndexCacheMemoryBytes = m_SearchIndexCacheBytes;
        }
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
                    CacheStorage::ModifiedTime(source.File) != source.Modified)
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
                    cached.Diagnostics.IndexCacheMemoryBytes = m_SearchIndexCacheBytes;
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
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            batch.Diagnostics.IndexCacheMemoryBytes = m_SearchIndexCacheBytes;
        }
        batch.Diagnostics.TotalMilliseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - searchStart).count());
        if (resultPageCacheEnabled && !sourceStampCollectionFailed)
        {
            try
            {
                std::size_t sourcePathBytes = 0;
                for (const auto &source : sourceStamps)
                    sourcePathBytes += source.File.u8string().capacity() + 1;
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
    const std::string blockCacheSignature = SearchBlockCacheSignature(blockFilter, needsPlayerStates);
    std::vector<std::uint32_t> diskEventIndices;
    std::shared_ptr<const std::vector<std::uint32_t>> originalEventIndices;
    CacheStorage::BlockReadDiagnostics blockReadDiagnostics;
    const auto firstEntry = (std::min)(cursor.EntryIndex, entries.size());
    for (std::size_t entryIndex = firstEntry; entryIndex < entries.size(); ++entryIndex)
    {
        ++batch.Diagnostics.EntriesVisited;
        diskEventIndices.clear();
        originalEventIndices.reset();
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
        bool playerStatesLoaded = needsPlayerStates;
        try
        {
            sourceSize = std::filesystem::file_size(entry.File);
            sourceModified = CacheStorage::ModifiedTime(entry.File);
            try
            {
                sourceStamps.push_back({entry.File, sourceSize, sourceModified});
            }
            catch (...)
            {
                // A failed optional stamp allocation must not fail the search.
                sourceStampCollectionFailed = true;
            }
            const auto entryPathKey = CacheStorage::PathKey(entry.File);
            const auto fullCacheKey = SearchIndexCacheKey(entryPathKey, false);
            const auto partialCacheKey = SearchIndexCacheKey(entryPathKey, true, blockCacheSignature);
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                auto tryCacheEntry = [&](const std::string &cacheKey) {
                    const auto cached = m_SearchIndexCache.find(cacheKey);
                    if (cached == m_SearchIndexCache.end())
                        return false;
                    const auto &candidate = cached->second;
                    if (candidate.SourceSize == sourceSize &&
                        candidate.SourceModified == sourceModified &&
                        candidate.OptionsFingerprint == optionsFingerprint &&
                        (!needsPlayerStates || candidate.PlayerStatesLoaded))
                    {
                        index = candidate.Value;
                        originalEventIndices = candidate.OriginalEventIndices;
                        playerStatesLoaded = candidate.PlayerStatesLoaded;
                        m_SearchIndexLru.splice(m_SearchIndexLru.begin(), m_SearchIndexLru,
                                                candidate.LruPosition);
                        ++batch.Diagnostics.IndexCacheHits;
                        return true;
                    }
                    // A lightweight entry may be superseded by a query requiring
                    // player-state history. Keep that entry for later lightweight
                    // searches; only source/profile mismatches make it stale.
                    if (candidate.SourceSize != sourceSize ||
                        candidate.SourceModified != sourceModified ||
                        candidate.OptionsFingerprint != optionsFingerprint)
                        RemoveSearchIndexCacheEntryLocked(cacheKey);
                    return false;
                };
                if (!tryCacheEntry(fullCacheKey))
                    tryCacheEntry(partialCacheKey);
            }

            if (!index)
                ++batch.Diagnostics.IndexCacheMisses;

            if (!index && !mapNeedle.empty())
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

            bool loadedFromDisk = false;
            if (!index)
            {
                index = std::make_shared<DemoTimeline::Index>();
                const auto indexStart = std::chrono::steady_clock::now();
                CacheStorage::CacheHeader loadedCacheHeader;
                const auto cacheFile = CacheStorage::CacheFile(cacheDirectory, entry.File);
                const bool loaded = CacheStorage::ReadCacheFile(
                    cacheFile, entry.File, index.get(), &loadedCacheHeader,
                    optionsFingerprint, needsPlayerStates,
                    &blockFilter, &diskEventIndices, &blockReadDiagnostics);
                batch.Diagnostics.FullIndexLoadMilliseconds += static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - indexStart).count());
                batch.Diagnostics.EventBlocksRead += blockReadDiagnostics.BlocksRead;
                batch.Diagnostics.EventBlocksSkipped += blockReadDiagnostics.BlocksSkipped;
                batch.Diagnostics.EventsDecoded += blockReadDiagnostics.EventsDecoded;
                batch.Diagnostics.DirectoryCacheHits += blockReadDiagnostics.DirectoryCacheHits;
                batch.Diagnostics.DirectoryCacheMisses += blockReadDiagnostics.DirectoryCacheMisses;
                batch.Diagnostics.DecodedBlockCacheHits += blockReadDiagnostics.DecodedBlockCacheHits;
                batch.Diagnostics.DecodedBlockCacheMisses += blockReadDiagnostics.DecodedBlockCacheMisses;
                batch.Diagnostics.DecodedBlockCacheMemoryBytes =
                    blockReadDiagnostics.DecodedBlockCacheMemoryBytes;
                if (loaded && blockReadDiagnostics.Partial)
                    ++batch.Diagnostics.PartialIndexLoads;
                else if (loaded)
                    ++batch.Diagnostics.FullIndexLoads;
                if (!loaded)
                {
                    UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                                "Cached event index is missing, stale, unreadable, or the demo changed during search.");
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                    continue;
                }
                loadedFromDisk = true;
                if (blockReadDiagnostics.Partial)
                    originalEventIndices = std::make_shared<const std::vector<std::uint32_t>>(
                        std::move(diskEventIndices));

                // Existing cache versions remain readable, but only version 27
                // has searchable block directories. Promote a legacy cache once
                // without reparsing the source demo or losing player-state data.
                if (loadedCacheHeader.Version < CacheStorage::CacheVersion)
                {
                    if (needsPlayerStates)
                    {
                        std::string ignoredFailure;
                        CacheStorage::WriteCacheFile(cacheFile, *index, &ignoredFailure);
                    }
                    else
                    {
                        // The initial lightweight read intentionally skipped
                        // player snapshots. LoadCached performs the one-time
                        // full-state upgrade before subsequent searches become
                        // block-selective.
                        if (LoadCached(entry.File, *index, true))
                            playerStatesLoaded = true;
                    }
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

            if (loadedFromDisk)
            {
                // Retain complete indexes across every query. Retain partial
                // indexes under their block-level predicate so the exact same
                // selective search (and later pages) does not decode those
                // event blocks from disk again. This is an internal bounded
                // implementation cache; the final filter semantics are unchanged.
                try
                {
                    const bool partial = blockReadDiagnostics.Partial;
                    const std::string &cacheKey = partial ? partialCacheKey : fullCacheKey;
                    std::size_t estimatedBytes = EstimateSearchIndexMemory(*index);
                    if (originalEventIndices)
                    {
                        const auto extra = originalEventIndices->capacity() * sizeof(std::uint32_t);
                        if (extra > (std::numeric_limits<std::size_t>::max)() - estimatedBytes)
                            estimatedBytes = (std::numeric_limits<std::size_t>::max)();
                        else
                            estimatedBytes += extra;
                    }
                    if (estimatedBytes <= SearchIndexCacheBudgetBytes)
                    {
                        std::lock_guard<std::mutex> lock(m_Mutex);
                        RemoveSearchIndexCacheEntryLocked(cacheKey);
                        while (m_SearchIndexCacheBytes > SearchIndexCacheBudgetBytes - estimatedBytes &&
                               !m_SearchIndexLru.empty())
                        {
                            const auto oldestKey = m_SearchIndexLru.back();
                            RemoveSearchIndexCacheEntryLocked(oldestKey);
                        }
                        m_SearchIndexLru.push_front(cacheKey);
                        try
                        {
                            SearchIndexCacheEntry cacheEntry;
                            cacheEntry.Value = index;
                            cacheEntry.SourceSize = sourceSize;
                            cacheEntry.SourceModified = sourceModified;
                            cacheEntry.OptionsFingerprint = optionsFingerprint;
                            cacheEntry.PlayerStatesLoaded = playerStatesLoaded;
                            cacheEntry.Partial = partial;
                            cacheEntry.SourceKey = entryPathKey;
                            cacheEntry.OriginalEventIndices = originalEventIndices;
                            cacheEntry.EstimatedBytes = estimatedBytes;
                            cacheEntry.LruPosition = m_SearchIndexLru.begin();
                            const auto inserted = m_SearchIndexCache.emplace(cacheKey, std::move(cacheEntry));
                            if (inserted.second)
                                m_SearchIndexCacheBytes += estimatedBytes;
                            else
                                m_SearchIndexLru.pop_front();
                        }
                        catch (...)
                        {
                            m_SearchIndexLru.pop_front();
                            throw;
                        }
                    }
                }
                catch (...)
                {
                    // Keep using the successfully loaded local index.
                }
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

        // Index::Events is tick-sorted. Binary-search the inclusive tick window
        // once per demo so out-of-range moments are never visited.
        std::size_t tickBegin = 0, tickEnd = index->Events.size();
        if (filters.MinTick >= 0)
            tickBegin = static_cast<std::size_t>(std::lower_bound(index->Events.begin(), index->Events.end(),
                filters.MinTick, [](const DemoTimeline::Event &event, int tick) { return event.Tick < tick; }) -
                index->Events.begin());
        if (filters.MaxTick >= 0)
            tickEnd = static_cast<std::size_t>(std::upper_bound(index->Events.begin(), index->Events.end(),
                filters.MaxTick, [](int tick, const DemoTimeline::Event &event) { return tick < event.Tick; }) -
                index->Events.begin());
        std::size_t cursorEventIndex = 0;
        if (entryIndex == cursor.EntryIndex)
        {
            if (!originalEventIndices)
                cursorEventIndex = (std::min)(cursor.EventIndex, index->Events.size());
            else
                cursorEventIndex = static_cast<std::size_t>(std::lower_bound(
                    originalEventIndices->begin(), originalEventIndices->end(),
                    static_cast<std::uint32_t>((std::min)(cursor.EventIndex,
                        static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)())))) -
                    originalEventIndices->begin());
        }
        const std::size_t firstEvent = (std::max)(tickBegin, cursorEventIndex);
        if (firstEvent >= tickEnd)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        for (std::size_t eventIndex = firstEvent; eventIndex < tickEnd; ++eventIndex)
        {
            const auto &event = index->Events[eventIndex];
            const std::size_t sourceEventIndex = originalEventIndices
                ? (*originalEventIndices)[eventIndex] : eventIndex;
            const auto category = static_cast<std::size_t>(event.Kind);
            if (category >= DemoTimeline::CategoryCount || !filters.Categories[category])
                continue;
            if (filters.RecorderDeathsOnly && !event.RecorderDeath)
                continue;
            if (!eventNeedle.empty())
            {
                const auto *eventAlias = DemoTimeline::GetField(event, "event_alias");
                const auto *reconstructedName = DemoTimeline::GetField(event, "network_reconstructed_event");
                const bool matchesName = Internal::ContainsInsensitiveAscii(event.Name, eventNeedle);
                const bool matchesAlias = eventAlias && Internal::ContainsInsensitiveAscii(*eventAlias, eventNeedle);
                const bool matchesReconstruction = reconstructedName &&
                    Internal::ContainsInsensitiveAscii(*reconstructedName, eventNeedle);
                if (!matchesName && !matchesAlias && !matchesReconstruction) continue;
            }
            if (!weaponNeedle.empty())
            {
                bool foundWeapon = false;
                static const char *const weaponFields[] = {
                    "weapon", "weapon_name", "weapon_logclassname", "weapon_def_index", "projectile_weapon_id",
                    "deflection_weapon_id", "weaponid", "itemdefindex"
                };
                if (weaponValueNeedle.empty()) continue;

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
                if (!foundWeapon) continue;
            }
            if (!DemoTimeline::MatchesRoleStateFilters(event, *index, "attacker", attackerClass, attackerTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "victim", victimClass, victimTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "assister", assisterClass, assisterTeam) ||
                !DemoTimeline::MatchesRoleStateFilters(event, *index, "player", playerClass, playerTeam))
                continue;
            auto fieldContains = [&](const char *name, const std::string &needle) {
                if (needle.empty()) return true;
                const auto *value = DemoTimeline::GetField(event, name);
                return value && Internal::ContainsInsensitiveAscii(*value, needle);
            };
            if (!fieldContains("attacker_name", attackerNeedle) ||
                !fieldContains("victim_name", victimNeedle) ||
                !fieldContains("assister_name", assisterNeedle))
                continue;
            if (!specialKill.empty() && !DemoTimeline::MatchesSpecialKill(event, specialKill))
                continue;
            if (!deathType.empty() && !DemoTimeline::MatchesDeathType(event, deathType))
                continue;
            if (!deathCritical.empty() && !DemoTimeline::MatchesDeathCritical(event, deathCritical))
                continue;
            if (!condition.empty() && !DemoTimeline::MatchesCondition(event, condition))
                continue;
            if (!filters.Moment.empty() && !DemoTimeline::MatchesMoment(event, filters.Moment))
                continue;
            if (filters.AirshotsOnly && !DemoTimeline::MatchesMoment(event, "airshot"))
                continue;
            if (!medigunType.empty() &&
                (!DemoTimeline::MatchesMoment(event, "medigun_charge_drop") ||
                 !DemoTimeline::MatchesMedigunType(event, medigunType)))
                continue;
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
                if (!foundPlayer)
                    continue;
            }
            // General text matching is the broadest and most expensive test;
            // run it only after structured filters have narrowed the candidates.
            if (!textMatcher.Matches(event))
                continue;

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
            if (batch.Results.size() >= limit)
            {
                batch.Next.EntryIndex = entryIndex;
                batch.Next.EventIndex = sourceEventIndex + 1;
                if (eventIndex + 1 >= tickEnd)
                {
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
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

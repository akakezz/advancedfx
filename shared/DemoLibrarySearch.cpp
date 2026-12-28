#include "DemoLibrary.h"
#include "DemoLibraryCache.h"
#include "DemoLibraryInternal.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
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

    const auto textNeedle = Lower(filters.Text);
    DemoTimeline::TextMatcher textMatcher(textNeedle);
    const auto demoNeedle = Lower(filters.Demo);
    const auto sourceRootKey = filters.SourceRoot.empty() ? std::string() : CacheStorage::PathKey(filters.SourceRoot);
    const auto mapNeedle = Lower(filters.Map);
    const auto eventNeedle = Lower(filters.Event);
    const auto playerNeedle = Lower(filters.Player);
    const auto weaponNeedle = Lower(filters.Weapon);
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
    const auto entries = Entries();
    const auto cacheDirectory = CacheDirectory();
    const auto optionsFingerprint = GetIndexOptions().Fingerprint();
    std::shared_ptr<DemoTimeline::Index> reusableIndex;
    std::string reusableFileKey;
    std::uintmax_t reusableSize = 0;
    std::int64_t reusableModified = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_SearchSessionIndex && !m_SearchSessionFileKey.empty() &&
            m_SearchSessionIndex->OptionsFingerprint == optionsFingerprint)
        {
            reusableIndex = m_SearchSessionIndex;
            reusableFileKey = m_SearchSessionFileKey;
            reusableSize = m_SearchSessionSourceSize;
            reusableModified = m_SearchSessionSourceModified;
        }
    }

    const auto firstEntry = (std::min)(cursor.EntryIndex, entries.size());
    for (std::size_t entryIndex = firstEntry; entryIndex < entries.size(); ++entryIndex)
    {
        ++batch.Diagnostics.EntriesVisited;
        const auto &entry = entries[entryIndex];
        if (entry.State != EntryState::Indexed)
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
            if (!mapNeedle.empty())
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
            const auto entryPathKey = CacheStorage::PathKey(entry.File);
            if (reusableIndex && entryPathKey == reusableFileKey &&
                sourceSize == reusableSize && sourceModified == reusableModified)
            {
                index = reusableIndex;
                reusableIndex.reset();
                reusableFileKey.clear();
            }
            else
            {
                index = std::make_shared<DemoTimeline::Index>();
                const auto indexStart = std::chrono::steady_clock::now();
                ++batch.Diagnostics.FullIndexLoads;
                const bool loaded = LoadCached(entry.File, *index);
                batch.Diagnostics.FullIndexLoadMilliseconds += static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - indexStart).count());
                if (!loaded)
                {
                    UpdateEntry(entry.File, EntryState::Stale, 0, std::string(),
                                "Cached event index is missing, stale, unreadable, or the demo changed during search.");
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                    continue;
                }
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

        const std::size_t firstEvent = entryIndex == cursor.EntryIndex
            ? (std::min)(cursor.EventIndex, index->Events.size()) : 0;
        for (std::size_t eventIndex = firstEvent; eventIndex < index->Events.size(); ++eventIndex)
        {
            const auto &event = index->Events[eventIndex];
            const auto category = static_cast<std::size_t>(event.Kind);
            if (category >= DemoTimeline::CategoryCount || !filters.Categories[category])
                continue;
            if (filters.RecorderDeathsOnly && !event.RecorderDeath)
                continue;
            if (filters.MinTick >= 0 && event.Tick < filters.MinTick)
                continue;
            if (filters.MaxTick >= 0 && event.Tick > filters.MaxTick)
                continue;
            if (!textMatcher.Matches(event))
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
                const bool numericIdentifierQuery = !weaponNeedle.empty() && weaponNeedle[0] == '#';
                std::string needle = numericIdentifierQuery ? weaponNeedle.substr(1) : weaponNeedle;
                if (needle.empty()) continue;
                auto compact = [](std::string value) {
                    value = Lower(std::move(value));
                    value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) {
                        return c == ' ' || c == '_' || c == '-' || c == '\t';
                    }), value.end());
                    return value;
                };
                const auto compactNeedle = compact(needle);
                for (const char *fieldName : weaponFields)
                {
                    const auto *weapon = DemoTimeline::GetField(event, fieldName);
                    if (!weapon) continue;
                    const auto candidate = Lower(*weapon);
                    if (numericIdentifierQuery)
                    {
                        // #N explicitly opts into the raw numeric identifier
                        // catalog. Match the whole value: #1 must not also hit
                        // weapon ID 10, 11, 100, etc. Keep the supported fields
                        // together because their source-specific namespaces are
                        // not yet represented separately in the UI.
                        if (std::string(fieldName) != "weapon" && std::string(fieldName) != "weapon_name" &&
                            candidate == needle)
                        { foundWeapon = true; break; }
                    }
                    else if ((std::string(fieldName) == "weapon" || std::string(fieldName) == "weapon_name") &&
                             IsWeaponSuggestionValue(*weapon) &&
                             (candidate.find(needle) != std::string::npos ||
                              compact(candidate).find(compactNeedle) != std::string::npos))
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
                batch.Next.EventIndex = eventIndex + 1;
                if (batch.Next.EventIndex >= index->Events.size())
                {
                    batch.Next.EntryIndex = entryIndex + 1;
                    batch.Next.EventIndex = 0;
                }
                batch.Next.Complete = batch.Next.EntryIndex >= entries.size();
                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    if (!batch.Next.Complete && batch.Next.EventIndex > 0)
                    {
                        m_SearchSessionIndex = index;
                        m_SearchSessionFileKey = CacheStorage::PathKey(index->File);
                        m_SearchSessionSourceSize = sourceSize;
                        m_SearchSessionSourceModified = sourceModified;
                    }
                    else
                    {
                        m_SearchSessionIndex.reset();
                        m_SearchSessionFileKey.clear();
                    }
                }
                return finish();
            }
        }
        batch.Next.EntryIndex = entryIndex + 1;
        batch.Next.EventIndex = 0;
    }
    batch.Next.EntryIndex = entries.size();
    batch.Next.EventIndex = 0;
    batch.Next.Complete = true;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_SearchSessionIndex.reset();
        m_SearchSessionFileKey.clear();
    }
    return finish();
}

std::vector<SearchResult> Library::Search(const SearchFilters &filters, std::size_t limit)
{
    SearchCursor cursor;
    auto batch = SearchNext(filters, cursor, limit);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_SearchSessionIndex.reset();
        m_SearchSessionFileKey.clear();
    }
    return std::move(batch.Results);
}

} // namespace DemoLibrary
} // namespace advancedfx

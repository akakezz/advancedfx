#include "DemoLibrary.h"
#include "DemoLibraryCache.h"
#include "DemoLibraryInternal.h"

#include <algorithm>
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

std::uint64_t SearchFilterFingerprint(const SearchFilters &filters)
{
    std::uint64_t hash = 14695981039346656037ull;
    auto add = [&](const std::string &value) {
        for (unsigned char c : value) { hash ^= c; hash *= 1099511628211ull; }
        hash ^= 0xff; hash *= 1099511628211ull;
    };
    add(filters.Text); add(filters.Demo); add(filters.Map); add(filters.Event);
    add(filters.SourceRoot.empty() ? std::string() : CacheStorage::PathKey(filters.SourceRoot));
    add(filters.Player); add(filters.Weapon); add(filters.AttackerClass); add(filters.VictimClass);
    add(filters.AssisterClass); add(filters.AttackerTeam); add(filters.VictimTeam); add(filters.AssisterTeam);
    add(filters.SpecialKill); add(filters.DeathType); add(filters.DeathCritical); add(filters.Condition);
    add(filters.MedigunType); add(filters.Moment); add(filters.PlayerClass); add(filters.PlayerTeam);
    hash ^= filters.AirshotsOnly ? 1 : 0; hash *= 1099511628211ull;
    add(filters.Attacker); add(filters.Victim); add(filters.Assister);
    for (bool enabled : filters.Categories) { hash ^= enabled ? 1 : 0; hash *= 1099511628211ull; }
    hash ^= filters.RecorderDeathsOnly ? 1 : 0; hash *= 1099511628211ull;
    hash ^= static_cast<std::uint32_t>(filters.MinTick); hash *= 1099511628211ull;
    hash ^= static_cast<std::uint32_t>(filters.MaxTick); hash *= 1099511628211ull;
    return hash;
}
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
    if (!limit || cursor.Complete)
        return batch;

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
    const auto filterFingerprint = SearchFilterFingerprint(filters);
    const auto optionsFingerprint = GetIndexOptions().Fingerprint();
    std::shared_ptr<DemoTimeline::Index> reusableIndex;
    std::uintmax_t reusableSize = 0;
    std::int64_t reusableModified = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (cursor.EventIndex == 0)
        {
            m_SearchSessionIndex.reset();
            m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
        }
        else if (m_SearchSessionIndex && m_SearchSessionEntryIndex == cursor.EntryIndex &&
                 m_SearchSessionFilterFingerprint == filterFingerprint &&
                 m_SearchSessionIndex->OptionsFingerprint == optionsFingerprint)
        {
            reusableIndex = m_SearchSessionIndex;
            reusableSize = m_SearchSessionSourceSize;
            reusableModified = m_SearchSessionSourceModified;
        }
    }

    const auto firstEntry = (std::min)(cursor.EntryIndex, entries.size());
    for (std::size_t entryIndex = firstEntry; entryIndex < entries.size(); ++entryIndex)
    {
        const auto &entry = entries[entryIndex];
        if (entry.State != EntryState::Indexed)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        const auto demoName = Lower(entry.File.filename().u8string());
        if (!demoNeedle.empty() && demoName.find(demoNeedle) == std::string::npos)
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
            if (entryIndex == cursor.EntryIndex && reusableIndex &&
                sourceSize == reusableSize && sourceModified == reusableModified)
            {
                index = reusableIndex;
                reusableIndex.reset();
            }
            else
            {
                index = std::make_shared<DemoTimeline::Index>();
                if (!LoadCached(entry.File, *index))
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

        if (!mapNeedle.empty() && Lower(index->Map).find(mapNeedle) == std::string::npos)
            continue;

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
                const bool matchesName = event.Name.find(eventNeedle) != std::string::npos;
                const bool matchesAlias = eventAlias && Lower(*eventAlias).find(eventNeedle) != std::string::npos;
                const bool matchesReconstruction = reconstructedName &&
                    Lower(*reconstructedName).find(eventNeedle) != std::string::npos;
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
                return value && Lower(*value).find(needle) != std::string::npos;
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
                            Lower(field.second).find(playerNeedle) != std::string::npos)
                            return true;
                    return false;
                };
                foundPlayer = matchPlayerFields(event.Fields);
                if (!foundPlayer)
                    for (const auto &field : event.EnrichedFields)
                        if (field.Layer == DemoTimeline::FieldLayer::Context &&
                            DemoTimeline::IsPlayerNameField(field.Name) &&
                            DemoTimeline::IsPlayerNameValue(field.Value) &&
                            Lower(field.Value).find(playerNeedle) != std::string::npos)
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
                        m_SearchSessionEntryIndex = entryIndex;
                        m_SearchSessionFilterFingerprint = filterFingerprint;
                        m_SearchSessionSourceSize = sourceSize;
                        m_SearchSessionSourceModified = sourceModified;
                    }
                    else
                    {
                        m_SearchSessionIndex.reset();
                        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
                    }
                }
                return batch;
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
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    }
    return batch;
}

std::vector<SearchResult> Library::Search(const SearchFilters &filters, std::size_t limit)
{
    SearchCursor cursor;
    auto batch = SearchNext(filters, cursor, limit);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_SearchSessionIndex.reset();
        m_SearchSessionEntryIndex = static_cast<std::size_t>(-1);
    }
    return std::move(batch.Results);
}

} // namespace DemoLibrary
} // namespace advancedfx

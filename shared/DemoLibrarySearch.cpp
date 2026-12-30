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

} // namespace

const DemoTimeline::SearchEventRow &SearchResult::Row() const
{
    return CatalogItem->Rows.at(EventIndex);
}

DemoTimeline::SearchEventView SearchResult::EventView() const
{
    return DemoTimeline::MakeSearchEventView(Row(), CatalogItem->Strings, CatalogItem->Fields);
}

const std::string &SearchResult::EventName() const
{
    return CatalogItem->Strings.at(Row().NameId);
}

const std::string &SearchResult::EventSummary() const
{
    return CatalogItem->Strings.at(Row().SummaryId);
}

int SearchResult::EventTick() const
{
    return Row().Tick;
}

DemoTimeline::Category SearchResult::EventKind() const
{
    return Row().Kind;
}

const std::string &SearchResult::DisplaySummary() const
{
    if (!DisplaySummaryReady)
    {
        DisplaySummaryCache = DemoTimeline::DisplaySummary(EventView());
        DisplaySummaryReady = true;
    }
    return DisplaySummaryCache;
}

bool SearchResult::HasDerivedFields() const
{
    const auto event = EventView();
    if (!event.Fields) return false;
    const auto end = static_cast<std::size_t>(event.FirstField) + event.FieldCount;
    for (std::size_t i = event.FirstField; i < end; ++i)
        if ((*event.Fields)[i].Layer == static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Derived))
            return true;
    return false;
}

const DemoTimeline::Event &SearchResult::EventValue() const
{
    if (!EventData)
        EventData = std::make_shared<const DemoTimeline::Event>(
            DemoTimeline::MaterializeSearchEvent(EventView()));
    return *EventData;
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
    std::shared_ptr<const SearchCatalog> searchCatalog;
    bool searchCatalogReady = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        entries = m_Entries;
        searchCatalog = m_SearchCatalog;
        searchCatalogReady = m_SearchCatalogReady;
    }
    if (!searchCatalogReady || !searchCatalog) return finish();
    const auto sourceRootKey = filters.SourceRoot.empty()
        ? std::string() : CacheStorage::PathKey(filters.SourceRoot);
    const auto textNeedle = Lower(filters.Text);
    const DemoTimeline::TextMatcher textMatcher(textNeedle);
    const auto demoNeedle = Lower(filters.Demo);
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
    // The compact row table is intentionally scanned directly. Tick bounds are
    // the only pre-scan narrowing step; category and structured filters are
    // evaluated against integer-referenced fields in the rows themselves.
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
        if (entry.EventCount == 0)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        const auto demoName = entry.File.filename().u8string();
        if (!demoNeedle.empty() && !Internal::ContainsInsensitiveAscii(demoName, demoNeedle))
            continue;
        // Source roots are canonicalized during refresh; matching here never touches the filesystem.
        if (!sourceRootKey.empty() && entry.SourceRootKey != sourceRootKey)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        if (!mapNeedle.empty() && !Internal::ContainsInsensitiveAscii(entry.Map, mapNeedle))
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }

        const auto catalogFound = searchCatalog->find(entry.SearchKey);
        if (catalogFound == searchCatalog->end() || !catalogFound->second ||
            catalogFound->second->Rows.size() != entry.EventCount)
        {
            batch.Next.EntryIndex = entryIndex + 1;
            batch.Next.EventIndex = 0;
            continue;
        }
        const auto &catalogItem = *catalogFound->second;
        const DemoTimeline::Index *index = &catalogItem.RoleIndex;
        const auto &rows = catalogItem.Rows;
        std::size_t minEventIndex = 0;
        std::size_t maxEventIndex = rows.size();
        if (filters.MinTick >= 0)
        {
            minEventIndex = static_cast<std::size_t>(std::lower_bound(rows.begin(), rows.end(), filters.MinTick,
                [](const DemoTimeline::SearchEventRow &row, int tick) {
                    return row.Tick < tick;
                }) - rows.begin());
        }
        if (filters.MaxTick >= 0)
        {
            maxEventIndex = static_cast<std::size_t>(std::upper_bound(rows.begin(), rows.end(), filters.MaxTick,
                [](int tick, const DemoTimeline::SearchEventRow &row) {
                    return tick < row.Tick;
                }) - rows.begin());
        }
        if (maxEventIndex < minEventIndex) maxEventIndex = minEventIndex;

        auto processEvent = [&](const DemoTimeline::SearchEventRow &row,
                                const DemoTimeline::SearchEventView &event) -> bool {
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
                if (event.Strings && event.Fields)
                {
                    const auto fieldEnd = static_cast<std::size_t>(event.FirstField) + event.FieldCount;
                    for (std::size_t fieldIndex = event.FirstField; fieldIndex < fieldEnd; ++fieldIndex)
                    {
                        const auto &field = (*event.Fields)[fieldIndex];
                        if (field.Layer != 0xff &&
                            field.Layer != static_cast<std::uint8_t>(DemoTimeline::FieldLayer::Context))
                            continue;
                        if (field.NameId >= event.Strings->size() || field.ValueId >= event.Strings->size())
                            continue;
                        const auto &name = (*event.Strings)[field.NameId];
                        const auto &value = (*event.Strings)[field.ValueId];
                        if (DemoTimeline::IsPlayerNameField(name) &&
                            DemoTimeline::IsPlayerNameValue(value) &&
                            Internal::ContainsInsensitiveAscii(value, playerNeedle))
                        { foundPlayer = true; break; }
                    }
                }
                if (!foundPlayer) return false;
            }
            // General text matching is the broadest and most expensive test;
            // run it only after structured filters have narrowed the candidates.
            if (!textNeedle.empty() && !textMatcher.Matches(event))
                return false;

            SearchResult result;
            result.File = entry.File;
            result.SourceRoot = entry.SourceRoot;
            result.Map = entry.Map;
            result.TotalTicks = catalogItem.TotalTicks;
            result.Interval = catalogItem.Interval;
            result.SourceSize = entry.Size;
            result.SourceModified = entry.Modified;
            result.EventIndex = row.EventIndex;
            result.CatalogItem = catalogFound->second;
            batch.Results.push_back(std::move(result));
            return batch.Results.size() >= limit;
        };

        const std::size_t firstRow = entryIndex == cursor.EntryIndex
            ? (std::min)(cursor.EventIndex, maxEventIndex) : minEventIndex;
        for (std::size_t sourceEventIndex = (std::max)(firstRow, minEventIndex);
             sourceEventIndex < maxEventIndex; ++sourceEventIndex)
        {
            const auto &row = rows[sourceEventIndex];
            ++batch.Diagnostics.SearchRowsExamined;
            const auto event = DemoTimeline::MakeSearchEventView(row, catalogItem.Strings, catalogItem.Fields);
            if (!event.Strings || !event.Fields) continue;
            if (processEvent(row, event))
            {
                if (sourceEventIndex + 1 >= maxEventIndex)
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
                return finish();
            }
        }
        batch.Next.EntryIndex = entryIndex + 1;
        batch.Next.EventIndex = 0;
    }
    batch.Next.EntryIndex = entries.size();
    batch.Next.EventIndex = 0;
    batch.Next.Complete = true;
    return finish();
}

std::vector<SearchResult> Library::Search(const SearchFilters &filters, std::size_t limit)
{
    SearchCursor cursor;
    auto batch = SearchNext(filters, cursor, limit);
    return std::move(batch.Results);
}

} // namespace DemoLibrary
} // namespace advancedfx

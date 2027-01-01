#include "CameraOverlayDemoLibrary.h"
#include "CameraOverlaySequencer.h"
#include "CameraOverlay.h"
#include "hlaeFolder.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <future>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <shared/DemoBookmarks.h>
#include <shared/DemoCollections.h>
#include <shared/DemoLibrary.h>
#include <shared/DemoTimeline.h>
#include <shared/overlay/third_party/imgui_filebrowser/imfilebrowser.h>
#include <shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h>

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#endif

extern bool GetCurrentDemoTick(int &tick);

namespace AfxHookSource
{
namespace CameraOverlay
{

// Demo Library, native bookmark, and collection UI implementation.
//
// This implementation is compiled as its own translation unit.
// Cross-boundary overlay state and operations arrive through DemoLibraryOverlayContext.
//
// Keep user preference keys, bookmark synchronization, collection storage,
// and search semantics stable when editing this file.

static void DrawDemoLibraryHint(const char *text)
{
    TextSecondary("[?]");
    if (ImGui::IsItemHovered())
        DrawOverlayTooltip(text ? text : "");
}

static unsigned long long DemoLibrarySettingsStringHash(const std::string &value)
{
	unsigned long long hash = 14695981039346656037ull;
	for (unsigned char byte : value)
	{
		hash ^= byte;
		hash *= 1099511628211ull;
	}
	return hash;
}

// Must outlive g_DemoLibraryUi below: its SearchWorker future can still be
// running with a pointer to this Library during static destruction.
static advancedfx::DemoLibrary::Library g_DemoLibrary;

struct DemoBookmarkListEntry
{
    std::filesystem::path DemoFile;
    std::filesystem::path SourceRoot;
    std::string Label;
    std::string RecordedAt;
    int Tick = 0;
    std::size_t MasterLineIndex = static_cast<std::size_t>(-1);
    std::size_t JsonEventIndex = static_cast<std::size_t>(-1);
    // Pre-normalized once when the folder scan completes; avoids rebuilding
    // and lowercasing the full row text on every Bookmark-tab frame.
    std::string SearchKey;
};

static constexpr std::size_t NoDemoBookmarkIndex = static_cast<std::size_t>(-1);

static bool DemoBookmarkListEntryLess(const DemoBookmarkListEntry &a,
                                      const DemoBookmarkListEntry &b)
{
    if (a.SourceRoot.u8string() != b.SourceRoot.u8string())
        return a.SourceRoot.u8string() < b.SourceRoot.u8string();
    const bool aHasMaster = a.MasterLineIndex != NoDemoBookmarkIndex;
    const bool bHasMaster = b.MasterLineIndex != NoDemoBookmarkIndex;
    if (aHasMaster != bHasMaster) return aHasMaster;
    if (aHasMaster && a.MasterLineIndex != b.MasterLineIndex)
        return a.MasterLineIndex < b.MasterLineIndex;
    if (!aHasMaster && a.DemoFile.u8string() != b.DemoFile.u8string())
        return a.DemoFile.u8string() < b.DemoFile.u8string();
    if (!aHasMaster && a.JsonEventIndex != b.JsonEventIndex)
        return a.JsonEventIndex < b.JsonEventIndex;
    if (a.DemoFile.u8string() != b.DemoFile.u8string())
        return a.DemoFile.u8string() < b.DemoFile.u8string();
    return a.Tick < b.Tick;
}

static std::string DemoBookmarkListSearchKey(const DemoBookmarkListEntry &item)
{
    std::string key = item.Label + " " + item.DemoFile.filename().u8string() + " " +
        item.SourceRoot.u8string() + " " + item.RecordedAt + " " + std::to_string(item.Tick);
    for (auto &c : key)
        if ('A' <= c && c <= 'Z') c = char(c - 'A' + 'a');
    return key;
}

struct DemoBookmarkRootScanTiming
{
    std::filesystem::path Root;
    std::uint64_t ElapsedMilliseconds = 0;
    std::size_t BookmarkCount = 0;
    std::string Error;
};

struct DemoBookmarkScanResult
{
    std::vector<DemoBookmarkListEntry> Results;
    std::vector<DemoBookmarkRootScanTiming> RootTimings;
    std::string Status;
    std::uint64_t RequestGeneration = 0;
    std::size_t JsonOnlyBookmarkCount = 0;
    bool IncludesJsonOnly = false;
    bool Completed = false;
};

struct DemoLibrarySearchCatalogResult
{
    std::filesystem::path Scope;
    std::uint64_t RequestGeneration = 0;
    std::uint64_t CatalogGeneration = 0;
    std::vector<advancedfx::DemoTimeline::EventTypeInfo> Events;
    advancedfx::DemoLibrary::SuggestionCatalog Suggestions;
    std::string Error;
};

struct DemoLibraryDiagnosticsResult
{
    std::uint64_t RequestGeneration = 0;
    std::uint64_t CatalogGeneration = 0;
    advancedfx::DemoLibrary::NetworkDiagnosticsSummary Summary;
    std::vector<advancedfx::DemoTimeline::EventTypeInfo> Events;
    std::string Error;
};

struct DemoLibraryUiState
{
    char Query[256] = {};
    char DemoFilter[128] = {};
    std::filesystem::path SearchSourceRoot;
    char MapFilter[128] = {};
    char EventFilter[128] = {};
    char ConditionFilter[128] = {};
    char PlayerFilter[128] = {};
    char WeaponFilter[128] = {};
    char AttackerNameFilter[128] = {};
    char VictimNameFilter[128] = {};
    char AssisterNameFilter[128] = {};
    int AttackerClassFilter = 0, VictimClassFilter = 0, AssisterClassFilter = 0;
    int AttackerTeamFilter = 0, VictimTeamFilter = 0, AssisterTeamFilter = 0;
    int SpecialKillFilter = 0, MomentFilter = 0, DeathCauseFilter = 0, DeathCriticalFilter = 0, MedigunTypeFilter = 0;
    int PlayerClassFilter = 0, PlayerTeamFilter = 0;
    bool AirshotsOnly = false;
    bool Categories[advancedfx::DemoTimeline::CategoryCount] = {true, true, true, true, true, true, true, true, true, true, false};
    bool RecorderDeathsOnly = false;
    int MinTick = -1;
    int MaxTick = -1;
    std::future<advancedfx::DemoLibrary::SearchBatch> SearchWorker;
    std::uint64_t SearchGeneration = 0;
    std::uint64_t SearchWorkerGeneration = 0;
    std::vector<advancedfx::DemoLibrary::SearchResult> Results;
    std::filesystem::path SearchInspectorFile;
    std::uint32_t SearchInspectorEventIndex = (std::numeric_limits<std::uint32_t>::max)();
    std::uint64_t SearchInspectorGeneration = 0;
    std::shared_ptr<advancedfx::DemoTimeline::Event> SearchInspectorEvent;
    std::string SearchInspectorStatus;
    advancedfx::DemoLibrary::SearchFilters LastSearchFilters;
    advancedfx::DemoLibrary::SearchCursor SearchCursor;
    bool SearchHasMore = false;
    int SelectedResult = -1;
    bool RestoreSelectedResult = false;
    advancedfx::DemoTimeline::IndexOptions IndexConfig;
    bool IndexConfigLoaded = false;
    std::string SearchStatus;
    advancedfx::DemoLibrary::SearchDiagnostics LastSearchDiagnostics;
    std::future<DemoLibrarySearchCatalogResult> SearchCatalogWorker;
    std::uint64_t SearchCatalogRequestGeneration = 0;
    std::uint64_t SearchCatalogReadyGeneration = 0;
    std::uint64_t SearchCatalogReadyVersion = 0;
    std::uint64_t SearchCatalogPendingVersion = 0;
    std::filesystem::path SearchCatalogPendingScope;
    std::filesystem::path SearchCatalogReadyScope;
    std::vector<advancedfx::DemoTimeline::EventTypeInfo> SearchEventCatalog;
    advancedfx::DemoLibrary::SuggestionCatalog SearchAutocompleteCatalog;
    std::vector<std::string> SearchSuggestionValues;
    std::string SearchCatalogStatus;
    std::uint64_t LibrarySnapshotGeneration = 0;
    std::vector<std::filesystem::path> LibrarySnapshotRoots;
    std::vector<advancedfx::DemoLibrary::Entry> LibrarySnapshotEntries;
    std::future<DemoLibraryDiagnosticsResult> DiagnosticsWorker;
    std::uint64_t DiagnosticsRequestGeneration = 0;
    std::uint64_t DiagnosticsReadyGeneration = 0;
    std::uint64_t DiagnosticsReadyVersion = 0;
    std::uint64_t DiagnosticsPendingVersion = 0;
    advancedfx::DemoLibrary::NetworkDiagnosticsSummary DiagnosticsSummary;
    std::vector<advancedfx::DemoTimeline::EventTypeInfo> DiagnosticsEventCatalog;
    std::string DiagnosticsStatus;
    bool PendingSeek = false;
    std::filesystem::path PendingFile;
    int PendingTick = 0;
    int PendingSeekWaitFrames = 0;
    bool PendingSeekLeadIn = true;
    bool PendingSeekRequiresIndex = true;
    std::filesystem::path PendingCacheDeleteFolder;
    std::filesystem::path BookmarkDemoFile;
    std::vector<DemoBookmarkListEntry> BookmarkResults;
    std::future<DemoBookmarkScanResult> BookmarkWorker;
    std::shared_ptr<std::atomic_bool> BookmarkCancel;
    std::uint64_t BookmarkRequestGeneration = 0;
    std::uint64_t BookmarkRunningGeneration = 0;
    std::uint64_t BookmarkResultsGeneration = 0;
    std::vector<DemoBookmarkRootScanTiming> BookmarkRootTimings;
    std::vector<std::size_t> VisibleBookmarkResults;
    std::string BookmarkFilterQuery;
    std::filesystem::path BookmarkFilterRoot;
    std::uint64_t BookmarkFilterGeneration = 0;
    char BookmarkQuery[192] = {};
    std::filesystem::path BookmarkSourceRoot;
    int SelectedBookmarkResult = -1;
    int BookmarkSelectedTick = -1;
    std::string BookmarkSelectedLabel;
    std::string BookmarkSelectedRecordedAt;
    std::size_t BookmarkSelectedJsonEventIndex = NoDemoBookmarkIndex;
    std::size_t BookmarkSelectedMasterLineIndex = NoDemoBookmarkIndex;
    std::size_t BookmarkJsonOnlyRecoveryCount = 0;
    bool BookmarkJsonOnlyRecoveryLoaded = false;
    bool BookmarkScanIncludesJsonOnly = false;
    bool BookmarkSelectionPending = false;
    bool BookmarkListLoaded = false;
    bool BookmarkListDirty = true;
    bool BookmarkRetryBlocked = false;
    std::string BookmarkRootSignature;
    std::string BookmarkListStatus;
    bool PendingDeleteEnabledCaches = false;
};
static DemoLibraryUiState g_DemoLibraryUi;

static bool DemoBookmarkResultMatchesSelection(
    const DemoBookmarkListEntry &candidate, const DemoLibraryUiState &ui)
{
    if (candidate.DemoFile != ui.BookmarkDemoFile ||
        candidate.Tick != ui.BookmarkSelectedTick ||
        candidate.Label != ui.BookmarkSelectedLabel ||
        candidate.RecordedAt != ui.BookmarkSelectedRecordedAt)
        return false;
    if (ui.BookmarkSelectedMasterLineIndex != NoDemoBookmarkIndex)
        return candidate.MasterLineIndex == ui.BookmarkSelectedMasterLineIndex;
    if (ui.BookmarkSelectedJsonEventIndex != NoDemoBookmarkIndex)
        return candidate.JsonEventIndex == ui.BookmarkSelectedJsonEventIndex;
    return true;
}

struct DemoBookmarkEditorState
{
    std::filesystem::path File;
    advancedfx::DemoBookmarks::Document Document;
    bool LoadAttempted = false;
    int Selected = -1;
    int EditTick = 0;
    char EditLabel[192] = {};
    int AddTick = 0;
    bool AddInitialized = false;
    char AddLabel[192] = "General";
    std::string Status;
};
static std::map<std::string, DemoBookmarkEditorState> g_DemoBookmarkEditors;

struct DemoCollectionsUiState
{
    char CreateName[257] = {};
    char CreateDescription[8193] = {};
    std::uint64_t SelectedCollectionId = 0;
    std::uint64_t SelectedReferenceId = 0;
    std::string SourceFilter;
    std::uint64_t EditCollectionId = 0;
    std::uint64_t EditReferenceId = 0;
    char CollectionName[257] = {};
    char CollectionDescription[8193] = {};
    char CollectionSourceLabel[257] = {};
    char ReferenceTitle[257] = {};
    char ReferenceNote[16385] = {};
    int ReferenceStartTick = 0;
    int ReferenceEndTick = -1;
    int ReferenceRating = 0;
    int NewMomentEndTick = -1;
    std::uint64_t RelinkCollectionId = 0;
    std::uint64_t RelinkReferenceId = 0;
    std::vector<advancedfx::DemoCollections::Collection> CollectionsCache;
    bool CollectionsLoaded = false;
    bool CollectionsSourceIndexDirty = true;
    std::uint64_t CollectionsSourceIndexLibraryGeneration = 0;
    std::map<std::uint64_t, std::vector<std::filesystem::path>> CollectionsSourceRoots;
    std::vector<std::filesystem::path> CollectionsSourceFilterOptions;
    std::string Status;
};
static DemoCollectionsUiState g_DemoCollectionsUi;
static advancedfx::DemoCollections::Store g_DemoCollections;
static bool g_DemoCollectionsInitializationAttempted = false;

static std::string DemoBookmarkEditorKey(const std::filesystem::path &file)
{
    std::error_code error;
    auto canonical = std::filesystem::weakly_canonical(file, error);
    return (error ? file.lexically_normal() : canonical).u8string();
}

static DemoBookmarkEditorState &GetDemoBookmarkEditor(const std::filesystem::path &file)
{
    const auto key = DemoBookmarkEditorKey(file);
    auto &editor = g_DemoBookmarkEditors[key];
    if (editor.File != file)
    {
        editor = {};
        editor.File = file;
    }
    if (!editor.LoadAttempted)
    {
        editor.LoadAttempted = true;
        std::string error;
        if (advancedfx::DemoBookmarks::Load(file, editor.Document, &error))
        {
            editor.Status = editor.Document.Warning;
            if (editor.AddTick < 0) editor.AddTick = 0;
        }
        else
            editor.Status = error;
    }
    return editor;
}

static bool ReloadDemoBookmarkEditor(DemoBookmarkEditorState &editor)
{
    editor.LoadAttempted = false;
    editor.Selected = -1;
    editor.EditLabel[0] = 0;
    editor.EditTick = 0;
    editor.AddInitialized = false;
    editor.Status.clear();
    auto &reloaded = GetDemoBookmarkEditor(editor.File);
    return reloaded.Document.Loaded;
}

static void UpdateDemoBookmarkResultsAfterSave(const DemoBookmarkEditorState &editor)
{
    auto &ui = g_DemoLibraryUi;
    if (ui.BookmarkWorker.valid())
    {
        // Saving while an initial/refresh scan is active invalidates that
        // snapshot so its pre-save rows cannot replace the updated bookmark.
        ++ui.BookmarkRequestGeneration;
        ui.BookmarkListDirty = true;
        if (ui.BookmarkCancel) ui.BookmarkCancel->store(true);
        return;
    }
    if (!ui.BookmarkListLoaded)
    {
        ui.BookmarkListDirty = true;
        return;
    }
    const auto roots = g_DemoLibrary.Roots();
    const auto rootKey = DemoBookmarkEditorKey(editor.File.parent_path());
    const auto root = std::find_if(roots.begin(), roots.end(), [&](const auto &candidate) {
        return DemoBookmarkEditorKey(candidate) == rootKey;
    });
    if (root == roots.end()) return;

    const auto fileKey = DemoBookmarkEditorKey(editor.File);
    ui.BookmarkResults.erase(std::remove_if(ui.BookmarkResults.begin(), ui.BookmarkResults.end(),
        [&](const DemoBookmarkListEntry &item) {
            return DemoBookmarkEditorKey(item.DemoFile) == fileKey;
        }), ui.BookmarkResults.end());

    for (const auto &bookmark : editor.Document.Bookmarks)
    {
        if (bookmark.MasterLineIndex == NoDemoBookmarkIndex) continue;
        DemoBookmarkListEntry item;
        item.DemoFile = editor.File;
        item.SourceRoot = *root;
        item.Label = bookmark.Label;
        item.RecordedAt = bookmark.RecordedAt;
        item.Tick = bookmark.Tick;
        item.MasterLineIndex = bookmark.MasterLineIndex;
        item.JsonEventIndex = bookmark.JsonEventIndex;
        item.SearchKey = DemoBookmarkListSearchKey(item);
        ui.BookmarkResults.emplace_back(std::move(item));
    }
    std::stable_sort(ui.BookmarkResults.begin(), ui.BookmarkResults.end(), DemoBookmarkListEntryLess);
    ui.BookmarkJsonOnlyRecoveryCount = static_cast<std::size_t>(std::count_if(
        ui.BookmarkResults.begin(), ui.BookmarkResults.end(),
        [](const DemoBookmarkListEntry &item) {
            return item.MasterLineIndex == NoDemoBookmarkIndex &&
                item.JsonEventIndex != NoDemoBookmarkIndex;
        }));
    ui.SelectedBookmarkResult = -1;
    for (std::size_t i = 0; i < ui.BookmarkResults.size(); ++i)
        if (DemoBookmarkResultMatchesSelection(ui.BookmarkResults[i], ui))
        {
            ui.SelectedBookmarkResult = static_cast<int>(i);
            break;
        }
    ++ui.BookmarkResultsGeneration;
    ui.BookmarkFilterGeneration = 0;
}

static bool SaveDemoBookmarkEditor(DemoBookmarkEditorState &editor)
{
    std::string error;
    if (!advancedfx::DemoBookmarks::Save(editor.Document, &error))
    {
        editor.Status = error;
        return false;
    }
    editor.Status = editor.Document.Warning.empty() ? "TF2 bookmark files updated." : editor.Document.Warning;
    if (editor.Selected >= static_cast<int>(editor.Document.Bookmarks.size()))
        editor.Selected = editor.Document.Bookmarks.empty() ? -1 : int(editor.Document.Bookmarks.size() - 1);
    if (editor.Selected >= 0)
    {
        const auto &bookmark = editor.Document.Bookmarks[std::size_t(editor.Selected)];
        editor.EditTick = bookmark.Tick;
        std::snprintf(editor.EditLabel, sizeof(editor.EditLabel), "%s", bookmark.Label.c_str());
        g_DemoLibraryUi.BookmarkDemoFile = editor.File;
        g_DemoLibraryUi.BookmarkSelectedTick = bookmark.Tick;
        g_DemoLibraryUi.BookmarkSelectedLabel = bookmark.Label;
        g_DemoLibraryUi.BookmarkSelectedRecordedAt = bookmark.RecordedAt;
        g_DemoLibraryUi.BookmarkSelectedJsonEventIndex = bookmark.JsonEventIndex;
        g_DemoLibraryUi.BookmarkSelectedMasterLineIndex = bookmark.MasterLineIndex;
    }
    else if (g_DemoLibraryUi.BookmarkDemoFile == editor.File)
    {
        g_DemoLibraryUi.BookmarkSelectedTick = -1;
        g_DemoLibraryUi.BookmarkSelectedLabel.clear();
        g_DemoLibraryUi.BookmarkSelectedRecordedAt.clear();
        g_DemoLibraryUi.BookmarkSelectedJsonEventIndex = NoDemoBookmarkIndex;
        g_DemoLibraryUi.BookmarkSelectedMasterLineIndex = NoDemoBookmarkIndex;
    }
    UpdateDemoBookmarkResultsAfterSave(editor);
    return true;
}

static void SelectDemoBookmark(DemoBookmarkEditorState &editor, int index)
{
    if (index < 0 || static_cast<std::size_t>(index) >= editor.Document.Bookmarks.size())
    {
        editor.Selected = -1;
        editor.EditLabel[0] = 0;
        editor.EditTick = 0;
        if (g_DemoLibraryUi.BookmarkDemoFile == editor.File)
        {
            g_DemoLibraryUi.BookmarkSelectedTick = -1;
            g_DemoLibraryUi.BookmarkSelectedLabel.clear();
            g_DemoLibraryUi.BookmarkSelectedRecordedAt.clear();
            g_DemoLibraryUi.BookmarkSelectedJsonEventIndex = NoDemoBookmarkIndex;
            g_DemoLibraryUi.BookmarkSelectedMasterLineIndex = NoDemoBookmarkIndex;
        }
        return;
    }
    editor.Selected = index;
    const auto &bookmark = editor.Document.Bookmarks[std::size_t(index)];
    editor.EditTick = bookmark.Tick;
    std::snprintf(editor.EditLabel, sizeof(editor.EditLabel), "%s", bookmark.Label.c_str());
    g_DemoLibraryUi.BookmarkDemoFile = editor.File;
    g_DemoLibraryUi.BookmarkSelectedTick = bookmark.Tick;
    g_DemoLibraryUi.BookmarkSelectedLabel = bookmark.Label;
    g_DemoLibraryUi.BookmarkSelectedRecordedAt = bookmark.RecordedAt;
    g_DemoLibraryUi.BookmarkSelectedJsonEventIndex = bookmark.JsonEventIndex;
    g_DemoLibraryUi.BookmarkSelectedMasterLineIndex = bookmark.MasterLineIndex;
}

static void ResetDemoLibrarySearchResults()
{
    auto &ui = g_DemoLibraryUi;
    ++ui.SearchGeneration;
    // A completed future may still be waiting to be collected when a refresh or
    // profile change clears the visible results. Consume it here so the old
    // result page cannot be appended again later in the same frame.
    if (ui.SearchWorker.valid() &&
        ui.SearchWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try { ui.SearchWorker.get(); }
        catch (...) {}
    }
    ui.Results.clear();
    ui.SelectedResult = -1;
    ui.RestoreSelectedResult = false;
    ui.SearchCursor = advancedfx::DemoLibrary::SearchCursor();
    ui.SearchHasMore = false;
}

static std::string DemoLibraryEventDisplayName(const std::string &rawName)
{
    std::string name = rawName;
    if (name.compare(0, 8, "derived_") == 0) name.erase(0, 8);
    static const std::pair<const char *, const char *> labels[] = {
        {"player_death", "Player death"}, {"player_hurt", "Player damaged"},
        {"player_condition_changed", "Status effect changed"}, {"projectile_direct_hit", "Projectile direct hit"},
        {"projectile_deflected", "Projectile reflected"}, {"object_deflected", "Projectile reflected"},
        {"medic_uber_drop", "ÜberCharge dropped"}, {"medic_kritzkrieg_charge_drop", "Kritzkrieg charge dropped"},
        {"medic_quickfix_charge_drop", "Quick-Fix charge dropped"}, {"medic_vaccinator_charge_drop", "Vaccinator charge dropped"},
        {"medic_full_charge_drop", "Medigun charge dropped (type unknown)"},
        {"player_ignited", "Player ignited"}, {"player_jarated", "Player hit by Jarate"},
        {"player_milked", "Player covered in Mad Milk"}, {"player_gassed", "Player covered in Gas"},
        {"player_bleeding", "Player bleeding"}, {"player_stunned", "Player stunned"},
        {"building_created", "Building created"}, {"building_completed", "Building completed"},
        {"building_upgraded", "Building upgraded"}, {"building_sapped", "Building sapped"},
        {"building_removed", "Building removed"}, {"flag_picked_up", "Flag picked up"},
        {"flag_dropped", "Flag dropped"}, {"flag_reset", "Flag reset"},
        {"control_point_owner_changed", "Control point captured"}, {"payload_progress_milestone", "Payload progress milestone"}
    };
    for (const auto &entry : labels)
        if (name == entry.first) return entry.second;
    std::replace(name.begin(), name.end(), '_', ' ');
    if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    return name;
}

static const char *DemoLibraryCategoryName(advancedfx::DemoTimeline::Category category)
{
    switch (category)
    {
    case advancedfx::DemoTimeline::Category::StatusEffects: return "Status effects";
    case advancedfx::DemoTimeline::Category::Round: return "Round";
    case advancedfx::DemoTimeline::Category::Objective: return "Objective";
    case advancedfx::DemoTimeline::Category::Player: return "Player";
    case advancedfx::DemoTimeline::Category::Building: return "Building";
    case advancedfx::DemoTimeline::Category::Combat: return "Combat";
    case advancedfx::DemoTimeline::Category::Deaths: return "Deaths";
    case advancedfx::DemoTimeline::Category::Support: return "Support";
    case advancedfx::DemoTimeline::Category::Movement: return "Movement";
    case advancedfx::DemoTimeline::Category::Special: return "Special";
    case advancedfx::DemoTimeline::Category::Other: return "Other";
    }
    return "Other";
}

static ImVec4 DemoLibraryCategoryColor(advancedfx::DemoTimeline::Category category)
{
    switch (category)
    {
    case advancedfx::DemoTimeline::Category::StatusEffects: return ImVec4(0.74f, 0.63f, 1.0f, 1.0f);
    case advancedfx::DemoTimeline::Category::Round: return ImVec4(0.75f, 0.68f, 1.0f, 1.0f);
    case advancedfx::DemoTimeline::Category::Objective: return ImVec4(1.0f, 0.78f, 0.36f, 1.0f);
    case advancedfx::DemoTimeline::Category::Player: return ImVec4(0.48f, 0.78f, 1.0f, 1.0f);
    case advancedfx::DemoTimeline::Category::Building: return ImVec4(0.76f, 0.57f, 0.96f, 1.0f);
    case advancedfx::DemoTimeline::Category::Combat: return ImVec4(1.0f, 0.36f, 0.30f, 1.0f);
    case advancedfx::DemoTimeline::Category::Deaths: return ImVec4(0.90f, 0.28f, 0.24f, 1.0f);
    case advancedfx::DemoTimeline::Category::Support: return ImVec4(0.36f, 0.82f, 0.72f, 1.0f);
    case advancedfx::DemoTimeline::Category::Movement: return ImVec4(0.42f, 0.72f, 0.96f, 1.0f);
    case advancedfx::DemoTimeline::Category::Special: return ImVec4(0.95f, 0.72f, 0.35f, 1.0f);
    case advancedfx::DemoTimeline::Category::Other: return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    }
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

static ImVec4 DemoLibraryStateColor(advancedfx::DemoLibrary::EntryState state)
{
    using advancedfx::DemoLibrary::EntryState;
    switch (state)
    {
    case EntryState::Indexed: return ImVec4(0.45f, 0.82f, 0.55f, 1.0f);
    case EntryState::Indexing: return ImVec4(1.0f, 0.82f, 0.38f, 1.0f);
    case EntryState::Failed: return ImVec4(1.0f, 0.42f, 0.42f, 1.0f);
    case EntryState::Stale: return ImVec4(1.0f, 0.68f, 0.38f, 1.0f);
    case EntryState::Missing: return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    case EntryState::Discovered: return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    }
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

static std::string DemoLibraryLower(std::string value)
{
    for (auto &c : value)
        if ('A' <= c && c <= 'Z') c = char(c - 'A' + 'a');
    return value;
}

static std::map<std::string, std::string> &DemoLibraryPendingAutocompleteCompletions()
{
    static std::map<std::string, std::string> pending;
    return pending;
}

static void DemoLibraryQueueAutocompleteCompletion(const char *fieldKey, char *buffer,
    std::size_t bufferSize, const std::string &value)
{
    // Update the caller's buffer immediately so selecting from an empty field
    // visibly fills it just like the Events search field. Keep the deferred
    // copy as well: InputText can still finish committing its internal edit
    // buffer after losing focus, so re-apply the value after its next call.
    if (buffer && bufferSize > 0)
        std::snprintf(buffer, bufferSize, "%s", value.c_str());
    DemoLibraryPendingAutocompleteCompletions()[fieldKey ? fieldKey : ""] = value;
}

static bool DemoLibraryAutocompleteInputText(const char *label, char *buffer, std::size_t bufferSize,
    const char *fieldKey, bool &completionApplied)
{
    const bool changed = ImGui::InputText(label, buffer, bufferSize);
    completionApplied = false;

    // InputText may commit its private edit buffer when it notices focus loss.
    // Apply a mouse-selected suggestion immediately after that commit on the
    // next frame. Use the caller's explicit per-field key instead of hashing
    // the visible/hidden InputText label, so the two autocomplete widgets and
    // every advanced filter share exactly the same completion path.
    auto &pending = DemoLibraryPendingAutocompleteCompletions();
    const auto found = pending.find(fieldKey ? fieldKey : "");
    if (found != pending.end())
    {
        if (buffer && bufferSize > 0)
        {
            std::snprintf(buffer, bufferSize, "%s", found->second.c_str());
            completionApplied = true;
        }
        pending.erase(found);
    }
    return changed || completionApplied;
}

bool DemoLibraryEventAutocomplete(const char *label, char *buffer, std::size_t bufferSize,
    const std::vector<advancedfx::DemoTimeline::EventTypeInfo> &catalog, const char *popupId)
{
    bool completionApplied = false;
    const bool changed = DemoLibraryAutocompleteInputText(label, buffer, bufferSize, popupId, completionApplied);
    const bool inputActive = ImGui::IsItemActive();
    const bool inputHovered = ImGui::IsItemHovered();

    ImGuiStorage *storage = ImGui::GetStateStorage();
    const ImGuiID openId = ImGui::GetID(popupId);
    bool open = storage->GetBool(openId, false);
    if (changed || inputActive) open = true;

    bool selected = false;
    bool listHovered = false;
    if (open)
    {
        const auto needle = DemoLibraryLower(buffer);
        std::vector<const advancedfx::DemoTimeline::EventTypeInfo *> matches;
        matches.reserve(catalog.size());
        for (const auto &item : catalog)
        {
            if (item.Count == 0) continue;
            const std::string displayName = DemoLibraryEventDisplayName(item.Name);
            if (needle.empty() || DemoLibraryLower(item.Name).find(needle) != std::string::npos ||
                DemoLibraryLower(displayName).find(needle) != std::string::npos)
                matches.push_back(&item);
        }
        if (needle.empty())
            std::stable_sort(matches.begin(), matches.end(), [](const auto *a, const auto *b) {
                return a->Count > b->Count;
            });

        const std::size_t visibleRows = (std::min)(matches.size(), std::size_t(9));
        const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
        const float listHeight = (std::min)(220.0f,
            rowHeight * static_cast<float>((std::max)(std::size_t(1), visibleRows)) +
            ImGui::GetStyle().WindowPadding.y * 2.0f + 4.0f);

        ImGui::PushID(popupId);
        if (ImGui::BeginChild("suggestions", ImVec2(0.0f, listHeight), true, ImGuiWindowFlags_NoSavedSettings))
        {
            if (matches.empty())
                TextSecondary("No matching indexed event types.");
            for (const auto *match : matches)
            {
                const std::string choice = DemoLibraryEventDisplayName(match->Name) + "  [" + match->Name + "]  [" +
                    DemoLibraryCategoryName(match->Kind) + "]  (" + std::to_string(match->Count) + ")";
                ImGui::PushID(match->Name.c_str());
                // Select on mouse-down so focus loss cannot dismiss the row first.
                // The shared helper commits the value after InputText finishes
                // its focus-loss update on the following frame.
                if (ImGui::Selectable(choice.c_str(), false, ImGuiSelectableFlags_SelectOnClick))
                {
                    DemoLibraryQueueAutocompleteCompletion(popupId, buffer, bufferSize, match->Name);
                    selected = true;
                }
                ImGui::PopID();
            }
            listHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        }
        ImGui::EndChild();
        ImGui::PopID();

        if (selected || completionApplied || (!inputActive && !inputHovered && !listHovered))
            open = false;
    }
    storage->SetBool(openId, open);
    return changed || selected || completionApplied;
}

static std::string DemoLibraryWeaponSuggestionLabel(const std::string &value)
{
    if (!value.empty() && value[0] == '#') return "Identifier " + value;
    static const std::pair<const char *, const char *> friendlyNames[] = {
        {"tf_weapon_rocketlauncher", "Rocket Launcher"},
        {"tf_weapon_rocketlauncher_directhit", "Direct Hit"},
        {"tf_weapon_grenadelauncher", "Grenade Launcher"},
        {"tf_weapon_pipebomblauncher", "Stickybomb Launcher"},
        {"tf_weapon_compound_bow", "Huntsman"},
        {"tf_weapon_crossbow", "Crusader's Crossbow"},
        {"tf_weapon_syringegun_medic", "Syringe Gun"},
        {"tf_weapon_medigun", "Medigun"},
        {"tf_weapon_sniperrifle", "Sniper Rifle"},
        {"tf_weapon_minigun", "Minigun"},
        {"tf_weapon_flamethrower", "Flamethrower"},
        {"tf_weapon_scattergun", "Scattergun"},
        {"tf_weapon_shotgun", "Shotgun"},
        {"tf_weapon_pistol", "Pistol"},
        {"tf_weapon_wrench", "Wrench"},
        {"tf_weapon_knife", "Knife"},
        {"tf_weapon_bat", "Bat"},
        {"tf_weapon_fireaxe", "Fire Axe"},
        {"tf_weapon_bottle", "Bottle"},
        {"tf_weapon_sapper", "Sapper"},
        {"tf_weapon_invis", "Invisibility Watch"},
        {"tf_weapon_jar", "Jarate"},
        {"tf_weapon_fists", "Fists"},
        {"tf_weapon_shovel", "Shovel"},
        {"tf_weapon_bonesaw", "Bonesaw"}
    };
    for (const auto &item : friendlyNames)
        if (value == item.first) return item.second;
    std::string label = value;
    const std::string sourcePrefix = "tf_weapon_";
    if (label.compare(0, sourcePrefix.size(), sourcePrefix) == 0)
        label.erase(0, sourcePrefix.size());
    std::replace(label.begin(), label.end(), '_', ' ');
    for (std::size_t i = 0; i < label.size(); ++i)
    {
        if (i == 0 || label[i - 1] == ' ')
            if (label[i] >= 'a' && label[i] <= 'z')
                label[i] = char(label[i] - 'a' + 'A');
    }
    return label;
}

bool DemoLibraryStringAutocomplete(const char *label, char *buffer, std::size_t bufferSize,
    const std::vector<std::string> &catalog, const char *popupId, bool weaponSuggestions)
{
    bool completionApplied = false;
    const bool changed = DemoLibraryAutocompleteInputText(label, buffer, bufferSize, popupId, completionApplied);
    const bool inputActive = ImGui::IsItemActive();
    const bool inputHovered = ImGui::IsItemHovered();
    ImGuiStorage *storage = ImGui::GetStateStorage();
    const ImGuiID openId = ImGui::GetID(popupId);
    bool open = storage->GetBool(openId, false);
    // Show the full indexed catalog when an empty field is focused. This is
    // important for discoverability: users should not need to guess a value
    // before they can see what the library actually contains.
    if (inputActive || changed) open = true;

    bool selected = false;
    bool listHovered = false;
    if (open)
    {
        const std::string needle = DemoLibraryLower(buffer);
        auto compact = [](std::string value) {
            value = DemoLibraryLower(std::move(value));
            value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) {
                return c == ' ' || c == '_' || c == '-' || c == '\t';
            }), value.end());
            return value;
        };
        // Numeric IDs are retained for exact searches, but are deliberately
        // hidden from the normal weapon list. Typing '#' opts into that catalog.
        const bool showNumericWeaponIds = weaponSuggestions && needle.find('#') != std::string::npos;
        std::string matchNeedle = needle;
        if (weaponSuggestions && showNumericWeaponIds)
        {
            const auto marker = matchNeedle.find('#');
            matchNeedle = matchNeedle.substr(marker);
        }
        const std::string compactNeedle = compact(matchNeedle);
        std::vector<const std::string *> matches;
        matches.reserve(catalog.size());
        for (const auto &value : catalog)
        {
            const bool numericWeaponId = !value.empty() && value[0] == '#';
            if (weaponSuggestions && numericWeaponId && !showNumericWeaponIds)
                continue;
            const std::string lowered = DemoLibraryLower(value);
            if (matchNeedle.empty() || lowered.find(matchNeedle) != std::string::npos ||
                compact(lowered).find(compactNeedle) != std::string::npos)
                matches.push_back(&value);
        }
        const std::size_t visibleRows = (std::min)(matches.size(), std::size_t(9));
        const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
        const float listHeight = (std::min)(220.0f,
            rowHeight * static_cast<float>((std::max)(std::size_t(1), visibleRows)) +
            ImGui::GetStyle().WindowPadding.y * 2.0f + 4.0f);
        ImGui::PushID(popupId);
        if (ImGui::BeginChild("suggestions", ImVec2(0.0f, listHeight), true, ImGuiWindowFlags_NoSavedSettings))
        {
            if (matches.empty()) TextSecondary("No matching values in the indexed demos.");
            for (const auto *match : matches)
            {
                const std::string labelText = weaponSuggestions
                    ? DemoLibraryWeaponSuggestionLabel(*match) : *match;
                ImGui::PushID(match->c_str());
                if (ImGui::Selectable(labelText.c_str(), false, ImGuiSelectableFlags_SelectOnClick))
                {
                    DemoLibraryQueueAutocompleteCompletion(popupId, buffer, bufferSize, *match);
                    selected = true;
                }
                ImGui::PopID();
            }
            listHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        }
        ImGui::EndChild();
        ImGui::PopID();
        if (selected || completionApplied || (!inputActive && !inputHovered && !listHovered)) open = false;
    }
    storage->SetBool(openId, open);
    return changed || selected || completionApplied;
}

static advancedfx::DemoLibrary::SearchFilters BuildDemoLibrarySearchFilters()
{
    auto &ui = g_DemoLibraryUi;
    advancedfx::DemoLibrary::SearchFilters filters;
    filters.Text = ui.Query;
    filters.Demo = ui.DemoFilter;
    filters.SourceRoot = ui.SearchSourceRoot;
    filters.Map = ui.MapFilter;
    filters.Event = ui.EventFilter;
    filters.Player = ui.PlayerFilter;
    filters.Weapon = ui.WeaponFilter;
    filters.AttackerClass = g_DemoClassValues[ui.AttackerClassFilter];
    filters.VictimClass = g_DemoClassValues[ui.VictimClassFilter];
    filters.AssisterClass = g_DemoClassValues[ui.AssisterClassFilter];
    filters.AttackerTeam = g_DemoTeamValues[ui.AttackerTeamFilter];
    filters.VictimTeam = g_DemoTeamValues[ui.VictimTeamFilter];
    filters.AssisterTeam = g_DemoTeamValues[ui.AssisterTeamFilter];
    filters.SpecialKill = g_DemoSpecialKillValues[ui.SpecialKillFilter];
    filters.DeathType = g_DemoDeathCauseValues[ui.DeathCauseFilter];
    filters.DeathCritical = g_DemoDeathCriticalValues[ui.DeathCriticalFilter];
    filters.Condition = ui.ConditionFilter;
    filters.MedigunType = g_DemoMedigunTypeValues[ui.MedigunTypeFilter];
    filters.AirshotsOnly = ui.AirshotsOnly;
    filters.Moment = g_DemoMomentValues[ui.MomentFilter];
    filters.PlayerClass = g_DemoClassValues[ui.PlayerClassFilter];
    filters.PlayerTeam = g_DemoTeamValues[ui.PlayerTeamFilter];
    filters.Attacker = ui.AttackerNameFilter;
    filters.Victim = ui.VictimNameFilter;
    filters.Assister = ui.AssisterNameFilter;
    for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount; ++i) filters.Categories[i] = ui.Categories[i];
    filters.RecorderDeathsOnly = ui.RecorderDeathsOnly;
    filters.MinTick = ui.MinTick;
    filters.MaxTick = ui.MaxTick;
    return filters;
}

static bool DemoLibrarySameSearchFilters(const advancedfx::DemoLibrary::SearchFilters &a,
    const advancedfx::DemoLibrary::SearchFilters &b)
{
    if (a.Text != b.Text || a.Demo != b.Demo || a.SourceRoot != b.SourceRoot ||
        a.Map != b.Map || a.Event != b.Event ||
        a.Player != b.Player || a.Weapon != b.Weapon || a.AttackerClass != b.AttackerClass ||
        a.VictimClass != b.VictimClass || a.AssisterClass != b.AssisterClass ||
        a.AttackerTeam != b.AttackerTeam || a.VictimTeam != b.VictimTeam ||
        a.AssisterTeam != b.AssisterTeam || a.SpecialKill != b.SpecialKill || a.DeathType != b.DeathType ||
        a.DeathCritical != b.DeathCritical || a.Condition != b.Condition || a.MedigunType != b.MedigunType ||
        a.AirshotsOnly != b.AirshotsOnly || a.Moment != b.Moment ||
        a.PlayerClass != b.PlayerClass || a.PlayerTeam != b.PlayerTeam ||
        a.Attacker != b.Attacker || a.Victim != b.Victim || a.Assister != b.Assister ||
        a.RecorderDeathsOnly != b.RecorderDeathsOnly || a.MinTick != b.MinTick || a.MaxTick != b.MaxTick)
        return false;
    for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount; ++i) if (a.Categories[i] != b.Categories[i]) return false;
    return true;
}

static bool DemoLibraryHasSearchCriteria()
{
    const auto &ui = g_DemoLibraryUi;
    if (ui.Query[0] || ui.DemoFilter[0] || !ui.SearchSourceRoot.empty() || ui.MapFilter[0] || ui.EventFilter[0] ||
        ui.PlayerFilter[0] || ui.WeaponFilter[0] || ui.ConditionFilter[0] || ui.AttackerNameFilter[0] ||
        ui.VictimNameFilter[0] || ui.AssisterNameFilter[0] || ui.RecorderDeathsOnly ||
        ui.MinTick >= 0 || ui.MaxTick >= 0 || ui.AttackerClassFilter > 0 ||
        ui.VictimClassFilter > 0 || ui.AssisterClassFilter > 0 ||
        ui.AttackerTeamFilter > 0 || ui.VictimTeamFilter > 0 || ui.AssisterTeamFilter > 0 ||
        ui.SpecialKillFilter > 0 || ui.MomentFilter > 0 || ui.DeathCauseFilter > 0 ||
        ui.DeathCriticalFilter > 0 || ui.MedigunTypeFilter > 0 || ui.AirshotsOnly ||
        ui.PlayerClassFilter > 0 || ui.PlayerTeamFilter > 0)
        return true;
    for (bool enabled : ui.Categories)
        if (!enabled)
            return true;
    return false;
}

advancedfx::DemoLibrary::Library &GetDemoLibrary()
{
    return g_DemoLibrary;
}

static std::string DemoLibrarySourceFolderLabel(const std::filesystem::path &folder)
{
    std::vector<std::string> components;
    auto current = folder;
    for (int i = 0; i < 3 && !current.empty(); ++i)
    {
        const auto component = current.filename().u8string();
        if (!component.empty()) components.push_back(component);
        const auto parent = current.parent_path();
        if (parent == current) break;
        current = parent;
    }
    std::string result;
    for (auto it = components.rbegin(); it != components.rend(); ++it)
    {
        if (!result.empty()) result += " / ";
        result += *it;
    }
    return result.empty() ? folder.u8string() : result;
}

static std::string DemoLibraryUniqueSourceFolderLabel(
    const std::filesystem::path &folder, const std::vector<std::filesystem::path> &roots)
{
    auto label = DemoLibrarySourceFolderLabel(folder);
    for (const auto &otherRoot : roots)
        if (otherRoot != folder && DemoLibrarySourceFolderLabel(otherRoot) == label)
            return folder.u8string();
    return label;
}

static DemoBookmarkScanResult BuildDemoBookmarkList(
    const std::vector<std::filesystem::path> &roots,
    const std::shared_ptr<std::atomic_bool> &cancel,
    std::uint64_t requestGeneration,
    bool includeJsonOnly)
{
    DemoBookmarkScanResult result;
    result.RequestGeneration = requestGeneration;
    result.IncludesJsonOnly = includeJsonOnly;
    std::size_t folderErrors = 0;
    auto append = [&](const std::filesystem::path &root,
                      std::vector<advancedfx::DemoBookmarks::FolderBookmark> &bookmarks) {
        for (auto &bookmark : bookmarks)
        {
            DemoBookmarkListEntry item;
            item.DemoFile = std::move(bookmark.DemoFile);
            item.SourceRoot = root;
            item.Label = std::move(bookmark.Label);
            item.RecordedAt = std::move(bookmark.RecordedAt);
            item.Tick = bookmark.Tick;
            item.MasterLineIndex = bookmark.MasterLineIndex;
            item.JsonEventIndex = bookmark.JsonEventIndex;
            item.SearchKey = DemoBookmarkListSearchKey(item);
            result.Results.emplace_back(std::move(item));
        }
    };

    for (const auto &root : roots)
    {
        if (cancel && cancel->load())
        {
            result.Status = "Bookmark scan cancellation requested.";
            return result;
        }
        const auto start = std::chrono::steady_clock::now();
        DemoBookmarkRootScanTiming timing;
        timing.Root = root;
        const auto resultCountBeforeRoot = result.Results.size();
        std::vector<advancedfx::DemoBookmarks::FolderBookmark> folderBookmarks;
        std::string error;
        if (!advancedfx::DemoBookmarks::ListFolderBookmarks(root, folderBookmarks, &error))
        {
            ++folderErrors;
            timing.Error = error;
            if (result.Status.empty()) result.Status = error;
        }
        else
        {
            append(root, folderBookmarks);
            if (includeJsonOnly)
            {
                std::vector<advancedfx::DemoBookmarks::FolderBookmark> jsonOnlyBookmarks;
                std::string recoveryError;
                if (advancedfx::DemoBookmarks::ListFolderJsonOnlyBookmarks(root, jsonOnlyBookmarks, &recoveryError))
                {
                    result.JsonOnlyBookmarkCount += jsonOnlyBookmarks.size();
                    append(root, jsonOnlyBookmarks);
                }
                else
                {
                    ++folderErrors;
                    timing.Error = recoveryError;
                    if (result.Status.empty()) result.Status = recoveryError;
                }
            }
        }
        timing.ElapsedMilliseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count());
        timing.BookmarkCount = result.Results.size() - resultCountBeforeRoot;
        result.RootTimings.emplace_back(std::move(timing));
    }

    // Group folders and preserve each _events.txt file's exact line order.
    // Explicit JSON-only rows follow master rows within their folder.
    std::stable_sort(result.Results.begin(), result.Results.end(), DemoBookmarkListEntryLess);
    std::string status = std::to_string(result.Results.size()) + " bookmarks loaded from " +
        std::to_string(roots.size()) + " source folder(s).";
    if (includeJsonOnly)
        status += " JSON-only recovery found " + std::to_string(result.JsonOnlyBookmarkCount) +
            " additional bookmark(s).";
    if (folderErrors)
        status += " " + std::to_string(folderErrors) + " folder scan(s) reported errors.";
    result.Status = status;
    result.Completed = !(cancel && cancel->load());
    return result;
}

static void StartDemoBookmarkListRefresh(DemoLibraryUiState &ui,
    const std::vector<std::filesystem::path> &roots)
{
    if (ui.BookmarkWorker.valid())
        return;
    // Cache all configured roots; source-folder selection is a view filter.
    const std::vector<std::filesystem::path> scanRoots = roots;
    const bool includeJsonOnly = ui.BookmarkScanIncludesJsonOnly;

    auto cancel = std::make_shared<std::atomic_bool>(false);
    ui.BookmarkCancel = cancel;
    ui.BookmarkRetryBlocked = false;
    ui.BookmarkRunningGeneration = ui.BookmarkRequestGeneration;
    const auto requestGeneration = ui.BookmarkRunningGeneration;
    ui.BookmarkListStatus = includeJsonOnly
        ? "Scanning per-demo JSON files for recovery entries..."
        : "Reading folder-wide _events.txt files...";
    try
    {
        ui.BookmarkWorker = std::async(std::launch::async,
            [scanRoots, cancel, requestGeneration, includeJsonOnly]() {
#if defined(_WIN32)
                // Bookmark reconciliation is disk/CPU intensive on large folders.
                // Keep it in background scheduling mode so it yields to Source's
                // frame, audio and rendering threads in this same process.
                const bool backgroundMode =
                    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN) != 0;
                struct BackgroundModeGuard
                {
                    bool Enabled;
                    ~BackgroundModeGuard()
                    {
                        if (Enabled)
                            SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
                    }
                } backgroundModeGuard{backgroundMode};
#endif
                return BuildDemoBookmarkList(scanRoots, cancel, requestGeneration, includeJsonOnly);
            });
    }
    catch (const std::exception &error)
    {
        ui.BookmarkCancel.reset();
        ui.BookmarkRetryBlocked = true;
        ui.BookmarkListStatus = std::string("Could not start the bookmark scan: ") + error.what();
    }
    catch (...)
    {
        ui.BookmarkCancel.reset();
        ui.BookmarkRetryBlocked = true;
        ui.BookmarkListStatus = "Could not start the bookmark scan.";
    }
}

static void RequestDemoBookmarkListRefresh(DemoLibraryUiState &ui, bool includeJsonOnly = false)
{
    ++ui.BookmarkRequestGeneration;
    ui.BookmarkScanIncludesJsonOnly = includeJsonOnly;
    ui.BookmarkListDirty = true;
    ui.BookmarkRetryBlocked = false;
    if (ui.BookmarkCancel)
        ui.BookmarkCancel->store(true);
}

static void PollDemoBookmarkListRefresh(DemoLibraryUiState &ui,
    const std::vector<std::filesystem::path> &roots)
{
    if (ui.BookmarkWorker.valid() &&
        ui.BookmarkWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        DemoBookmarkScanResult result;
        try { result = ui.BookmarkWorker.get(); }
        catch (const std::exception &error)
        {
            ui.BookmarkListStatus = std::string("Bookmark scan failed: ") + error.what();
            ui.BookmarkListDirty = false;
            ui.BookmarkRetryBlocked = true;
        }
        catch (...)
        {
            ui.BookmarkListStatus = "Bookmark scan failed unexpectedly.";
            ui.BookmarkListDirty = false;
            ui.BookmarkRetryBlocked = true;
        }
        const bool cancelled = ui.BookmarkCancel && ui.BookmarkCancel->load();
        ui.BookmarkCancel.reset();
        if (result.Completed && !cancelled && result.RequestGeneration == ui.BookmarkRequestGeneration)
        {
            ui.BookmarkResults = std::move(result.Results);
            ui.BookmarkRootTimings = std::move(result.RootTimings);
            ui.BookmarkListStatus = std::move(result.Status);
            ui.BookmarkJsonOnlyRecoveryLoaded = result.IncludesJsonOnly;
            ui.BookmarkJsonOnlyRecoveryCount = result.JsonOnlyBookmarkCount;
            ui.SelectedBookmarkResult = -1;
            for (std::size_t i = 0; i < ui.BookmarkResults.size(); ++i)
                if (DemoBookmarkResultMatchesSelection(ui.BookmarkResults[i], ui))
                {
                    ui.SelectedBookmarkResult = static_cast<int>(i);
                    break;
                }
            ui.BookmarkListLoaded = true;
            ui.BookmarkListDirty = false;
            ++ui.BookmarkResultsGeneration;
            ui.BookmarkFilterGeneration = 0;
        }
    }
    if (ui.BookmarkListDirty && !ui.BookmarkWorker.valid() && !ui.BookmarkRetryBlocked)
        StartDemoBookmarkListRefresh(ui, roots);
}

static bool PollDemoLibrarySearchCatalog(DemoLibraryUiState &ui,
    advancedfx::DemoLibrary::Library &library, const std::filesystem::path &scope)
{
    const auto generation = library.CatalogGeneration();
    if (ui.SearchCatalogPendingScope != scope || ui.SearchCatalogPendingVersion != generation)
    {
        ++ui.SearchCatalogRequestGeneration;
        ui.SearchCatalogPendingScope = scope;
        ui.SearchCatalogPendingVersion = generation;
        ui.SearchCatalogReadyGeneration = 0;
        ui.SearchCatalogReadyVersion = 0;
        ui.SearchCatalogReadyScope.clear();
        ui.SearchEventCatalog.clear();
        ui.SearchAutocompleteCatalog = {};
        ui.SearchSuggestionValues.clear();
        ui.SearchCatalogStatus = "Loading event types and search suggestions...";
    }

    if (ui.SearchCatalogWorker.valid() &&
        ui.SearchCatalogWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        DemoLibrarySearchCatalogResult result;
        try { result = ui.SearchCatalogWorker.get(); }
        catch (const std::exception &error) { ui.SearchCatalogStatus = std::string("Search catalogue failed: ") + error.what(); }
        catch (...) { ui.SearchCatalogStatus = "Search catalogue failed unexpectedly."; }
        if (result.Error.empty() &&
            result.RequestGeneration == ui.SearchCatalogRequestGeneration &&
            result.Scope == ui.SearchCatalogPendingScope &&
            result.CatalogGeneration == ui.SearchCatalogPendingVersion &&
            result.CatalogGeneration == library.CatalogGeneration())
        {
            ui.SearchEventCatalog = std::move(result.Events);
            ui.SearchEventCatalog.erase(std::remove_if(ui.SearchEventCatalog.begin(), ui.SearchEventCatalog.end(),
                [](const auto &item) { return item.Count == 0; }), ui.SearchEventCatalog.end());
            ui.SearchAutocompleteCatalog = std::move(result.Suggestions);
            ui.SearchSuggestionValues.clear();
            ui.SearchSuggestionValues.reserve(ui.SearchEventCatalog.size() +
                ui.SearchAutocompleteCatalog.Players.size() + ui.SearchAutocompleteCatalog.Weapons.size() +
                ui.SearchAutocompleteCatalog.Conditions.size() + ui.SearchAutocompleteCatalog.Maps.size() +
                ui.SearchAutocompleteCatalog.Demos.size());
            for (const auto &item : ui.SearchEventCatalog) ui.SearchSuggestionValues.push_back(item.Name);
            ui.SearchSuggestionValues.insert(ui.SearchSuggestionValues.end(), ui.SearchAutocompleteCatalog.Players.begin(), ui.SearchAutocompleteCatalog.Players.end());
            ui.SearchSuggestionValues.insert(ui.SearchSuggestionValues.end(), ui.SearchAutocompleteCatalog.Weapons.begin(), ui.SearchAutocompleteCatalog.Weapons.end());
            ui.SearchSuggestionValues.insert(ui.SearchSuggestionValues.end(), ui.SearchAutocompleteCatalog.Conditions.begin(), ui.SearchAutocompleteCatalog.Conditions.end());
            ui.SearchSuggestionValues.insert(ui.SearchSuggestionValues.end(), ui.SearchAutocompleteCatalog.Maps.begin(), ui.SearchAutocompleteCatalog.Maps.end());
            ui.SearchSuggestionValues.insert(ui.SearchSuggestionValues.end(), ui.SearchAutocompleteCatalog.Demos.begin(), ui.SearchAutocompleteCatalog.Demos.end());
            ui.SearchCatalogReadyScope = result.Scope;
            ui.SearchCatalogReadyVersion = result.CatalogGeneration;
            ui.SearchCatalogReadyGeneration = result.RequestGeneration;
            ui.SearchCatalogStatus.clear();
        }
        else if (!result.Error.empty() && result.RequestGeneration == ui.SearchCatalogRequestGeneration)
        {
            ui.SearchCatalogStatus = result.Error;
            ui.SearchCatalogReadyScope = result.Scope;
            ui.SearchCatalogReadyVersion = result.CatalogGeneration;
            ui.SearchCatalogReadyGeneration = result.RequestGeneration;
        }
    }

    if (!ui.SearchCatalogWorker.valid() &&
        (ui.SearchCatalogReadyGeneration != ui.SearchCatalogRequestGeneration ||
         ui.SearchCatalogReadyScope != ui.SearchCatalogPendingScope ||
         ui.SearchCatalogReadyVersion != ui.SearchCatalogPendingVersion))
    {
        const auto request = ui.SearchCatalogRequestGeneration;
        const auto requestedScope = ui.SearchCatalogPendingScope;
        const auto requestedVersion = ui.SearchCatalogPendingVersion;
        ui.SearchCatalogStatus = "Loading event types and search suggestions...";
        try
        {
            ui.SearchCatalogWorker = std::async(std::launch::async,
                [&library, request, requestedScope, requestedVersion]() {
                    DemoLibrarySearchCatalogResult result;
                    result.Scope = requestedScope;
                    result.RequestGeneration = request;
                    result.CatalogGeneration = requestedVersion;
                    try
                    {
                        result.Events = library.EventCatalog(requestedScope);
                        result.Suggestions = library.AutocompleteCatalog(requestedScope);
                    }
                    catch (const std::exception &error)
                    {
                        result.Error = std::string("Search catalogue failed: ") + error.what();
                    }
                    catch (...)
                    {
                        result.Error = "Search catalogue failed unexpectedly.";
                    }
                    return result;
                });
        }
        catch (const std::exception &error)
        {
            ui.SearchCatalogStatus = std::string("Could not start search catalogue loading: ") + error.what();
            ui.SearchCatalogReadyScope = requestedScope;
            ui.SearchCatalogReadyVersion = requestedVersion;
            ui.SearchCatalogReadyGeneration = request;
        }
        catch (...)
        {
            ui.SearchCatalogStatus = "Could not start search catalogue loading.";
            ui.SearchCatalogReadyScope = requestedScope;
            ui.SearchCatalogReadyVersion = requestedVersion;
            ui.SearchCatalogReadyGeneration = request;
        }
    }
    return ui.SearchCatalogReadyGeneration == ui.SearchCatalogRequestGeneration &&
        ui.SearchCatalogReadyScope == scope &&
        ui.SearchCatalogReadyVersion == generation;
}

static bool PollDemoLibraryDiagnostics(DemoLibraryUiState &ui,
    advancedfx::DemoLibrary::Library &library)
{
    const auto generation = library.CatalogGeneration();
    if (ui.DiagnosticsPendingVersion != generation)
    {
        ++ui.DiagnosticsRequestGeneration;
        ui.DiagnosticsPendingVersion = generation;
        ui.DiagnosticsReadyGeneration = 0;
        ui.DiagnosticsReadyVersion = 0;
        ui.DiagnosticsSummary = {};
        ui.DiagnosticsEventCatalog.clear();
        ui.DiagnosticsStatus = "Loading network reconstruction diagnostics...";
    }
    if (ui.DiagnosticsWorker.valid() &&
        ui.DiagnosticsWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        DemoLibraryDiagnosticsResult result;
        try { result = ui.DiagnosticsWorker.get(); }
        catch (const std::exception &error) { ui.DiagnosticsStatus = std::string("Diagnostics failed: ") + error.what(); }
        catch (...) { ui.DiagnosticsStatus = "Diagnostics failed unexpectedly."; }
        if (result.Error.empty() &&
            result.RequestGeneration == ui.DiagnosticsRequestGeneration &&
            result.CatalogGeneration == ui.DiagnosticsPendingVersion &&
            result.CatalogGeneration == library.CatalogGeneration())
        {
            ui.DiagnosticsSummary = std::move(result.Summary);
            ui.DiagnosticsEventCatalog = std::move(result.Events);
            ui.DiagnosticsReadyGeneration = result.RequestGeneration;
            ui.DiagnosticsReadyVersion = result.CatalogGeneration;
            ui.DiagnosticsStatus.clear();
        }
        else if (!result.Error.empty() && result.RequestGeneration == ui.DiagnosticsRequestGeneration)
        {
            ui.DiagnosticsStatus = result.Error;
            ui.DiagnosticsReadyVersion = result.CatalogGeneration;
            ui.DiagnosticsReadyGeneration = result.RequestGeneration;
        }
    }
    if (!ui.DiagnosticsWorker.valid() &&
        (ui.DiagnosticsReadyGeneration != ui.DiagnosticsRequestGeneration ||
         ui.DiagnosticsReadyVersion != ui.DiagnosticsPendingVersion))
    {
        const auto request = ui.DiagnosticsRequestGeneration;
        const auto requestedVersion = ui.DiagnosticsPendingVersion;
        ui.DiagnosticsStatus = "Loading network reconstruction diagnostics...";
        try
        {
            ui.DiagnosticsWorker = std::async(std::launch::async, [&library, request, requestedVersion]() {
                DemoLibraryDiagnosticsResult result;
                result.RequestGeneration = request;
                result.CatalogGeneration = requestedVersion;
                try
                {
                    result.Summary = library.NetworkDiagnostics();
                    result.Events = library.EventCatalog();
                }
                catch (const std::exception &error)
                {
                    result.Error = std::string("Diagnostics failed: ") + error.what();
                }
                catch (...)
                {
                    result.Error = "Diagnostics failed unexpectedly.";
                }
                return result;
            });
        }
        catch (const std::exception &error)
        {
            ui.DiagnosticsStatus = std::string("Could not start diagnostics loading: ") + error.what();
            ui.DiagnosticsReadyVersion = requestedVersion;
            ui.DiagnosticsReadyGeneration = request;
        }
        catch (...)
        {
            ui.DiagnosticsStatus = "Could not start diagnostics loading.";
            ui.DiagnosticsReadyVersion = requestedVersion;
            ui.DiagnosticsReadyGeneration = request;
        }
    }
    return ui.DiagnosticsReadyGeneration == ui.DiagnosticsRequestGeneration &&
        ui.DiagnosticsReadyVersion == generation;
}

static std::string DemoBookmarkSearchLower(std::string value)
{
    for (auto &c : value)
        if ('A' <= c && c <= 'Z') c = char(c - 'A' + 'a');
    return value;
}

void EnsureDemoLibrary()
{
    static bool initialized = false;
    if (initialized)
        return;
    std::filesystem::path root;
    const wchar_t *appData = GetHlaeRoamingAppDataFolderW();
    if (appData && *appData)
        root = std::filesystem::path(appData);
    else
        root = std::filesystem::path(GetHlaeFolderW());
    GetDemoLibrary().Initialize(root / L"DemoLibrary");
    initialized = true;
}

void PollDemoLibrary()
{
    EnsureDemoLibrary();
    auto &library = GetDemoLibrary();
    library.Poll();

    // Start the first catalogue scan as soon as the overlay frame loop is
    // available. This intentionally does not depend on Studio being open or
    // the game having entered a map.
    static bool initialScanStarted = false;
    if (!initialScanStarted && !library.IsBusy())
        initialScanStarted = library.StartRefresh() || !library.RefreshError().empty();
}

void PollDemoLibraryPendingSeek(const DemoLibraryOverlayContext &context)
{
    auto &ui = g_DemoLibraryUi;
    if (!ui.PendingSeek)
        return;
    if (ui.PendingSeekWaitFrames > 0)
    {
        --ui.PendingSeekWaitFrames;
        return;
    }
    auto &timeline = context.Sequencer;
    if (ui.PendingSeekRequiresIndex && timeline.Worker.valid())
        return;
    if (timeline.PlaybackFile.empty())
        return;
    std::error_code error;
    const auto playback = std::filesystem::weakly_canonical(timeline.PlaybackFile, error);
    if (error || playback != ui.PendingFile)
        return;

    if (ui.PendingSeekRequiresIndex)
    {
        if (timeline.Index.File.empty())
            return;
        const auto indexed = std::filesystem::weakly_canonical(timeline.Index.File, error);
        if (error || indexed != ui.PendingFile)
            return;
        if (!timeline.Index.Error.empty())
        {
            ui.SearchStatus = "The demo opened, but its event index failed: " + timeline.Index.Error;
            ui.PendingSeek = false;
            ui.PendingSeekWaitFrames = 0;
            return;
        }
    }
    else if (!context.IsPlayingDemo || !context.IsPlayingDemo())
        return;

    if (ui.PendingSeekRequiresIndex ? TimelineMatchesDemo(context) :
        (context.IsPlayingDemo && context.IsPlayingDemo()))
    {
        const int targetTick = ui.PendingSeekLeadIn
            ? (std::max)(0, ui.PendingTick - (std::max)(0, timeline.EventLeadTicks))
            : (std::max)(0, ui.PendingTick);
        // A freshly issued playdemo can make the timeline appear ready a frame
        // before the engine's seek controller accepts seeks. Retry on rejection.
        if (!context.TryGoToDemoTick(targetTick))
        {
            ui.SearchStatus = "Demo loaded; waiting for the seek controller to become ready...";
            return;
        }
        context.ExecuteClientCommand("demo_resume");
        ui.SearchStatus = ui.PendingSeekRequiresIndex
            ? "Opened demo, sought to the selected event, and resumed playback."
            : "Opened demo, sought to the selected bookmark, and resumed playback.";
        ui.PendingSeek = false;
        ui.PendingSeekWaitFrames = 0;
    }
}

static void ActivateDemoSearchResult(const DemoLibraryOverlayContext &context, bool seek)
{
    auto &ui = g_DemoLibraryUi;
    if (ui.SelectedResult < 0 || std::size_t(ui.SelectedResult) >= ui.Results.size())
        return;
    const auto &result = ui.Results[std::size_t(ui.SelectedResult)];
    auto &timeline = context.Sequencer;
    const auto file = result.File;
    std::filesystem::path canonicalFile;
    try
    {
        canonicalFile = std::filesystem::weakly_canonical(file);
        if (std::filesystem::file_size(canonicalFile) != result.SourceSize ||
            static_cast<std::int64_t>(std::filesystem::last_write_time(canonicalFile).time_since_epoch().count()) !=
                result.SourceModified)
        {
            ui.SearchStatus = "The source demo changed after this result was found. Refresh and re-index the library.";
            return;
        }
    }
    catch (const std::exception &e)
    {
        ui.SearchStatus = std::string("Cannot verify the selected demo: ") + e.what();
        return;
    }

    if (seek && ui.PendingSeek && ui.PendingFile == canonicalFile)
    {
        ui.PendingTick = result.EventTick();
        ui.PendingSeekLeadIn = true;
        ui.PendingSeekRequiresIndex = true;
        ui.PendingSeekWaitFrames = 0;
        if (!timeline.AutoIndex)
        {
            bool activeIndexMatches = false;
            if (!timeline.Index.File.empty())
            {
                std::error_code indexCheckError;
                const auto activeIndex = std::filesystem::weakly_canonical(timeline.Index.File, indexCheckError);
                activeIndexMatches = !indexCheckError && activeIndex == canonicalFile;
            }
            if (!activeIndexMatches) StartTimelineIndex(file);
        }
        ui.SearchStatus = "Updated the pending seek target for the demo that is already opening.";
        return;
    }
    if (ui.PendingSeek)
    {
        ui.PendingSeek = false;
        ui.PendingSeekWaitFrames = 0;
    }

    std::error_code playbackError, indexError;
    const auto activePlayback = timeline.PlaybackFile.empty()
        ? std::filesystem::path()
        : std::filesystem::weakly_canonical(timeline.PlaybackFile, playbackError);
    const auto activeIndex = timeline.Index.File.empty()
        ? std::filesystem::path()
        : std::filesystem::weakly_canonical(timeline.Index.File, indexError);
    if (seek && !playbackError && !indexError && !timeline.PlaybackFile.empty() && !timeline.Index.File.empty() &&
        activePlayback == canonicalFile && activeIndex == canonicalFile &&
        TimelineMatchesDemo(context))
    {
        const int targetTick = (std::max)(0, result.EventTick() - (std::max)(0, timeline.EventLeadTicks));
        if (context.TryGoToDemoTick(targetTick))
        {
            ui.SearchStatus = "Sought to the selected event.";
            return;
        }
        // The demo is already active, but its seek controller can still be
        // temporarily unavailable (for example during a playback transition).
        ui.PendingSeek = true;
        ui.PendingFile = canonicalFile;
        ui.PendingTick = result.EventTick();
        ui.PendingSeekLeadIn = true;
        ui.PendingSeekRequiresIndex = true;
        ui.PendingSeekWaitFrames = 0;
        ui.SearchStatus = "Demo is active; waiting for the seek controller to become ready...";
        return;
    }

    const auto path = file.string();
    if (path.find_first_of("\"\r\n") != std::string::npos)
    {
        ui.SearchStatus = "The demo path contains characters that cannot be passed safely to playdemo.";
        return;
    }
    context.ExecuteClientCommand(("playdemo \"" + path + "\"").c_str());
    // Keep the sequencer's expected playback path in sync with the demo-picker
    // path so pending event seeks do not remain attached to the previous demo.
    NotifyDemoPlaybackFile(path.c_str());
    ui.PendingSeek = seek;
    ui.PendingFile = canonicalFile;
    ui.PendingTick = result.EventTick();
    ui.PendingSeekLeadIn = true;
    ui.PendingSeekRequiresIndex = true;
    ui.PendingSeekWaitFrames = seek ? 2 : 0;
    if (seek && !timeline.AutoIndex)
        StartTimelineIndex(file);
    ui.SearchStatus = seek ? "Waiting for the selected demo to load before seeking..." : "Requested demo playback.";
}

static void ActivateDemoBookmark(const DemoLibraryOverlayContext &context, const std::filesystem::path &file, int tick, bool withLeadIn = false)
{
    auto &ui = g_DemoLibraryUi;
    auto &timeline = context.Sequencer;
    std::error_code error;
    const auto canonicalFile = std::filesystem::weakly_canonical(file, error);
    if (error || !std::filesystem::is_regular_file(canonicalFile, error) || error)
    {
        ui.SearchStatus = "Cannot open the demo for this bookmark: " + file.u8string();
        return;
    }
    if (ui.PendingSeek && ui.PendingFile == canonicalFile)
    {
        ui.PendingTick = (std::max)(0, tick);
        ui.PendingSeekLeadIn = withLeadIn;
        ui.PendingSeekRequiresIndex = false;
        ui.PendingSeekWaitFrames = 0;
        ui.SearchStatus = "Updated the pending seek target to the selected bookmark.";
        return;
    }
    if (ui.PendingSeek)
    {
        ui.PendingSeek = false;
        ui.PendingSeekWaitFrames = 0;
    }

    std::error_code playbackError;
    const auto activePlayback = timeline.PlaybackFile.empty()
        ? std::filesystem::path()
        : std::filesystem::weakly_canonical(timeline.PlaybackFile, playbackError);
    if (!playbackError && !timeline.PlaybackFile.empty() && activePlayback == canonicalFile &&
        context.IsPlayingDemo && context.IsPlayingDemo())
    {
        const int targetTick = withLeadIn
            ? (std::max)(0, tick - (std::max)(0, timeline.EventLeadTicks))
            : (std::max)(0, tick);
        if (context.TryGoToDemoTick(targetTick))
        {
            ui.SearchStatus = withLeadIn
                ? "Sought to the selected bookmark with lead-in."
                : "Sought to the selected bookmark.";
            return;
        }
        ui.PendingSeek = true;
        ui.PendingFile = canonicalFile;
        ui.PendingTick = (std::max)(0, tick);
        ui.PendingSeekLeadIn = withLeadIn;
        ui.PendingSeekRequiresIndex = false;
        ui.PendingSeekWaitFrames = 0;
        ui.SearchStatus = "Demo is active; waiting for the seek controller to become ready...";
        return;
    }

    const auto path = file.string();
    if (path.find_first_of("\"\r\n") != std::string::npos)
    {
        ui.SearchStatus = "The demo path contains characters that cannot be passed safely to playdemo.";
        return;
    }
    context.ExecuteClientCommand(("playdemo \"" + path + "\"").c_str());
    NotifyDemoPlaybackFile(path.c_str());
    ui.PendingSeek = true;
    ui.PendingFile = canonicalFile;
    ui.PendingTick = (std::max)(0, tick);
    ui.PendingSeekLeadIn = withLeadIn;
    ui.PendingSeekRequiresIndex = false;
    ui.PendingSeekWaitFrames = 2;
    ui.SearchStatus = "Waiting for the selected demo to load before seeking to its bookmark...";
}

static bool IsDemoPlaybackActive(const DemoLibraryOverlayContext &context, const std::filesystem::path &file)
{
    auto &timeline = context.Sequencer;
    if (!context.IsPlayingDemo || !context.IsPlayingDemo() ||
        file.empty() || timeline.PlaybackFile.empty())
        return false;
    std::error_code error;
    const auto requested = std::filesystem::weakly_canonical(file, error);
    if (error) return false;
    const auto playback = std::filesystem::weakly_canonical(timeline.PlaybackFile, error);
    return !error && requested == playback;
}

bool DrawDemoLibraryPersistentTreeNode(const DemoLibraryOverlayContext &context, const char *label, bool &savedOpen,
                                               ImGuiTreeNodeFlags flags)
{
    ImGui::SetNextItemOpen(savedOpen, ImGuiCond_Always);
    const bool open = ImGui::TreeNodeEx(label, flags);
    if (ImGui::IsItemToggledOpen())
    {
        savedOpen = open;
        ImGui::MarkIniSettingsDirty();
        context.SaveOverlayPreferences();
    }
    return open;
}

void DrawDemoBookmarkEditor(const DemoLibraryOverlayContext &context, const std::filesystem::path &file, const char *header,
                                   int suggestedTick, bool canSeekActiveDemo, bool libraryMode)
{
    if (file.empty()) return;
    const auto key = DemoBookmarkEditorKey(file);
    auto &editor = GetDemoBookmarkEditor(file);
    ImGui::PushID(key.c_str());
    auto bookmarkEditorOpenIt = context.OverlayPaths.demoLibrary.BookmarkEditorOpen.find(key);
    if (bookmarkEditorOpenIt == context.OverlayPaths.demoLibrary.BookmarkEditorOpen.end())
        bookmarkEditorOpenIt = context.OverlayPaths.demoLibrary.BookmarkEditorOpen.emplace(key, true).first;
    bool &bookmarkEditorOpen = bookmarkEditorOpenIt->second;
    ImGui::SetNextItemOpen(bookmarkEditorOpen, ImGuiCond_Always);
    const bool editorOpen = ImGui::CollapsingHeader(header);
    if (ImGui::IsItemToggledOpen())
    {
        bookmarkEditorOpen = editorOpen;
        ImGui::MarkIniSettingsDirty();
        context.SaveOverlayPreferences();
    }
    if (editorOpen)
    {
        if (!editor.Document.Loaded)
        {
            ImGui::TextWrapped("%s", editor.Status.empty() ? "Could not read TF2 bookmark files." : editor.Status.c_str());
            if (ImGui::Button("Retry reading bookmarks"))
                ReloadDemoBookmarkEditor(editor);
        }
        else
        {
            if (!editor.Document.Warning.empty())
                ImGui::TextWrapped("%s", editor.Document.Warning.c_str());
            if (!editor.AddInitialized)
            {
                editor.AddTick = (std::max)(0, suggestedTick);
                editor.AddInitialized = true;
            }
            if (ImGui::BeginChild("bookmark_list", ImVec2(0, 105), true))
            {
                if (editor.Document.Bookmarks.empty())
                    TextSecondary("No native bookmarks recorded for this demo.");
                else
                    for (std::size_t i = 0; i < editor.Document.Bookmarks.size(); ++i)
                    {
                        const auto &bookmark = editor.Document.Bookmarks[i];
                        const std::string row = std::to_string(bookmark.Tick) + "  -  " + bookmark.Label;
                        if (ImGui::Selectable(row.c_str(), editor.Selected == static_cast<int>(i), ImGuiSelectableFlags_AllowDoubleClick))
                        {
                            SelectDemoBookmark(editor, static_cast<int>(i));
                            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                            {
                                if (libraryMode) ActivateDemoBookmark(context, file, bookmark.Tick, context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn);
                                else if (canSeekActiveDemo)
                                    context.GoToDemoTick(context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn
                                        ? EventSeekTick(bookmark.Tick) : bookmark.Tick);
                            }
                        }
                        if (ImGui::IsItemHovered() && !bookmark.RecordedAt.empty())
                            ImGui::SetTooltip("Recorded at %s", bookmark.RecordedAt.c_str());
                    }
            }
            ImGui::EndChild();

            // This is a global seek preference, so keep it independent of which
            // bookmark (or demo) is currently selected.
            if (ImGui::Checkbox("Seek with lead-in", &context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn))
            {
                ImGui::MarkIniSettingsDirty();
                context.SaveOverlayPreferences();
            }
            if (context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn)
            {
                ImGui::SetNextItemWidth(150.0f);
                ImGui::InputInt("Lead-in (ticks)", &context.Sequencer.EventLeadTicks, 1, 100);
                context.Sequencer.EventLeadTicks = (std::max)(0, context.Sequencer.EventLeadTicks);
                TextSecondary("This tick amount is shared with event seeking.");
            }

            if (editor.Selected >= 0 && static_cast<std::size_t>(editor.Selected) < editor.Document.Bookmarks.size())
            {
                TextSecondary("Selected bookmark");
                ImGui::SetNextItemWidth(220.0f);
                ImGui::InputText("Description", editor.EditLabel, sizeof(editor.EditLabel));
                ImGui::SetNextItemWidth(140.0f);
                ImGui::InputInt("Bookmark tick", &editor.EditTick, 1, 100);
                ImGui::SameLine();
                if (ImGui::SmallButton("Use playhead##edit_bookmark"))
                    editor.EditTick = (std::max)(0, suggestedTick);
                if (ImGui::Button("Apply bookmark edits"))
                {
                    auto previousDocument = editor.Document;
                    auto &bookmark = editor.Document.Bookmarks[static_cast<std::size_t>(editor.Selected)];
                    bookmark.Tick = editor.EditTick;
                    bookmark.Label = editor.EditLabel;
                    const int previousSelection = editor.Selected;
                    if (!SaveDemoBookmarkEditor(editor))
                    {
                        editor.Document = std::move(previousDocument);
                        SelectDemoBookmark(editor, previousSelection);
                    }
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!libraryMode && !canSeekActiveDemo);
                if (ImGui::Button(libraryMode ? "Open demo and seek" : "Seek to bookmark"))
                {
                    const auto &bookmark = editor.Document.Bookmarks[static_cast<std::size_t>(editor.Selected)];
                    if (libraryMode) ActivateDemoBookmark(context, file, bookmark.Tick, context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn);
                    else context.GoToDemoTick(context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn
                        ? EventSeekTick(bookmark.Tick) : bookmark.Tick);
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Delete bookmark..."))
                    ImGui::OpenPopup("Confirm bookmark deletion");
                if (ImGui::BeginPopupModal("Confirm bookmark deletion", nullptr,
                    ImGuiWindowFlags_AlwaysAutoResize))
                {
                    ImGui::TextWrapped("Delete this bookmark from both TF2 bookmark files?");
                    if (ImGui::Button("Delete", ImVec2(110, 0)))
                    {
                        auto previousDocument = editor.Document;
                        const int previousSelection = editor.Selected;
                        editor.Document.Bookmarks.erase(editor.Document.Bookmarks.begin() + editor.Selected);
                        if (editor.Document.Bookmarks.empty()) SelectDemoBookmark(editor, -1);
                        else SelectDemoBookmark(editor, (std::min)(editor.Selected,
                            static_cast<int>(editor.Document.Bookmarks.size()) - 1));
                        if (!SaveDemoBookmarkEditor(editor))
                        {
                            editor.Document = std::move(previousDocument);
                            SelectDemoBookmark(editor, previousSelection);
                        }
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel", ImVec2(110, 0))) ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
            }

            ImGui::Separator();
            TextSecondary("Add bookmark");
            ImGui::SetNextItemWidth(220.0f);
            ImGui::InputText("New description", editor.AddLabel, sizeof(editor.AddLabel));
            ImGui::SetNextItemWidth(140.0f);
            ImGui::InputInt("New bookmark tick", &editor.AddTick, 1, 100);
            ImGui::SameLine();
            if (ImGui::SmallButton("Use playhead##add_bookmark"))
                editor.AddTick = (std::max)(0, suggestedTick);
            if (ImGui::Button("Add bookmark"))
            {
                auto previousDocument = editor.Document;
                const int previousSelection = editor.Selected;
                advancedfx::DemoBookmarks::Bookmark bookmark;
                bookmark.Tick = editor.AddTick;
                bookmark.Label = editor.AddLabel;
                if (bookmark.Label.empty()) bookmark.Label = "General";
                editor.Document.Bookmarks.emplace_back(std::move(bookmark));
                editor.Selected = static_cast<int>(editor.Document.Bookmarks.size() - 1);
                if (!SaveDemoBookmarkEditor(editor))
                {
                    editor.Document = std::move(previousDocument);
                    SelectDemoBookmark(editor, previousSelection);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload TF2 files"))
                ReloadDemoBookmarkEditor(editor);
            TextSecondary("Changes are written to this demo's .json and the folder's _events.txt. External file changes are detected before saving.");
            if (!editor.Status.empty())
                ImGui::TextWrapped("%s", editor.Status.c_str());
        }
    }
    ImGui::PopID();
}

static std::filesystem::path SequencerBookmarkFile(const DemoLibraryOverlayContext &context)
{
    auto &timeline = context.Sequencer;
    std::filesystem::path file = timeline.Index.File;
    if (context.IsPlayingDemo && context.IsPlayingDemo() && !timeline.PlaybackFile.empty())
        file = timeline.PlaybackFile;
    return file;
}

static void CancelSequencerBookmarkDrag(const DemoLibraryOverlayContext &context)
{
    auto &timeline = context.Sequencer;
    if (!timeline.DragBookmarkActive) return;
    const auto found = g_DemoBookmarkEditors.find(timeline.DragBookmarkFileKey);
    if (found != g_DemoBookmarkEditors.end() && timeline.DragBookmarkIndex >= 0 &&
        static_cast<std::size_t>(timeline.DragBookmarkIndex) < found->second.Document.Bookmarks.size())
    {
        auto &editor = found->second;
        auto &bookmark = editor.Document.Bookmarks[static_cast<std::size_t>(timeline.DragBookmarkIndex)];
        bookmark.Tick = timeline.DragBookmarkOriginalTick;
        if (editor.Selected == timeline.DragBookmarkIndex)
            editor.EditTick = bookmark.Tick;
    }
    timeline.DragBookmarkActive = false;
    timeline.DragBookmarkIndex = -1;
    timeline.DragBookmarkFileKey.clear();
}

void DrawSequencerBookmarkRuler(const DemoLibraryOverlayContext &context, int visibleStart, int visibleEnd)
{
    auto &timeline = context.Sequencer;
    const auto bookmarkFile = SequencerBookmarkFile(context);
    if (bookmarkFile.empty())
    {
        CancelSequencerBookmarkDrag(context);
        return;
    }

    auto &editor = GetDemoBookmarkEditor(bookmarkFile);
    if (!editor.Document.Loaded || editor.Document.Bookmarks.empty())
    {
        CancelSequencerBookmarkDrag(context);
        return;
    }

    const auto editorKey = DemoBookmarkEditorKey(bookmarkFile);
    const bool editable = !context.LockKeyTimes;

    // Bookmark ticks are mapped directly by NeoSequencer. No timeline row,
    // Work Range marker, or invisible anchor item participates in positioning.
    ImVec2 headerMin{}, headerMax{};
    const bool haveHeader = ImGui::GetNeoSequencerHeaderRect(&headerMin, &headerMax);
    const bool haveMapping = haveHeader && visibleEnd >= visibleStart && headerMax.x > headerMin.x;

    const ImVec2 mouse = ImGui::GetMousePos();
    int mouseTick = visibleStart;
    const bool haveMouseTick = haveMapping &&
        ImGui::GetNeoSequencerFrameFromScreenX(mouse.x, &mouseTick);

    if (timeline.DragBookmarkActive)
    {
        const bool sameEditor = timeline.DragBookmarkFileKey == editorKey &&
            timeline.DragBookmarkIndex >= 0 &&
            static_cast<std::size_t>(timeline.DragBookmarkIndex) < editor.Document.Bookmarks.size();
        if (!sameEditor || ImGui::IsKeyPressed(ImGuiKey_Escape) || !editable)
        {
            CancelSequencerBookmarkDrag(context);
        }
        else if (haveMapping && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            int maxTick = INT_MAX;
            if (context.IsPlayingDemo && context.IsPlayingDemo())
            {
                const int totalTicks = context.PlayingDemoTotalTicks ? context.PlayingDemoTotalTicks() : 0;
                if (totalTicks > 0)
                    maxTick = totalTicks;
            }
            else if (!timeline.Index.File.empty())
            {
                std::error_code indexPathError, bookmarkPathError;
                const auto indexed = std::filesystem::weakly_canonical(timeline.Index.File, indexPathError);
                const auto current = std::filesystem::weakly_canonical(bookmarkFile, bookmarkPathError);
                if (!indexPathError && !bookmarkPathError && indexed == current && timeline.Index.TotalTicks > 0)
                    maxTick = timeline.Index.TotalTicks;
            }

            int dragMouseTick = mouseTick;
            if (!ImGui::GetNeoSequencerFrameFromScreenX(mouse.x, &dragMouseTick))
                dragMouseTick = timeline.DragBookmarkMouseStart;
            timeline.DragBookmarkPendingTick = static_cast<int>(std::clamp(
                std::int64_t(timeline.DragBookmarkOriginalTick) +
                    std::int64_t(dragMouseTick) - timeline.DragBookmarkMouseStart,
                std::int64_t(0), std::int64_t(maxTick)));
            auto &bookmark = editor.Document.Bookmarks[static_cast<std::size_t>(timeline.DragBookmarkIndex)];
            bookmark.Tick = timeline.DragBookmarkPendingTick;
            SelectDemoBookmark(editor, timeline.DragBookmarkIndex);
            editor.EditTick = bookmark.Tick;
            ImGui::NeoCancelSelection();
        }
        else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        {
            auto &bookmark = editor.Document.Bookmarks[static_cast<std::size_t>(timeline.DragBookmarkIndex)];
            bookmark.Tick = timeline.DragBookmarkPendingTick;
            SelectDemoBookmark(editor, timeline.DragBookmarkIndex);
            if (!SaveDemoBookmarkEditor(editor))
            {
                bookmark.Tick = timeline.DragBookmarkOriginalTick;
                editor.EditTick = bookmark.Tick;
            }
            timeline.DragBookmarkActive = false;
            timeline.DragBookmarkIndex = -1;
            timeline.DragBookmarkFileKey.clear();
            ImGui::NeoCancelSelection();
        }
        else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            CancelSequencerBookmarkDrag(context);
        }
    }

    if (!haveMapping)
        return;

    auto *drawList = ImGui::GetWindowDrawList();
    const bool insideHeader = mouse.x >= headerMin.x && mouse.x <= headerMax.x &&
                              mouse.y >= headerMin.y && mouse.y <= headerMax.y;
    const bool windowHovered = ImGui::IsWindowHovered(
        ImGuiHoveredFlags_AllowWhenBlockedByActiveItem | ImGuiHoveredFlags_ChildWindows);
    const bool playheadTakesPriority = ImGui::IsNeoSequencerPlayheadInteractive();

    // BeginNeoSequencer normally clips subsequent caller drawing below the
    // header. GetNeoSequencerHeaderRect returns the header intersected with the
    // Sequencer child clip; replacing the inner row clip here is therefore safe.
    drawList->PushClipRect(headerMin, headerMax, false);
    for (std::size_t i = 0; i < editor.Document.Bookmarks.size(); ++i)
    {
        const auto &bookmark = editor.Document.Bookmarks[i];
        if (bookmark.Tick < visibleStart || bookmark.Tick > visibleEnd)
            continue;

        float markerX = 0.0f;
        if (!ImGui::GetNeoSequencerFrameScreenX(bookmark.Tick, &markerX))
            continue;
        if (markerX < headerMin.x - 2.0f || markerX > headerMax.x + 2.0f)
            continue;

        const ImVec2 hitMin((std::max)(headerMin.x, markerX - 8.0f), headerMin.y);
        const ImVec2 hitMax((std::min)(headerMax.x, markerX + 8.0f), headerMax.y);
        const bool hovered = !playheadTakesPriority && windowHovered && insideHeader &&
            mouse.x >= hitMin.x && mouse.x <= hitMax.x &&
            mouse.y >= hitMin.y && mouse.y <= hitMax.y;
        const bool clicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        const bool doubleClicked = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        const bool rightClicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);

        const bool selected = editor.Selected == static_cast<int>(i);
        const ImU32 pinColor = selected ? IM_COL32(255, 235, 135, 255)
            : hovered ? IM_COL32(255, 205, 90, 255) : IM_COL32(230, 175, 60, 245);
        const float pinHeadY = headerMin.y + ImMin(5.0f, headerMax.y - headerMin.y);
        drawList->AddLine(ImVec2(markerX, pinHeadY + 3.0f),
                          ImVec2(markerX, headerMax.y - 2.0f), pinColor, 2.0f);
        drawList->AddCircleFilled(ImVec2(markerX, pinHeadY), 3.5f, pinColor, 12);
        drawList->AddCircle(ImVec2(markerX, pinHeadY), 3.5f, IM_COL32(65, 48, 22, 235), 12, 1.0f);

        if (hovered)
        {
            ImGui::SetTooltip("%s | tick %d | drag to reposition | double-click to seek",
                bookmark.Label.empty() ? "Bookmark" : bookmark.Label.c_str(), bookmark.Tick);
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (doubleClicked)
            {
                SelectDemoBookmark(editor, static_cast<int>(i));
                ActivateDemoBookmark(context, bookmarkFile, bookmark.Tick, context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn);
            }
            else if (!timeline.DragBookmarkActive && editable && clicked && haveMouseTick)
            {
                SelectDemoBookmark(editor, static_cast<int>(i));
                timeline.DragBookmarkActive = true;
                timeline.DragBookmarkFileKey = editorKey;
                timeline.DragBookmarkIndex = static_cast<int>(i);
                timeline.DragBookmarkOriginalTick = bookmark.Tick;
                timeline.DragBookmarkPendingTick = bookmark.Tick;
                timeline.DragBookmarkMouseStart = mouseTick;
                ImGui::NeoCancelSelection();
            }
        }
        if (rightClicked)
        {
            SelectDemoBookmark(editor, static_cast<int>(i));
            timeline.ContextTick = bookmark.Tick;
            timeline.ContextEvent = false;
            timeline.MarkerContext = true;
            timeline.FocusEvents = true;
        }
    }
    drawList->PopClipRect();
}

static bool g_DemoLibraryOverlaySettingsApplied = false;
void ApplyDemoLibraryOverlaySettings(const DemoLibraryOverlayContext &context)
{
	if (g_DemoLibraryOverlaySettingsApplied) return;
	const auto &saved = context.OverlayPaths.demoLibrary;
	auto copyText = [](char *destination, std::size_t capacity, const std::string &source)
	{
		if (capacity) std::snprintf(destination, capacity, "%s", source.c_str());
	};
	auto &ui = g_DemoLibraryUi;
	copyText(ui.Query, sizeof(ui.Query), saved.Query);
	copyText(ui.DemoFilter, sizeof(ui.DemoFilter), saved.DemoFilter);
	copyText(ui.MapFilter, sizeof(ui.MapFilter), saved.MapFilter);
	copyText(ui.EventFilter, sizeof(ui.EventFilter), saved.EventFilter);
	copyText(ui.ConditionFilter, sizeof(ui.ConditionFilter), saved.ConditionFilter);
	copyText(ui.PlayerFilter, sizeof(ui.PlayerFilter), saved.PlayerFilter);
	copyText(ui.WeaponFilter, sizeof(ui.WeaponFilter), saved.WeaponFilter);
	copyText(ui.AttackerNameFilter, sizeof(ui.AttackerNameFilter), saved.AttackerNameFilter);
	copyText(ui.VictimNameFilter, sizeof(ui.VictimNameFilter), saved.VictimNameFilter);
	copyText(ui.AssisterNameFilter, sizeof(ui.AssisterNameFilter), saved.AssisterNameFilter);
	copyText(ui.BookmarkQuery, sizeof(ui.BookmarkQuery), saved.BookmarkQuery);
	ui.SearchSourceRoot = saved.SearchSourceRoot.empty() ? std::filesystem::path() : std::filesystem::u8path(saved.SearchSourceRoot);
	ui.BookmarkSourceRoot = saved.BookmarkSourceRoot.empty() ? std::filesystem::path() : std::filesystem::u8path(saved.BookmarkSourceRoot);
	ui.BookmarkDemoFile = saved.BookmarkDemoFile.empty() ? std::filesystem::path() : std::filesystem::u8path(saved.BookmarkDemoFile);
	ui.BookmarkSelectedLabel = saved.BookmarkSelectedLabel;
	ui.BookmarkSelectedRecordedAt = saved.BookmarkSelectedRecordedAt;
	ui.BookmarkSelectedTick = saved.BookmarkSelectedTick;
	ui.BookmarkSelectedJsonEventIndex = NoDemoBookmarkIndex;
	ui.BookmarkSelectedMasterLineIndex = saved.BookmarkSelectedMasterLineIndex == ~0ull
	    ? NoDemoBookmarkIndex
	    : static_cast<std::size_t>(saved.BookmarkSelectedMasterLineIndex);
	ui.BookmarkSelectionPending = !ui.BookmarkDemoFile.empty() && ui.BookmarkSelectedTick >= 0;
	ui.RestoreSelectedResult = !saved.SelectedResultFile.empty() && saved.SelectedResultTick >= 0;
	g_DemoCollectionsUi.SelectedCollectionId = saved.SelectedCollectionId;
	g_DemoCollectionsUi.SourceFilter = saved.CollectionSourceFilter;
	g_DemoCollectionsUi.SelectedReferenceId = saved.SelectedReferenceId;
	g_DemoCollectionsUi.NewMomentEndTick = saved.NewMomentEndTick;
	ui.AttackerClassFilter = std::clamp(saved.AttackerClassFilter, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	ui.VictimClassFilter = std::clamp(saved.VictimClassFilter, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	ui.AssisterClassFilter = std::clamp(saved.AssisterClassFilter, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	ui.AttackerTeamFilter = std::clamp(saved.AttackerTeamFilter, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	ui.VictimTeamFilter = std::clamp(saved.VictimTeamFilter, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	ui.AssisterTeamFilter = std::clamp(saved.AssisterTeamFilter, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	ui.SpecialKillFilter = std::clamp(saved.SpecialKillFilter, 0, IM_ARRAYSIZE(g_DemoSpecialKillLabels) - 1);
	ui.MomentFilter = std::clamp(saved.MomentFilter, 0, IM_ARRAYSIZE(g_DemoMomentLabels) - 1);
	ui.DeathCauseFilter = std::clamp(saved.DeathCauseFilter, 0, IM_ARRAYSIZE(g_DemoDeathCauseLabels) - 1);
	ui.DeathCriticalFilter = std::clamp(saved.DeathCriticalFilter, 0, IM_ARRAYSIZE(g_DemoDeathCriticalLabels) - 1);
	ui.MedigunTypeFilter = std::clamp(saved.MedigunTypeFilter, 0, IM_ARRAYSIZE(g_DemoMedigunTypeLabels) - 1);
	ui.PlayerClassFilter = std::clamp(saved.PlayerClassFilter, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	ui.PlayerTeamFilter = std::clamp(saved.PlayerTeamFilter, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	ui.MinTick = (std::max)(-1, saved.MinTick);
	ui.MaxTick = (std::max)(-1, saved.MaxTick);
	ui.AirshotsOnly = saved.AirshotsOnly;
	ui.RecorderDeathsOnly = saved.RecorderDeathsOnly;
	for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount; ++i)
		ui.Categories[i] = i < 64 && (saved.CategoriesMask & (1ull << i)) != 0;
	context.Sequencer.EventLeadTicks = std::clamp(saved.EventLeadTicks, 0, 1000000);
	context.Sequencer.AutoIndex = saved.AutoIndexOpenedDemos;
	auto &eventState = context.Sequencer;
	copyText(eventState.Search, sizeof(eventState.Search), saved.SequencerEventSearch);
	copyText(eventState.EventCondition, sizeof(eventState.EventCondition), saved.SequencerEventCondition);
	copyText(eventState.EventPlayerName, sizeof(eventState.EventPlayerName), saved.SequencerEventPlayerName);
	copyText(eventState.EventAttackerName, sizeof(eventState.EventAttackerName), saved.SequencerEventAttackerName);
	copyText(eventState.EventVictimName, sizeof(eventState.EventVictimName), saved.SequencerEventVictimName);
	copyText(eventState.EventAssisterName, sizeof(eventState.EventAssisterName), saved.SequencerEventAssisterName);
	eventState.EventAttackerClass = std::clamp(saved.SequencerEventAttackerClass, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	eventState.EventVictimClass = std::clamp(saved.SequencerEventVictimClass, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	eventState.EventAssisterClass = std::clamp(saved.SequencerEventAssisterClass, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	eventState.EventAttackerTeam = std::clamp(saved.SequencerEventAttackerTeam, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	eventState.EventVictimTeam = std::clamp(saved.SequencerEventVictimTeam, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	eventState.EventAssisterTeam = std::clamp(saved.SequencerEventAssisterTeam, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	eventState.EventSpecialKill = std::clamp(saved.SequencerEventSpecialKill, 0, IM_ARRAYSIZE(g_DemoSpecialKillLabels) - 1);
	eventState.EventMoment = std::clamp(saved.SequencerEventMoment, 0, IM_ARRAYSIZE(g_DemoMomentLabels) - 1);
	eventState.EventDeathCause = std::clamp(saved.SequencerEventDeathCause, 0, IM_ARRAYSIZE(g_DemoDeathCauseLabels) - 1);
	eventState.EventDeathCritical = std::clamp(saved.SequencerEventDeathCritical, 0, IM_ARRAYSIZE(g_DemoDeathCriticalLabels) - 1);
	eventState.EventMedigunType = std::clamp(saved.SequencerEventMedigunType, 0, IM_ARRAYSIZE(g_DemoMedigunTypeLabels) - 1);
	eventState.EventPlayerClass = std::clamp(saved.SequencerEventPlayerClass, 0, IM_ARRAYSIZE(g_DemoClassLabels) - 1);
	eventState.EventPlayerTeam = std::clamp(saved.SequencerEventPlayerTeam, 0, IM_ARRAYSIZE(g_DemoTeamLabels) - 1);
	eventState.EventAirshotsOnly = saved.SequencerEventAirshotsOnly;
	eventState.RecorderOnly = saved.SequencerEventRecorderOnly;
	for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount; ++i)
		eventState.Categories[i] = i < 64 && (saved.SequencerEventCategoriesMask & (1ull << i)) != 0;
	eventState.FilterDirty = true;
	g_DemoLibraryOverlaySettingsApplied = true;
}

void CaptureDemoLibraryOverlaySettings(const DemoLibraryOverlayContext &context)
{
	ApplyDemoLibraryOverlaySettings(context);
	auto &saved = context.OverlayPaths.demoLibrary;
	auto &ui = g_DemoLibraryUi;
	bool changed = false;
	auto captureText = [&](std::string &destination, const char *source)
	{
		const std::string value = source;
		if (destination != value) { destination = value; changed = true; }
	};
	auto capturePath = [&](std::string &destination, const std::filesystem::path &source)
	{
		const std::string value = source.empty() ? std::string() : source.u8string();
		if (destination != value) { destination = value; changed = true; }
	};
	auto captureInt = [&](int &destination, int value)
	{
		if (destination != value) { destination = value; changed = true; }
	};
	auto captureUnsigned = [&](unsigned long long &destination, unsigned long long value)
	{
		if (destination != value) { destination = value; changed = true; }
	};
	auto captureBool = [&](bool &destination, bool value)
	{
		if (destination != value) { destination = value; changed = true; }
	};
	captureText(saved.Query, ui.Query);
	captureText(saved.DemoFilter, ui.DemoFilter);
	captureText(saved.MapFilter, ui.MapFilter);
	captureText(saved.EventFilter, ui.EventFilter);
	captureText(saved.ConditionFilter, ui.ConditionFilter);
	captureText(saved.PlayerFilter, ui.PlayerFilter);
	captureText(saved.WeaponFilter, ui.WeaponFilter);
	captureText(saved.AttackerNameFilter, ui.AttackerNameFilter);
	captureText(saved.VictimNameFilter, ui.VictimNameFilter);
	captureText(saved.AssisterNameFilter, ui.AssisterNameFilter);
	captureText(saved.BookmarkQuery, ui.BookmarkQuery);
	capturePath(saved.SearchSourceRoot, ui.SearchSourceRoot);
	capturePath(saved.BookmarkSourceRoot, ui.BookmarkSourceRoot);
	capturePath(saved.BookmarkDemoFile, ui.BookmarkDemoFile);
	captureText(saved.BookmarkSelectedLabel, ui.BookmarkSelectedLabel.c_str());
	captureText(saved.BookmarkSelectedRecordedAt, ui.BookmarkSelectedRecordedAt.c_str());
	captureInt(saved.BookmarkSelectedTick, ui.BookmarkSelectedTick);
	const auto bookmarkMasterLineIndex = ui.BookmarkSelectedMasterLineIndex == NoDemoBookmarkIndex
	    ? ~0ull : static_cast<unsigned long long>(ui.BookmarkSelectedMasterLineIndex);
	captureUnsigned(saved.BookmarkSelectedMasterLineIndex, bookmarkMasterLineIndex);
	if (ui.SelectedResult >= 0 && static_cast<std::size_t>(ui.SelectedResult) < ui.Results.size())
	{
		const auto &selectedResult = ui.Results[static_cast<std::size_t>(ui.SelectedResult)];
		capturePath(saved.SelectedResultFile, selectedResult.File);
		capturePath(saved.SelectedResultSourceRoot, selectedResult.SourceRoot);
		captureText(saved.SelectedResultName, selectedResult.EventName().c_str());
		captureInt(saved.SelectedResultTick, selectedResult.EventTick());
		captureUnsigned(saved.SelectedResultSummaryHash,
			DemoLibrarySettingsStringHash(selectedResult.EventSummary()));
		ui.RestoreSelectedResult = false;
	}
	else if (!ui.RestoreSelectedResult)
	{
		captureText(saved.SelectedResultFile, "");
		captureText(saved.SelectedResultSourceRoot, "");
		captureText(saved.SelectedResultName, "");
		captureInt(saved.SelectedResultTick, -1);
		captureUnsigned(saved.SelectedResultSummaryHash, 0);
	}
	captureUnsigned(saved.SelectedCollectionId, g_DemoCollectionsUi.SelectedCollectionId);
	if (saved.CollectionSourceFilter != g_DemoCollectionsUi.SourceFilter)
	{
		saved.CollectionSourceFilter = g_DemoCollectionsUi.SourceFilter;
		changed = true;
	}
	captureUnsigned(saved.SelectedReferenceId, g_DemoCollectionsUi.SelectedReferenceId);
	captureInt(saved.NewMomentEndTick, g_DemoCollectionsUi.NewMomentEndTick);
	captureInt(saved.AttackerClassFilter, ui.AttackerClassFilter);
	captureInt(saved.VictimClassFilter, ui.VictimClassFilter);
	captureInt(saved.AssisterClassFilter, ui.AssisterClassFilter);
	captureInt(saved.AttackerTeamFilter, ui.AttackerTeamFilter);
	captureInt(saved.VictimTeamFilter, ui.VictimTeamFilter);
	captureInt(saved.AssisterTeamFilter, ui.AssisterTeamFilter);
	captureInt(saved.SpecialKillFilter, ui.SpecialKillFilter);
	captureInt(saved.MomentFilter, ui.MomentFilter);
	captureInt(saved.DeathCauseFilter, ui.DeathCauseFilter);
	captureInt(saved.DeathCriticalFilter, ui.DeathCriticalFilter);
	captureInt(saved.MedigunTypeFilter, ui.MedigunTypeFilter);
	captureInt(saved.PlayerClassFilter, ui.PlayerClassFilter);
	captureInt(saved.PlayerTeamFilter, ui.PlayerTeamFilter);
	captureInt(saved.MinTick, ui.MinTick);
	captureInt(saved.MaxTick, ui.MaxTick);
	captureBool(saved.AirshotsOnly, ui.AirshotsOnly);
	captureBool(saved.RecorderDeathsOnly, ui.RecorderDeathsOnly);
	unsigned long long categoriesMask = 0;
	for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount && i < 64; ++i)
		if (ui.Categories[i]) categoriesMask |= (1ull << i);
	if (saved.CategoriesMask != categoriesMask) { saved.CategoriesMask = categoriesMask; changed = true; }
	captureInt(saved.EventLeadTicks, context.Sequencer.EventLeadTicks);
	captureBool(saved.AutoIndexOpenedDemos, context.Sequencer.AutoIndex);
	const auto &eventState = context.Sequencer;
	captureText(saved.SequencerEventSearch, eventState.Search);
	captureText(saved.SequencerEventCondition, eventState.EventCondition);
	captureText(saved.SequencerEventPlayerName, eventState.EventPlayerName);
	captureText(saved.SequencerEventAttackerName, eventState.EventAttackerName);
	captureText(saved.SequencerEventVictimName, eventState.EventVictimName);
	captureText(saved.SequencerEventAssisterName, eventState.EventAssisterName);
	captureInt(saved.SequencerEventAttackerClass, eventState.EventAttackerClass);
	captureInt(saved.SequencerEventVictimClass, eventState.EventVictimClass);
	captureInt(saved.SequencerEventAssisterClass, eventState.EventAssisterClass);
	captureInt(saved.SequencerEventAttackerTeam, eventState.EventAttackerTeam);
	captureInt(saved.SequencerEventVictimTeam, eventState.EventVictimTeam);
	captureInt(saved.SequencerEventAssisterTeam, eventState.EventAssisterTeam);
	captureInt(saved.SequencerEventSpecialKill, eventState.EventSpecialKill);
	captureInt(saved.SequencerEventMoment, eventState.EventMoment);
	captureInt(saved.SequencerEventDeathCause, eventState.EventDeathCause);
	captureInt(saved.SequencerEventDeathCritical, eventState.EventDeathCritical);
	captureInt(saved.SequencerEventMedigunType, eventState.EventMedigunType);
	captureInt(saved.SequencerEventPlayerClass, eventState.EventPlayerClass);
	captureInt(saved.SequencerEventPlayerTeam, eventState.EventPlayerTeam);
	captureBool(saved.SequencerEventAirshotsOnly, eventState.EventAirshotsOnly);
	captureBool(saved.SequencerEventRecorderOnly, eventState.RecorderOnly);
	unsigned long long sequencerEventCategoriesMask = 0;
	for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount && i < 64; ++i)
		if (eventState.Categories[i]) sequencerEventCategoriesMask |= (1ull << i);
	captureUnsigned(saved.SequencerEventCategoriesMask, sequencerEventCategoriesMask);
	// ImGui's normal ini timer is retained, but also flush the Demo Library's
	// captured values after a short idle period so a quick session exit does not
	// lose the most recent filters or collection selection.
	static bool savePending = false;
	static std::chrono::steady_clock::time_point saveAt{};
	if (changed && ImGui::GetCurrentContext())
	{
		ImGui::MarkIniSettingsDirty();
		savePending = true;
		saveAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
	}
	if (savePending && std::chrono::steady_clock::now() >= saveAt)
	{
		context.SaveOverlayPreferences();
		savePending = false;
	}
}

static void EnsureDemoCollections()
{
    if (g_DemoCollectionsInitializationAttempted) return;
    g_DemoCollectionsInitializationAttempted = true;
    EnsureDemoLibrary();
    const auto cacheDirectory = GetDemoLibrary().CacheDirectory();
    if (cacheDirectory.empty())
    {
        g_DemoCollectionsUi.Status = "The Demo Library storage directory is unavailable; collections could not be initialized.";
        return;
    }
    std::string status;
    if (!g_DemoCollections.Initialize(cacheDirectory / L"Curation", &status))
        g_DemoCollectionsUi.Status = status;
    else
        g_DemoCollectionsUi.Status = status;
}

static bool DemoCollectionPathComponentEqual(const std::filesystem::path &left,
                                            const std::filesystem::path &right)
{
    auto a = left.u8string();
    auto b = right.u8string();
#ifdef _WIN32
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
#else
    return a == b;
#endif
}

static bool DemoCollectionPathIsWithin(const std::filesystem::path &file,
                                       const std::filesystem::path &root)
{
    if (file.empty() || root.empty()) return false;
    std::error_code fileError, rootError;
    auto normalizedFile = std::filesystem::weakly_canonical(file, fileError);
    auto normalizedRoot = std::filesystem::weakly_canonical(root, rootError);
    if (fileError) normalizedFile = std::filesystem::absolute(file, fileError);
    if (rootError) normalizedRoot = std::filesystem::absolute(root, rootError);
    if (fileError || rootError) return false;
    normalizedFile = normalizedFile.lexically_normal();
    normalizedRoot = normalizedRoot.lexically_normal();
    auto filePart = normalizedFile.begin();
    for (auto rootPart = normalizedRoot.begin(); rootPart != normalizedRoot.end(); ++rootPart, ++filePart)
    {
        if (filePart == normalizedFile.end() ||
            !DemoCollectionPathComponentEqual(*filePart, *rootPart))
            return false;
    }
    return filePart != normalizedFile.end();
}

static std::filesystem::path DemoCollectionSourceRoot(
    const std::filesystem::path &file,
    const std::vector<std::filesystem::path> &roots)
{
    std::filesystem::path best;
    std::size_t bestDepth = 0;
    for (const auto &root : roots)
    {
        if (!DemoCollectionPathIsWithin(file, root)) continue;
        const auto depth = static_cast<std::size_t>(std::distance(root.begin(), root.end()));
        if (depth > bestDepth) { best = root; bestDepth = depth; }
    }
    return best.empty() ? file.parent_path() : best;
}

static std::string DemoCollectionTruncateUtf8(std::string value, std::size_t maxBytes)
{
    for (auto &character : value)
    {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 0x20u || byte == 0x7fu) character = ' ';
    }
    if (value.size() <= maxBytes) return value;
    std::size_t length = maxBytes;
    while (length > 0 && length < value.size() &&
           (static_cast<unsigned char>(value[length]) & 0xc0u) == 0x80u)
        --length;
    value.resize(length);
    return value;
}

static bool AddDemoCollectionReference(std::uint64_t collectionId,
                                       const std::filesystem::path &file,
                                       const std::filesystem::path &sourceRoot,
                                       advancedfx::DemoCollections::ReferenceKind kind,
                                       advancedfx::DemoCollections::ReferenceOrigin origin,
                                       int startTick, int endTick,
                                       const std::string &title,
                                       const std::string &map,
                                       int totalTicks, double interval)
{
    auto &ui = g_DemoCollectionsUi;
    if (!collectionId)
    {
        ui.Status = "Select a collection before adding references.";
        return false;
    }
    advancedfx::DemoCollections::Reference reference;
    reference.Kind = kind;
    reference.Origin = origin;
    reference.StartTick = kind == advancedfx::DemoCollections::ReferenceKind::Demo ? -1 : startTick;
    reference.EndTick = kind == advancedfx::DemoCollections::ReferenceKind::Demo ? -1 : endTick;
    reference.Title = DemoCollectionTruncateUtf8(title, 256);
    reference.Map = DemoCollectionTruncateUtf8(map, 256);
    reference.TotalTicks = (std::max)(0, totalTicks);
    reference.TickInterval = (std::isfinite(interval) && interval > 0.0) ? interval : 0.0;
    std::string error;
    if (!advancedfx::DemoCollections::CaptureFileIdentity(reference, file, sourceRoot, &error))
    {
        ui.Status = error;
        return false;
    }
    if (reference.Title.empty())
        reference.Title = DemoCollectionTruncateUtf8(
            kind == advancedfx::DemoCollections::ReferenceKind::Demo
                ? reference.DemoName : "Moment at tick " + std::to_string(reference.StartTick),
            256);
    std::uint64_t referenceId = 0;
    bool alreadyPresent = false;
    if (!g_DemoCollections.AddReference(collectionId, std::move(reference),
                                        &referenceId, &alreadyPresent, &error))
    {
        ui.Status = error;
        return false;
    }
    ui.SelectedReferenceId = referenceId;
    ui.EditReferenceId = 0;
    ui.CollectionsLoaded = false;
    ui.CollectionsSourceIndexDirty = true;
    ui.Status = alreadyPresent ? "That demo/moment is already in this collection." : "Added the reference to the collection.";
    return true;
}

// Keep collection curation next to the selected item. The full Collections
// view remains available for organizing references, while these quick actions
// avoid forcing a tab change for the common "save this moment" operation.
static void DrawDemoCollectionQuickAdd(const char *scope,
                                       const std::filesystem::path &file,
                                       const std::filesystem::path &sourceRoot,
                                       int tick,
                                       const std::string &title,
                                       const std::string &map,
                                       int totalTicks,
                                       double interval,
                                       advancedfx::DemoCollections::ReferenceOrigin origin)
{
    EnsureDemoCollections();
    auto &ui = g_DemoCollectionsUi;
    if (!g_DemoCollections.IsInitialized())
    {
        TextSecondary("%s", ui.Status.empty()
            ? "Collection storage is unavailable." : ui.Status.c_str());
        if (ImGui::SmallButton("Retry collection storage"))
        {
            g_DemoCollectionsInitializationAttempted = false;
            ui.Status.clear();
            EnsureDemoCollections();
            ui.CollectionsLoaded = false;
            ui.CollectionsSourceIndexDirty = true;
        }
        return;
    }
    if (!ui.CollectionsLoaded)
    {
        ui.CollectionsCache = g_DemoCollections.Collections();
        ui.CollectionsLoaded = true;
        ui.CollectionsSourceIndexDirty = true;
    }
    const auto &collections = ui.CollectionsCache;
    const auto selected = std::find_if(collections.begin(), collections.end(), [&](const auto &collection) {
        return collection.Id == ui.SelectedCollectionId;
    });
    if (selected == collections.end())
    {
        ui.SelectedCollectionId = collections.empty() ? 0 : collections.front().Id;
        ui.SelectedReferenceId = 0;
    }
    const auto activeCollection = std::find_if(collections.begin(), collections.end(), [&](const auto &collection) {
        return collection.Id == ui.SelectedCollectionId;
    });
    const char *preview = activeCollection == collections.end()
        ? "Choose collection..." : activeCollection->Name.c_str();
    bool quickActionPerformed = false;

    ImGui::PushID(scope ? scope : "collection_quick_add");
    ImGui::Separator();
    ImGui::TextUnformatted("Add to collection");
    const ImGuiStyle &style = ImGui::GetStyle();
    const float addMomentWidth = ImGui::CalcTextSize("Add moment").x + 2.0f * style.FramePadding.x;
    const float newCollectionWidth = ImGui::CalcTextSize("New collection...").x +
        2.0f * style.FramePadding.x;
    const float actionSpacing = style.ItemSpacing.x;
    const float actionWidth = addMomentWidth + newCollectionWidth + actionSpacing;
    const float availableWidth = ImGui::GetContentRegionAvail().x;
    const float comboWidth = availableWidth - actionWidth - 2.0f * actionSpacing;
    const bool pickerRowFits = comboWidth >= 130.0f;
    const bool actionRowFits = actionWidth <= availableWidth;
    ImGui::SetNextItemWidth(pickerRowFits ? comboWidth : -1.0f);
    if (ImGui::BeginCombo("##collection_target", preview))
    {
        for (const auto &collection : collections)
            if (ImGui::Selectable(collection.Name.c_str(), collection.Id == ui.SelectedCollectionId))
                ui.SelectedCollectionId = collection.Id;
        ImGui::EndCombo();
    }
    if (pickerRowFits)
        ImGui::SameLine();
    ImGui::BeginDisabled(ui.SelectedCollectionId == 0);
    if (ImGui::Button("Add moment"))
    {
        AddDemoCollectionReference(ui.SelectedCollectionId, file, sourceRoot,
            advancedfx::DemoCollections::ReferenceKind::Moment, origin,
            tick, -1, title, map, totalTicks, interval);
        quickActionPerformed = true;
    }
    ImGui::EndDisabled();
    if (actionRowFits)
        ImGui::SameLine();
    if (ImGui::Button("New collection..."))
        ImGui::OpenPopup("##quick_create_collection");

    static char quickCollectionName[257] = {};
    if (ImGui::BeginPopup("##quick_create_collection"))
    {
        ImGui::TextUnformatted("Create a collection and add this moment");
        ImGui::SetNextItemWidth(250.0f);
        ImGui::InputTextWithHint("##quick_collection_name", "Collection name...", quickCollectionName,
            sizeof(quickCollectionName));
        ImGui::BeginDisabled(quickCollectionName[0] == 0);
        if (ImGui::Button("Create and add"))
        {
            std::uint64_t collectionId = 0;
            std::string error;
            if (g_DemoCollections.CreateCollection(quickCollectionName, "", sourceRoot,
                    &collectionId, &error))
            {
                ui.SelectedCollectionId = collectionId;
                ui.CollectionsCache = g_DemoCollections.Collections();
                ui.CollectionsLoaded = true;
                ui.CollectionsSourceIndexDirty = true;
                quickCollectionName[0] = 0;
                AddDemoCollectionReference(collectionId, file, sourceRoot,
                    advancedfx::DemoCollections::ReferenceKind::Moment, origin,
                    tick, -1, title, map, totalTicks, interval);
                quickActionPerformed = true;
                ImGui::CloseCurrentPopup();
            }
            else
            {
                ui.Status = error;
                quickActionPerformed = true;
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (quickActionPerformed && !ui.Status.empty())
        TextSecondary("%s", ui.Status.c_str());
    ImGui::PopID();
}

static void OpenDemoCollectionReference(const DemoLibraryOverlayContext &context, const advancedfx::DemoCollections::Reference &reference)
{
    if (reference.Kind == advancedfx::DemoCollections::ReferenceKind::Moment)
    {
        ActivateDemoBookmark(context, reference.DemoFile, reference.StartTick, false);
        return;
    }
    std::error_code error;
    const auto file = std::filesystem::weakly_canonical(reference.DemoFile, error);
    if (error || !std::filesystem::is_regular_file(file, error) || error)
    {
        g_DemoCollectionsUi.Status = "Cannot open this reference because its source demo is missing.";
        return;
    }
    const auto path = file.string();
    if (path.find_first_of("\"\r\n") != std::string::npos)
    {
        g_DemoCollectionsUi.Status = "The demo path contains characters that cannot be passed safely to playdemo.";
        return;
    }
    context.ExecuteClientCommand(("playdemo \"" + path + "\"").c_str());
    NotifyDemoPlaybackFile(path.c_str());
    g_DemoLibraryUi.PendingSeek = false;
    g_DemoLibraryUi.PendingSeekWaitFrames = 0;
    g_DemoCollectionsUi.Status = "Requested playback of the selected demo.";
}

static bool DrawDemoLibraryAccentHeader(const DemoLibraryOverlayContext &context, const char *label, const ImVec4 &accent,
                                        bool &savedOpen, ImGuiTreeNodeFlags flags = 0);

static void DrawDemoLibrarySectionDivider()
{
    // Separate the three major work areas without turning the lines into
    // another prominent UI element. The extra breathing room matters as much
    // as the line itself when the library is showing a lot of controls.
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
}

static void DrawDemoCollectionRatingStar(ImDrawList *drawList, const ImVec2 &center,
                                         float outerRadius, bool filled, ImU32 color)
{
    ImVec2 points[10];
    constexpr float pi = 3.14159265358979323846f;
    for (int point = 0; point < 10; ++point)
    {
        const float radius = point % 2 == 0 ? outerRadius : outerRadius * 0.46f;
        const float angle = -pi * 0.5f + float(point) * pi / 5.0f;
        points[point] = ImVec2(center.x + std::cos(angle) * radius,
                               center.y + std::sin(angle) * radius);
    }
    if (filled)
    {
        // A five-point star is concave, so fill it as a fan of triangles rather
        // than passing it to AddConvexPolyFilled (which expects a convex polygon).
        for (int point = 0; point < IM_ARRAYSIZE(points); ++point)
            drawList->AddTriangleFilled(center, points[point], points[(point + 1) % IM_ARRAYSIZE(points)], color);
    }
    else
        drawList->AddPolyline(points, IM_ARRAYSIZE(points), color, ImDrawFlags_Closed, 1.15f);
}

static void DrawDemoCollectionsPanel(const DemoLibraryOverlayContext &context, const std::vector<std::filesystem::path> &roots,
                                     const std::vector<advancedfx::DemoLibrary::Entry> &entries,
                                     const advancedfx::DemoLibrary::SearchResult *selectedSearchResult)
{
    EnsureDemoCollections();
    auto &ui = g_DemoCollectionsUi;

    // Keep the curation workspace mostly neutral. Teal is an accent for
    // selection and structure, while reference types and source health use
    // small, consistent color cues instead of tinting entire rows of text.
    const ImVec4 curationAccent(0.28f, 0.68f, 0.59f, 1.0f);
    const ImVec4 curationHeader(0.12f, 0.22f, 0.22f, 0.72f);
    const ImVec4 curationHeaderHovered(0.15f, 0.28f, 0.27f, 0.84f);
    const ImVec4 curationHeaderActive(0.17f, 0.32f, 0.30f, 0.92f);
    const ImVec4 demoReferenceColor(0.48f, 0.70f, 0.91f, 1.0f);
    const ImVec4 momentReferenceColor(0.76f, 0.66f, 0.91f, 1.0f);
    const ImVec4 missingReferenceColor(0.94f, 0.46f, 0.40f, 1.0f);
    const ImVec4 changedReferenceColor(0.94f, 0.73f, 0.39f, 1.0f);
    const ImVec4 ratingColor(0.96f, 0.78f, 0.38f, 1.0f);
    const ImVec4 mapTextColor(0.70f, 0.82f, 0.87f, 1.0f);
    auto pushCurationButtonStyle = [] {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13f, 0.25f, 0.24f, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.17f, 0.32f, 0.30f, 0.96f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.19f, 0.37f, 0.34f, 1.0f));
    };

    // Match the other top-level sections: the muted teal header tint is
    // paired with the same narrow accent bar on the far left.
    const bool curationOpen = DrawDemoLibraryAccentHeader(context, 
        "Collections and curated moments", curationAccent,
        context.OverlayPaths.demoLibrary.CollectionsOpen);
    if (!curationOpen)
        return;
    if (!g_DemoCollections.IsInitialized())
    {
        ImGui::TextWrapped("%s", ui.Status.empty() ? "The collection store is unavailable." : ui.Status.c_str());
        if (ImGui::Button("Retry collection storage initialization"))
        {
            g_DemoCollectionsInitializationAttempted = false;
            ui.Status.clear();
            EnsureDemoCollections();
            ui.CollectionsLoaded = false;
            ui.CollectionsSourceIndexDirty = true;
        }
        return;
    }

    static ImGui::FileBrowser addDemoDialog(ImGuiFileBrowserFlags_CloseOnEsc |
        ImGuiFileBrowserFlags_EditPathString);
    static ImGui::FileBrowser relinkDemoDialog(ImGuiFileBrowserFlags_CloseOnEsc |
        ImGuiFileBrowserFlags_EditPathString);

    if (!ui.CollectionsLoaded)
    {
        ui.CollectionsCache = g_DemoCollections.Collections();
        ui.CollectionsLoaded = true;
        ui.CollectionsSourceIndexDirty = true;
    }
    auto &collections = ui.CollectionsCache;
    static const std::string mixedCollectionFilter = "@mixed";
    static const std::string unassignedCollectionFilter = "@unassigned";
    auto &collectionSourceRoots = ui.CollectionsSourceRoots;
    auto &sourceFilterOptions = ui.CollectionsSourceFilterOptions;
    auto sourcePathKey = [](const std::filesystem::path &path) {
        // These keys are used for UI grouping, not file identity. A lexical
        // normalized key avoids another filesystem lookup for every reference
        // on every Collections-tab frame.
        std::string key = path.lexically_normal().u8string();
#ifdef _WIN32
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
#endif
        return key;
    };
    auto rebuildCollectionSourceIndex = [&]() {
        collectionSourceRoots.clear();
        sourceFilterOptions.clear();
        auto addSourceOption = [&](const std::filesystem::path &path) {
            if (path.empty()) return;
            const auto key = sourcePathKey(path);
            const bool exists = std::any_of(sourceFilterOptions.begin(), sourceFilterOptions.end(),
                [&](const auto &existing) { return sourcePathKey(existing) == key; });
            if (!exists) sourceFilterOptions.push_back(path);
        };
        for (const auto &root : roots) addSourceOption(root);
        for (const auto &collection : collections)
        {
            auto &collectionRoots = collectionSourceRoots[collection.Id];
            if (collection.References.empty() && !collection.SourceRoot.empty())
            {
                collectionRoots.push_back(collection.SourceRoot);
                addSourceOption(collection.SourceRoot);
            }
            for (const auto &reference : collection.References)
            {
                const auto sourceRoot = reference.SourceRoot.empty()
                    ? reference.DemoFile.parent_path() : reference.SourceRoot;
                if (sourceRoot.empty()) continue;
                const auto key = sourcePathKey(sourceRoot);
                const bool exists = std::any_of(collectionRoots.begin(), collectionRoots.end(),
                    [&](const auto &existing) { return sourcePathKey(existing) == key; });
                if (!exists) collectionRoots.push_back(sourceRoot);
                addSourceOption(sourceRoot);
            }
            std::sort(collectionRoots.begin(), collectionRoots.end(), [&](const auto &a, const auto &b) {
                return sourcePathKey(a) < sourcePathKey(b);
            });
        }
        std::sort(sourceFilterOptions.begin(), sourceFilterOptions.end(), [&](const auto &a, const auto &b) {
            return sourcePathKey(a) < sourcePathKey(b);
        });
        ui.CollectionsSourceIndexDirty = false;
        ui.CollectionsSourceIndexLibraryGeneration = g_DemoLibraryUi.LibrarySnapshotGeneration;
    };
    const auto librarySnapshotGeneration = g_DemoLibraryUi.LibrarySnapshotGeneration;
    if (ui.CollectionsSourceIndexDirty ||
        ui.CollectionsSourceIndexLibraryGeneration != librarySnapshotGeneration)
    {
        rebuildCollectionSourceIndex();
        ui.CollectionsSourceIndexDirty = false;
        ui.CollectionsSourceIndexLibraryGeneration = librarySnapshotGeneration;
    }
    auto rootsForCollection = [&](const advancedfx::DemoCollections::Collection &collection)
        -> const std::vector<std::filesystem::path> & {
        static const std::vector<std::filesystem::path> empty;
        const auto found = collectionSourceRoots.find(collection.Id);
        return found == collectionSourceRoots.end() ? empty : found->second;
    };
    auto collectionMatchesSourceFilter = [&](const advancedfx::DemoCollections::Collection &collection) {
        const auto &sourceRoots = rootsForCollection(collection);
        if (ui.SourceFilter.empty()) return true;
        if (ui.SourceFilter == mixedCollectionFilter) return sourceRoots.size() > 1;
        if (ui.SourceFilter == unassignedCollectionFilter) return sourceRoots.empty();
        return sourceRoots.size() == 1 && sourcePathKey(sourceRoots.front()) == sourcePathKey(std::filesystem::u8path(ui.SourceFilter));
    };
    auto automaticCollectionSourceLabel = [&](const advancedfx::DemoCollections::Collection &collection) {
        if (!collection.SourceLabel.empty()) return collection.SourceLabel;
        const auto &sourceRoots = rootsForCollection(collection);
        if (sourceRoots.empty()) return std::string("Unassigned");
        if (sourceRoots.size() > 1) return std::string("Mixed sources");
        return DemoLibraryUniqueSourceFolderLabel(sourceRoots.front(), sourceFilterOptions);
    };
    const DemoBookmarkListEntry *selectedBookmark = nullptr;
    if (g_DemoLibraryUi.SelectedBookmarkResult >= 0 &&
        static_cast<std::size_t>(g_DemoLibraryUi.SelectedBookmarkResult) < g_DemoLibraryUi.BookmarkResults.size())
    {
        const auto &candidate = g_DemoLibraryUi.BookmarkResults[static_cast<std::size_t>(g_DemoLibraryUi.SelectedBookmarkResult)];
        if (DemoBookmarkResultMatchesSelection(candidate, g_DemoLibraryUi))
            selectedBookmark = &candidate;
    }
    auto collectionMapForFile = [&](const std::filesystem::path &file) -> std::string {
        const auto key = DemoBookmarkEditorKey(file);
        for (const auto &entry : entries)
            if (DemoBookmarkEditorKey(entry.File) == key)
                return entry.Map;
        return std::string();
    };
    const bool havePlayingDemo = context.IsPlayingDemo && context.IsPlayingDemo() &&
        !context.Sequencer.PlaybackFile.empty();
    int activePlayheadTick = -1;
    const bool haveActivePlayheadTick = havePlayingDemo && GetCurrentDemoTick(activePlayheadTick) &&
        activePlayheadTick >= 0;
    if (ui.SelectedCollectionId && std::none_of(collections.begin(), collections.end(), [&](const auto &c) {
            return c.Id == ui.SelectedCollectionId;
        }))
    {
        ui.SelectedCollectionId = 0;
        ui.SelectedReferenceId = 0;
        ui.EditCollectionId = 0;
        ui.EditReferenceId = 0;
    }
    auto drawCurationHeading = [&](const char *label) {
        const ImVec2 marker = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(
            marker, ImVec2(marker.x + 3.0f, marker.y + ImGui::GetTextLineHeight()),
            ImGui::GetColorU32(curationAccent), 1.5f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 9.0f);
        ImGui::TextUnformatted(label);
    };
    drawCurationHeading("CURATION WORKSPACE");
    ImGui::SameLine();
    TextSecondary("Build reusable groups of demos and moments");
    ImGui::Separator();
    TextSecondary("References keep their source identity; moments support single ticks or ranges.");
    ImGui::SameLine();
    DrawDemoLibraryHint("Collections are stored independently of indexed .didx files. A reference keeps its full demo path and source-folder identity, so identical filenames from different installations remain distinct. Moments may be single ticks or inclusive in/out ranges.");

    std::string sourceFilterLabel = "All source folders";
    if (ui.SourceFilter == mixedCollectionFilter) sourceFilterLabel = "Mixed sources";
    else if (ui.SourceFilter == unassignedCollectionFilter) sourceFilterLabel = "Unassigned";
    else if (!ui.SourceFilter.empty())
    {
        const auto selectedRoot = std::find_if(sourceFilterOptions.begin(), sourceFilterOptions.end(), [&](const auto &root) {
            return sourcePathKey(root) == sourcePathKey(std::filesystem::u8path(ui.SourceFilter));
        });
        sourceFilterLabel = selectedRoot == sourceFilterOptions.end()
            ? "Unavailable source folder" : DemoLibraryUniqueSourceFolderLabel(*selectedRoot, sourceFilterOptions);
    }
    TextSecondary("Show collections from");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(260.0f);
    if (ImGui::BeginCombo("##collection_source_filter", sourceFilterLabel.c_str()))
    {
        if (ImGui::Selectable("All source folders", ui.SourceFilter.empty()))
        {
            ui.SourceFilter.clear();
            ui.SelectedReferenceId = 0;
            ui.EditReferenceId = 0;
        }
        for (const auto &sourceRoot : sourceFilterOptions)
        {
            const auto sourceKey = sourcePathKey(sourceRoot);
            const bool selected = !ui.SourceFilter.empty() &&
                ui.SourceFilter != mixedCollectionFilter && ui.SourceFilter != unassignedCollectionFilter &&
                sourcePathKey(std::filesystem::u8path(ui.SourceFilter)) == sourceKey;
            const auto label = DemoLibraryUniqueSourceFolderLabel(sourceRoot, sourceFilterOptions);
            if (ImGui::Selectable(label.c_str(), selected))
            {
                ui.SourceFilter = sourceRoot.u8string();
                ui.SelectedReferenceId = 0;
                ui.EditReferenceId = 0;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        const bool haveMixed = std::any_of(collections.begin(), collections.end(), [&](const auto &collection) {
            return rootsForCollection(collection).size() > 1;
        });
        const bool haveUnassigned = std::any_of(collections.begin(), collections.end(), [&](const auto &collection) {
            return rootsForCollection(collection).empty();
        });
        if (haveMixed)
        {
            ImGui::Separator();
            if (ImGui::Selectable("Mixed sources", ui.SourceFilter == mixedCollectionFilter))
            {
                ui.SourceFilter = mixedCollectionFilter;
                ui.SelectedReferenceId = 0;
                ui.EditReferenceId = 0;
            }
        }
        if (haveUnassigned && ImGui::Selectable("Unassigned", ui.SourceFilter == unassignedCollectionFilter))
        {
            ui.SourceFilter = unassignedCollectionFilter;
            ui.SelectedReferenceId = 0;
            ui.EditReferenceId = 0;
        }
        ImGui::EndCombo();
    }
    const auto selectedVisibleCollection = std::find_if(collections.begin(), collections.end(), [&](const auto &collection) {
        return collection.Id == ui.SelectedCollectionId && collectionMatchesSourceFilter(collection);
    });
    if (selectedVisibleCollection == collections.end())
    {
        const auto firstVisible = std::find_if(collections.begin(), collections.end(), collectionMatchesSourceFilter);
        ui.SelectedCollectionId = firstVisible == collections.end() ? 0 : firstVisible->Id;
        ui.SelectedReferenceId = 0;
        ui.EditCollectionId = 0;
        ui.EditReferenceId = 0;
    }
    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##new_collection_name", "New collection name...", ui.CreateName, sizeof(ui.CreateName));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(115.0f);
    pushCurationButtonStyle();
    const bool createCollectionPressed = ImGui::Button("Create collection");
    ImGui::PopStyleColor(3);
    if (createCollectionPressed && ui.CreateName[0])
    {
        std::uint64_t id = 0;
        std::string error;
        std::filesystem::path initialSourceRoot;
        const bool specialSourceFilter = ui.SourceFilter == mixedCollectionFilter ||
            ui.SourceFilter == unassignedCollectionFilter;
        if (!ui.SourceFilter.empty() && !specialSourceFilter)
            initialSourceRoot = std::filesystem::u8path(ui.SourceFilter);
        else if (!specialSourceFilter && selectedSearchResult)
            initialSourceRoot = selectedSearchResult->SourceRoot;
        else if (!specialSourceFilter && selectedBookmark)
            initialSourceRoot = selectedBookmark->SourceRoot;
        else if (!specialSourceFilter && !g_DemoLibraryUi.SearchSourceRoot.empty())
            initialSourceRoot = g_DemoLibraryUi.SearchSourceRoot;
        else if (!specialSourceFilter && !g_DemoLibraryUi.BookmarkSourceRoot.empty())
            initialSourceRoot = g_DemoLibraryUi.BookmarkSourceRoot;
        else if (!specialSourceFilter && havePlayingDemo)
            initialSourceRoot = DemoCollectionSourceRoot(context.Sequencer.PlaybackFile, roots);
        if (g_DemoCollections.CreateCollection(ui.CreateName, ui.CreateDescription,
                initialSourceRoot, &id, &error))
        {
            ui.SelectedCollectionId = id;
            ui.SelectedReferenceId = 0;
            ui.EditCollectionId = 0;
            ui.EditReferenceId = 0;
            ui.CreateName[0] = 0;
            ui.CreateDescription[0] = 0;
            ui.Status = "Collection created.";
            collections = g_DemoCollections.Collections();
            rebuildCollectionSourceIndex();
            if (ui.SourceFilter == mixedCollectionFilter && initialSourceRoot.empty())
            {
                ui.SourceFilter = unassignedCollectionFilter;
                ui.Status = "Collection created without a source folder; switched the view to Unassigned.";
            }
        }
        else ui.Status = error;
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##new_collection_description", "Optional collection description...",
        ui.CreateDescription, sizeof(ui.CreateDescription));
    if (ImGui::SmallButton("Refresh collection list"))
    {
        ui.CollectionsCache = g_DemoCollections.Collections();
        ui.CollectionsLoaded = true;
        ui.CollectionsSourceIndexDirty = true;
        ui.EditCollectionId = 0;
        ui.EditReferenceId = 0;
        ui.Status = "Collection list refreshed.";
    }

    const ImVec4 sourceLabelTextColor(0.64f, 0.77f, 0.89f, 1.0f);
    const ImVec4 sourceLabelBackground(0.25f, 0.39f, 0.53f, 0.30f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.075f, 0.080f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.18f, 0.27f, 0.28f, 0.82f));
    ImGui::PushStyleColor(ImGuiCol_Header, curationHeader);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, curationHeaderHovered);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, curationHeaderActive);
    if (ImGui::BeginChild("demo_collections_list", ImVec2(0.0f, 158.0f), true))
    {
        if (collections.empty())
            TextSecondary("No collections yet. Create one above to start saving demos and moments.");
        else
        {
            const auto visibleCount = static_cast<std::size_t>(std::count_if(
                collections.begin(), collections.end(), collectionMatchesSourceFilter));
            if (!visibleCount)
                TextSecondary("No collections match this source-folder filter.");
        }
        for (const auto &collection : collections)
        {
            if (!collectionMatchesSourceFilter(collection)) continue;
            const auto collectionIdLabel = std::to_string(collection.Id);
            ImGui::PushID(collectionIdLabel.c_str());
            const bool selected = ui.SelectedCollectionId == collection.Id;
            const bool clicked = ImGui::Selectable("##collection_row", selected,
                0, ImVec2(0.0f, 48.0f));
            const bool rowHovered = ImGui::IsItemHovered();
            const ImVec2 rowMin = ImGui::GetItemRectMin();
            const ImVec2 rowMax = ImGui::GetItemRectMax();
            ImDrawList *drawList = ImGui::GetWindowDrawList();
            if (selected)
                drawList->AddRectFilled(ImVec2(rowMin.x + 1.0f, rowMin.y + 4.0f),
                    ImVec2(rowMin.x + 4.0f, rowMax.y - 4.0f), ImGui::GetColorU32(curationAccent), 1.5f);

            const std::string sourceLabel = automaticCollectionSourceLabel(collection);
            const ImVec2 sourceSize = ImGui::CalcTextSize(sourceLabel.c_str());
            const float badgeX = rowMin.x + 12.0f;
            const float badgeY = rowMin.y + 6.0f;
            const ImVec2 badgeMin(badgeX, badgeY);
            const ImVec2 badgeMax(badgeX + sourceSize.x + 12.0f, badgeY + 17.0f);
            drawList->AddRectFilled(badgeMin, badgeMax, ImGui::GetColorU32(sourceLabelBackground), 3.0f);
            drawList->AddText(ImVec2(badgeMin.x + 6.0f, badgeMin.y + 1.0f),
                ImGui::GetColorU32(sourceLabelTextColor), sourceLabel.c_str());

            const char *countLabel = collection.References.size() == 1 ? "1 reference" : nullptr;
            const std::string countText = countLabel ? countLabel
                : std::to_string(collection.References.size()) + " references";
            const ImVec2 countSize = ImGui::CalcTextSize(countText.c_str());
            const ImVec2 countMin(rowMax.x - countSize.x - 18.0f, rowMin.y + 7.0f);
            const ImVec2 countBadgeMin(countMin.x - 5.0f, rowMin.y + 5.0f);
            const ImVec2 countBadgeMax(rowMax.x - 7.0f, rowMin.y + 23.0f);
            drawList->AddRectFilled(countBadgeMin, countBadgeMax, IM_COL32(68, 82, 87, 150), 4.0f);
            drawList->AddText(countMin, ImGui::GetColorU32(ImGuiCol_TextDisabled), countText.c_str());

            const float nameX = badgeMax.x + 8.0f;
            const float titleRight = countBadgeMin.x - 8.0f;
            drawList->PushClipRect(ImVec2(nameX, rowMin.y + 3.0f),
                ImVec2((std::max)(nameX, titleRight), rowMin.y + 25.0f), true);
            drawList->AddText(ImVec2(nameX, rowMin.y + 6.0f),
                ImGui::GetColorU32(ImGuiCol_Text), collection.Name.c_str());
            drawList->PopClipRect();

            if (!collection.Description.empty())
            {
                const auto description = DemoCollectionTruncateUtf8(collection.Description, 1024);
                drawList->PushClipRect(ImVec2(rowMin.x + 12.0f, rowMin.y + 25.0f),
                    ImVec2(rowMax.x - 10.0f, rowMax.y - 2.0f), true);
                drawList->AddText(ImVec2(rowMin.x + 12.0f, rowMin.y + 28.0f),
                    ImGui::GetColorU32(ImGuiCol_TextDisabled), description.c_str());
                drawList->PopClipRect();
            }
            drawList->AddLine(ImVec2(rowMin.x + 9.0f, rowMax.y),
                ImVec2(rowMax.x - 9.0f, rowMax.y), IM_COL32(92, 108, 116, 75));
            if (clicked)
            {
                ui.SelectedCollectionId = collection.Id;
                ui.SelectedReferenceId = 0;
                ui.EditReferenceId = 0;
                ui.EditCollectionId = 0;
            }
            if (rowHovered)
            {
                ImGui::SetTooltip("Source label: %s\nActual source folders are determined from the references.\n%s",
                    sourceLabel.c_str(), collection.Description.c_str());
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(5);

    auto selectedCollection = std::find_if(collections.begin(), collections.end(), [&](const auto &c) {
        return c.Id == ui.SelectedCollectionId && collectionMatchesSourceFilter(c);
    });
    if (selectedCollection != collections.end())
    {
        if (ui.EditCollectionId != selectedCollection->Id)
        {
            ui.EditCollectionId = selectedCollection->Id;
            std::snprintf(ui.CollectionName, sizeof(ui.CollectionName), "%s", selectedCollection->Name.c_str());
            std::snprintf(ui.CollectionDescription, sizeof(ui.CollectionDescription), "%s", selectedCollection->Description.c_str());
            std::snprintf(ui.CollectionSourceLabel, sizeof(ui.CollectionSourceLabel), "%s", selectedCollection->SourceLabel.c_str());
        }
        ImGui::Separator();
        drawCurationHeading("COLLECTION");
        ImGui::SameLine();
        ImGui::TextUnformatted(selectedCollection->Name.c_str());
        ImGui::SetNextItemWidth(300.0f);
        ImGui::InputText("Collection name", ui.CollectionName, sizeof(ui.CollectionName));
        ImGui::InputTextMultiline("Description", ui.CollectionDescription, sizeof(ui.CollectionDescription), ImVec2(-1.0f, 48.0f));
        ImGui::SetNextItemWidth(300.0f);
        const auto automaticSourceLabel = [&]() {
            const auto &sourceRoots = rootsForCollection(*selectedCollection);
            if (sourceRoots.empty()) return std::string("Unassigned");
            if (sourceRoots.size() > 1) return std::string("Mixed sources");
            return DemoLibraryUniqueSourceFolderLabel(sourceRoots.front(), sourceFilterOptions);
        }();
        ImGui::InputTextWithHint("Source label", automaticSourceLabel.c_str(),
            ui.CollectionSourceLabel, sizeof(ui.CollectionSourceLabel));
        ImGui::SameLine();
        if (ImGui::SmallButton("Use automatic")) ui.CollectionSourceLabel[0] = 0;
        TextSecondary("Leave blank to use the source folder automatically. This label never changes folder identity or filtering.");
        if (ImGui::Button("Save collection details"))
        {
            std::string error;
            if (g_DemoCollections.UpdateCollection(selectedCollection->Id, ui.CollectionName,
                    ui.CollectionDescription, ui.CollectionSourceLabel, &error))
            {
                ui.Status = "Collection details saved.";
                collections = g_DemoCollections.Collections();
                rebuildCollectionSourceIndex();
                selectedCollection = std::find_if(collections.begin(), collections.end(), [&](const auto &c) {
                    return c.Id == ui.SelectedCollectionId && collectionMatchesSourceFilter(c);
                });
            }
            else ui.Status = error;
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete collection...")) ImGui::OpenPopup("Delete demo collection");
        if (ImGui::BeginPopupModal("Delete demo collection", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::TextWrapped("Delete this collection and all of its references? The original demos, TF2 bookmarks, and event caches will not be touched.");
            if (ImGui::Button("Delete collection"))
            {
                std::string error;
                if (g_DemoCollections.DeleteCollection(ui.SelectedCollectionId, &error))
                {
                    ui.Status = "Collection deleted. Source demos and bookmarks were not changed.";
                    ui.SelectedCollectionId = ui.SelectedReferenceId = 0;
                    ui.EditCollectionId = ui.EditReferenceId = 0;
                    collections = g_DemoCollections.Collections();
                    rebuildCollectionSourceIndex();
                }
                else ui.Status = error;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        // Refresh the selected collection pointer after any collection-level mutation.
        selectedCollection = std::find_if(collections.begin(), collections.end(), [&](const auto &c) {
            return c.Id == ui.SelectedCollectionId && collectionMatchesSourceFilter(c);
        });
    }

    ImGui::Separator();
    drawCurationHeading("ADD REFERENCES");
    ImGui::BeginDisabled(selectedCollection == collections.end());
    ImGui::BeginDisabled(selectedSearchResult == nullptr);
    pushCurationButtonStyle();
    const bool addSelectedEventPressed = ImGui::Button("Add selected event as moment");
    ImGui::PopStyleColor(3);
    if (addSelectedEventPressed && selectedSearchResult)
    {
        AddDemoCollectionReference(ui.SelectedCollectionId, selectedSearchResult->File,
            selectedSearchResult->SourceRoot, advancedfx::DemoCollections::ReferenceKind::Moment,
            advancedfx::DemoCollections::ReferenceOrigin::IndexedEvent, selectedSearchResult->EventTick(),
            ui.NewMomentEndTick, DemoLibraryEventDisplayName(selectedSearchResult->EventName()) +
                " - " + selectedSearchResult->DisplaySummary(),
            selectedSearchResult->Map, selectedSearchResult->TotalTicks, selectedSearchResult->Interval);
        ui.NewMomentEndTick = -1;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(selectedBookmark == nullptr);
    pushCurationButtonStyle();
    const bool addSelectedBookmarkPressed = ImGui::Button("Add selected bookmark as moment");
    ImGui::PopStyleColor(3);
    if (addSelectedBookmarkPressed && selectedBookmark)
    {
        AddDemoCollectionReference(ui.SelectedCollectionId, selectedBookmark->DemoFile,
            selectedBookmark->SourceRoot,
            advancedfx::DemoCollections::ReferenceKind::Moment,
            advancedfx::DemoCollections::ReferenceOrigin::NativeBookmark,
            selectedBookmark->Tick, ui.NewMomentEndTick, selectedBookmark->Label,
            collectionMapForFile(selectedBookmark->DemoFile), 0, 0.0);
        ui.NewMomentEndTick = -1;
    }
    ImGui::EndDisabled();
    ImGui::SetNextItemWidth(150.0f);
    ImGui::InputInt("Moment out tick (-1 = point)", &ui.NewMomentEndTick);
    if (ui.NewMomentEndTick < -1) ui.NewMomentEndTick = -1;
    ImGui::BeginDisabled(!haveActivePlayheadTick);
    pushCurationButtonStyle();
    const bool addPlayheadPressed = ImGui::Button("Add active playhead as moment");
    ImGui::PopStyleColor(3);
    if (addPlayheadPressed)
    {
        const auto file = context.Sequencer.PlaybackFile;
        AddDemoCollectionReference(ui.SelectedCollectionId, file,
            DemoCollectionSourceRoot(file, roots), advancedfx::DemoCollections::ReferenceKind::Moment,
            advancedfx::DemoCollections::ReferenceOrigin::Playhead, activePlayheadTick, ui.NewMomentEndTick,
            "Playhead moment at tick " + std::to_string(activePlayheadTick),
            TimelineMatchesDemo(context) ? context.Sequencer.Index.Map : collectionMapForFile(file),
            TimelineMatchesDemo(context) ? context.Sequencer.Index.TotalTicks : 0,
            TimelineMatchesDemo(context) ? context.Sequencer.Index.Interval : 0.0);
        ui.NewMomentEndTick = -1;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(selectedSearchResult == nullptr);
    if (ImGui::Button("Add full demo from selected event") && selectedSearchResult)
        AddDemoCollectionReference(ui.SelectedCollectionId, selectedSearchResult->File,
            selectedSearchResult->SourceRoot, advancedfx::DemoCollections::ReferenceKind::Demo,
            advancedfx::DemoCollections::ReferenceOrigin::IndexedEvent, -1, -1,
            selectedSearchResult->File.filename().u8string(), selectedSearchResult->Map,
            selectedSearchResult->TotalTicks, selectedSearchResult->Interval);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(selectedBookmark == nullptr);
    if (ImGui::Button("Add full demo from selected bookmark") && selectedBookmark)
        AddDemoCollectionReference(ui.SelectedCollectionId, selectedBookmark->DemoFile,
            selectedBookmark->SourceRoot, advancedfx::DemoCollections::ReferenceKind::Demo,
            advancedfx::DemoCollections::ReferenceOrigin::NativeBookmark, -1, -1,
            selectedBookmark->DemoFile.filename().u8string(), collectionMapForFile(selectedBookmark->DemoFile), 0, 0.0);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!havePlayingDemo);
    if (ImGui::Button("Add playing demo"))
    {
        const auto file = context.Sequencer.PlaybackFile;
        AddDemoCollectionReference(ui.SelectedCollectionId, file,
            DemoCollectionSourceRoot(file, roots), advancedfx::DemoCollections::ReferenceKind::Demo,
            advancedfx::DemoCollections::ReferenceOrigin::Playhead, -1, -1,
            file.filename().u8string(),
            TimelineMatchesDemo(context) ? context.Sequencer.Index.Map : collectionMapForFile(file),
            TimelineMatchesDemo(context) ? context.Sequencer.Index.TotalTicks : 0,
            TimelineMatchesDemo(context) ? context.Sequencer.Index.Interval : 0.0);
    }
    ImGui::EndDisabled();
    if (ImGui::Button("Browse for demo file..."))
    {
        addDemoDialog.SetTitle("Add demo to collection");
        addDemoDialog.SetTypeFilters({".dem"});
        if (!context.OverlayPaths.demoDir.empty()) addDemoDialog.SetDirectory(context.OverlayPaths.demoDir);
        addDemoDialog.Open();
    }
    addDemoDialog.Display();
    if (addDemoDialog.HasSelected())
    {
        const auto file = addDemoDialog.GetSelected();
        AddDemoCollectionReference(ui.SelectedCollectionId, file,
            DemoCollectionSourceRoot(file, roots), advancedfx::DemoCollections::ReferenceKind::Demo,
            advancedfx::DemoCollections::ReferenceOrigin::Manual, -1, -1,
            file.filename().u8string(), std::string(), 0, 0.0);
        addDemoDialog.ClearSelected();
    }
    ImGui::EndDisabled();

    // Refresh the cached snapshot only after an action changed persistent data.
    if (!ui.CollectionsLoaded)
    {
        collections = g_DemoCollections.Collections();
        ui.CollectionsLoaded = true;
        ui.CollectionsSourceIndexDirty = true;
        rebuildCollectionSourceIndex();
        const auto selectedRoots = collectionSourceRoots.find(ui.SelectedCollectionId);
        if (!ui.SourceFilter.empty() && selectedRoots != collectionSourceRoots.end())
        {
            const auto &actualRoots = selectedRoots->second;
            if (actualRoots.size() > 1 && ui.SourceFilter != mixedCollectionFilter)
            {
                ui.SourceFilter = mixedCollectionFilter;
                ui.Status = "This collection now contains references from multiple folders; switched the view to Mixed sources.";
            }
            else if (actualRoots.size() == 1 &&
                     (ui.SourceFilter == mixedCollectionFilter || ui.SourceFilter == unassignedCollectionFilter ||
                      sourcePathKey(actualRoots.front()) != sourcePathKey(std::filesystem::u8path(ui.SourceFilter))))
            {
                ui.SourceFilter = actualRoots.front().u8string();
                ui.Status = "This collection's references now belong to a different source folder; updated the view filter.";
            }
            else if (actualRoots.empty() && ui.SourceFilter != unassignedCollectionFilter)
            {
                ui.SourceFilter = unassignedCollectionFilter;
                ui.Status = "This collection no longer has source-folder references; switched the view to Unassigned.";
            }
        }
    }
    selectedCollection = std::find_if(collections.begin(), collections.end(), [&](const auto &c) {
        return c.Id == ui.SelectedCollectionId && collectionMatchesSourceFilter(c);
    });
    if (selectedCollection != collections.end())
    {
        ImGui::Separator();
        drawCurationHeading("REFERENCES");
        ImGui::SameLine();
        TextSecondary("%zu items", selectedCollection->References.size());
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.075f, 0.080f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.18f, 0.27f, 0.28f, 0.82f));
        ImGui::PushStyleColor(ImGuiCol_Header, curationHeader);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, curationHeaderHovered);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, curationHeaderActive);
        if (ImGui::BeginChild("demo_collection_references", ImVec2(0.0f, 214.0f), true))
        {
            if (selectedCollection->References.empty())
                TextSecondary("This collection is empty. Add a demo, event moment, bookmark, or playhead moment above.");
            ImGuiListClipper referenceClipper;
            referenceClipper.Begin(static_cast<int>(selectedCollection->References.size()), 72.0f);
            while (referenceClipper.Step())
                for (int itemIndex = referenceClipper.DisplayStart; itemIndex < referenceClipper.DisplayEnd; ++itemIndex)
                {
                    auto &reference = selectedCollection->References[static_cast<std::size_t>(itemIndex)];
                    const auto referenceIdLabel = std::to_string(reference.Id);
                    ImGui::PushID(referenceIdLabel.c_str());
                    const auto referenceFileStatus = advancedfx::DemoCollections::InspectFile(reference);
                    const bool selected = ui.SelectedReferenceId == reference.Id;
                    const bool isDemo = reference.Kind == advancedfx::DemoCollections::ReferenceKind::Demo;
                    const ImVec4 kindColor = isDemo ? demoReferenceColor : momentReferenceColor;
                    ImGui::SetNextItemAllowOverlap();
                    const bool clicked = ImGui::Selectable("##reference_row", selected,
                        0, ImVec2(0.0f, 72.0f));
                    const bool rowHovered = ImGui::IsItemHovered();
                    bool starHoveredAny = false;
                    const ImVec2 rowMin = ImGui::GetItemRectMin();
                    const ImVec2 rowMax = ImGui::GetItemRectMax();
                    const ImVec2 rowCursorAfterSelectable = ImGui::GetCursorScreenPos();
                    ImDrawList *drawList = ImGui::GetWindowDrawList();

                    const ImVec4 rowAccent = !referenceFileStatus.Exists ? missingReferenceColor
                        : referenceFileStatus.Changed ? changedReferenceColor
                        : selected ? curationAccent : kindColor;
                    drawList->AddRectFilled(ImVec2(rowMin.x + 1.0f, rowMin.y + 4.0f),
                        ImVec2(rowMin.x + 4.0f, rowMax.y - 4.0f), ImGui::GetColorU32(rowAccent), 1.5f);

                    const char *kindLabel = isDemo ? "DEMO" : "MOMENT";
                    const ImVec2 kindSize = ImGui::CalcTextSize(kindLabel);
                    const ImVec2 pillMin(rowMin.x + 10.0f, rowMin.y + 6.0f);
                    const ImVec2 pillMax(pillMin.x + kindSize.x + 12.0f, pillMin.y + 17.0f);
                    ImVec4 pillBackground = kindColor;
                    pillBackground.w = 0.20f;
                    drawList->AddRectFilled(pillMin, pillMax, ImGui::GetColorU32(pillBackground), 3.0f);
                    drawList->AddText(ImVec2(pillMin.x + 6.0f, pillMin.y + 1.0f),
                        ImGui::GetColorU32(kindColor), kindLabel);

                    const std::string title = reference.Title.empty() ? reference.DemoName : reference.Title;
                    const float titleX = pillMax.x + 9.0f;
                    const char *statusLabel = !referenceFileStatus.Exists ? "MISSING"
                        : referenceFileStatus.Changed ? "CHANGED" : nullptr;
                    const ImVec2 statusSize = statusLabel ? ImGui::CalcTextSize(statusLabel) : ImVec2(0.0f, 0.0f);

                    // Five fixed hit targets make ratings editable directly from the list.
                    constexpr float starButtonWidth = 14.0f;
                    constexpr float starGap = 2.0f;
                    constexpr float starGroupWidth = starButtonWidth * 5.0f + starGap * 4.0f;
                    const float starStartX = rowMax.x - starGroupWidth - 10.0f;
                    for (int starIndex = 0; starIndex < 5; ++starIndex)
                    {
                        const float starX = starStartX + float(starIndex) * (starButtonWidth + starGap);
                        ImGui::SetCursorScreenPos(ImVec2(starX, rowMin.y + 5.0f));
                        char starId[24] = {};
                        std::snprintf(starId, sizeof(starId), "##rating_star_%d", starIndex);
                        const bool starPressed = ImGui::InvisibleButton(starId, ImVec2(starButtonWidth, 17.0f));
                        const bool starHovered = ImGui::IsItemHovered();
                        starHoveredAny = starHoveredAny || starHovered;
                        const bool filled = starIndex < reference.Rating;
                        const ImU32 starColor = filled
                            ? ImGui::GetColorU32(ratingColor)
                            : ImGui::GetColorU32(ImVec4(0.57f, 0.66f, 0.68f, 0.46f));
                        DrawDemoCollectionRatingStar(drawList,
                            ImVec2(starX + starButtonWidth * 0.5f, rowMin.y + 13.0f),
                            5.7f, filled, starColor);
                        if (starHovered)
                            ImGui::SetTooltip("Set rating to %d star%s", starIndex + 1, starIndex == 0 ? "" : "s");
                        if (starPressed)
                        {
                            auto ratedReference = reference;
                            ratedReference.Rating = starIndex + 1;
                            std::string error;
                            if (g_DemoCollections.UpdateReference(selectedCollection->Id, ratedReference, &error))
                            {
                                reference.Rating = ratedReference.Rating;
                                ui.SelectedReferenceId = reference.Id;
                                ui.EditReferenceId = 0;
                                ui.CollectionsLoaded = false;
                                ui.CollectionsSourceIndexDirty = true;
                                ui.Status = "Reference rating saved.";
                            }
                            else ui.Status = error;
                        }
                    }
                    // Restore the row's normal layout cursor after placing the inline star controls.
                    ImGui::SetCursorScreenPos(rowCursorAfterSelectable);

                    const float statusRight = starStartX - 7.0f;
                    const float titleRight = statusLabel ? statusRight - statusSize.x - 8.0f : statusRight;
                    drawList->PushClipRect(ImVec2(titleX, rowMin.y),
                        ImVec2((std::max)(titleX, titleRight), rowMin.y + 25.0f), true);
                    drawList->AddText(ImVec2(titleX, rowMin.y + 6.0f),
                        ImGui::GetColorU32(ImGuiCol_Text), title.c_str());
                    drawList->PopClipRect();
                    if (statusLabel)
                    {
                        const ImVec4 statusColor = !referenceFileStatus.Exists ? missingReferenceColor : changedReferenceColor;
                        drawList->AddText(ImVec2(statusRight - statusSize.x, rowMin.y + 6.0f),
                            ImGui::GetColorU32(statusColor), statusLabel);
                    }

                    // Notes are the secondary line beneath the reference title.
                    if (!reference.Note.empty())
                    {
                        std::string notePreview = DemoCollectionTruncateUtf8(reference.Note, 1024);
                        drawList->PushClipRect(ImVec2(rowMin.x + 12.0f, rowMin.y + 24.0f),
                            ImVec2(rowMax.x - 10.0f, rowMin.y + 45.0f), true);
                        drawList->AddText(ImVec2(rowMin.x + 12.0f, rowMin.y + 27.0f),
                            ImGui::GetColorU32(ImGuiCol_TextDisabled), notePreview.c_str());
                        drawList->PopClipRect();
                    }

                    // Tick/map/demo metadata remains on a separate, lower-contrast line.
                    const float metaY = rowMin.y + 51.0f;
                    float metaX = rowMin.x + 12.0f;
                    const float metadataRight = rowMax.x - 10.0f;
                    std::string timingText = isDemo ? "Entire demo" : "Tick " + std::to_string(reference.StartTick);
                    if (!isDemo && reference.EndTick >= 0)
                        timingText += " - " + std::to_string(reference.EndTick);
                    const ImVec2 timingSize = ImGui::CalcTextSize(timingText.c_str());
                    if (metadataRight > metaX)
                    {
                        drawList->PushClipRect(ImVec2(metaX, rowMin.y + 47.0f),
                            ImVec2(metadataRight, rowMax.y), true);
                        drawList->AddText(ImVec2(metaX, metaY), ImGui::GetColorU32(kindColor), timingText.c_str());
                        drawList->PopClipRect();
                    }
                    metaX += timingSize.x + 12.0f;
                    if (!reference.Map.empty() && metaX < metadataRight)
                    {
                        const std::string mapLabel = "Map: " + reference.Map;
                        const ImVec2 mapSize = ImGui::CalcTextSize(mapLabel.c_str());
                        drawList->PushClipRect(ImVec2(metaX, rowMin.y + 47.0f),
                            ImVec2(metadataRight, rowMax.y), true);
                        drawList->AddText(ImVec2(metaX, metaY), ImGui::GetColorU32(mapTextColor), mapLabel.c_str());
                        drawList->PopClipRect();
                        metaX += mapSize.x + 12.0f;
                    }
                    const std::string fileLabel = reference.DemoName.empty()
                        ? reference.DemoFile.filename().u8string() : reference.DemoName;
                    if (!fileLabel.empty() && fileLabel != title && metaX < metadataRight)
                    {
                        drawList->PushClipRect(ImVec2(metaX, rowMin.y + 47.0f),
                            ImVec2(metadataRight, rowMax.y), true);
                        drawList->AddText(ImVec2(metaX, metaY),
                            ImGui::GetColorU32(ImGuiCol_TextDisabled), fileLabel.c_str());
                        drawList->PopClipRect();
                    }

                    drawList->AddLine(ImVec2(rowMin.x + 9.0f, rowMax.y),
                        ImVec2(rowMax.x - 9.0f, rowMax.y), IM_COL32(92, 108, 116, 75));

                    if (clicked)
                    {
                        ui.SelectedReferenceId = reference.Id;
                        ui.EditReferenceId = 0;
                    }
                    if (rowHovered && !starHoveredAny)
                        ImGui::SetTooltip("%s\nSource folder: %s\n%s", reference.DemoFile.u8string().c_str(),
                            reference.SourceRoot.u8string().c_str(), reference.Note.c_str());
                    ImGui::PopID();
                }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(5);

        auto selectedReference = std::find_if(selectedCollection->References.begin(), selectedCollection->References.end(),
            [&](const auto &reference) { return reference.Id == ui.SelectedReferenceId; });
        if (selectedReference == selectedCollection->References.end() && ui.SelectedReferenceId)
        {
            ui.SelectedReferenceId = 0;
            ui.EditReferenceId = 0;
        }
        if (selectedReference != selectedCollection->References.end())
        {
            if (ui.EditReferenceId != selectedReference->Id)
            {
                ui.EditReferenceId = selectedReference->Id;
                std::snprintf(ui.ReferenceTitle, sizeof(ui.ReferenceTitle), "%s", selectedReference->Title.c_str());
                std::snprintf(ui.ReferenceNote, sizeof(ui.ReferenceNote), "%s", selectedReference->Note.c_str());
                ui.ReferenceStartTick = selectedReference->StartTick;
                ui.ReferenceEndTick = selectedReference->EndTick;
                ui.ReferenceRating = selectedReference->Rating;
            }
            ImGui::Separator();
            drawCurationHeading("REFERENCE DETAILS");
            TextSecondary("Source demo: %s", selectedReference->DemoFile.u8string().c_str());
            TextSecondary("Source folder: %s", selectedReference->SourceRoot.u8string().c_str());
            const auto sourceStatus = advancedfx::DemoCollections::InspectFile(*selectedReference);
            if (!sourceStatus.Exists)
                ImGui::TextColored(ImVec4(1.0f, 0.48f, 0.38f, 1.0f), "%s. Locate the demo to repair this reference.", sourceStatus.Message.c_str());
            else if (sourceStatus.Changed)
                ImGui::TextColored(ImVec4(1.0f, 0.76f, 0.36f, 1.0f), "%s. The path still resolves, but its file fingerprint differs.", sourceStatus.Message.c_str());
            else
                TextSecondary("%s", sourceStatus.Message.c_str());

            ImGui::SetNextItemWidth(300.0f);
            ImGui::InputText("Reference title", ui.ReferenceTitle, sizeof(ui.ReferenceTitle));
            ImGui::InputTextMultiline("Description / notes", ui.ReferenceNote, sizeof(ui.ReferenceNote), ImVec2(-1.0f, 64.0f));
            ImGui::SliderInt("Rating (0 = unrated)", &ui.ReferenceRating, 0, 5);
            if (selectedReference->Kind == advancedfx::DemoCollections::ReferenceKind::Moment)
            {
                ImGui::SetNextItemWidth(130.0f);
                ImGui::InputInt("In tick", &ui.ReferenceStartTick);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(130.0f);
                ImGui::InputInt("Out tick (-1 = point)", &ui.ReferenceEndTick);
                TextSecondary("Ranges are inclusive. Open and seek moves to In; Out remains a curation boundary.");
                if (selectedReference->TotalTicks > 0 && ui.ReferenceEndTick >= selectedReference->TotalTicks)
                    ImGui::TextColored(ImVec4(1.0f, 0.76f, 0.36f, 1.0f),
                        "The out tick is beyond the cached demo length (%d ticks).", selectedReference->TotalTicks);
            }
            if (ImGui::Button("Save reference details"))
            {
                auto edited = *selectedReference;
                edited.Title = ui.ReferenceTitle;
                edited.Note = ui.ReferenceNote;
                edited.Rating = ui.ReferenceRating;
                if (edited.Kind == advancedfx::DemoCollections::ReferenceKind::Moment)
                {
                    edited.StartTick = ui.ReferenceStartTick;
                    edited.EndTick = ui.ReferenceEndTick;
                }
                std::string error;
                if (g_DemoCollections.UpdateReference(selectedCollection->Id, edited, &error))
                {
                    ui.CollectionsLoaded = false;
                    ui.CollectionsSourceIndexDirty = true;
                    ui.Status = "Reference details saved.";
                }
                else ui.Status = error;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!sourceStatus.Exists);
            if (ImGui::Button(selectedReference->Kind == advancedfx::DemoCollections::ReferenceKind::Moment
                                  ? "Open and seek" : "Open demo"))
                OpenDemoCollectionReference(context, *selectedReference);
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Locate / relink source..."))
            {
                ui.RelinkCollectionId = selectedCollection->Id;
                ui.RelinkReferenceId = selectedReference->Id;
                relinkDemoDialog.SetTitle("Locate source demo for collection reference");
                relinkDemoDialog.SetTypeFilters({".dem"});
                relinkDemoDialog.SetDirectory(selectedReference->DemoFile.parent_path());
                relinkDemoDialog.Open();
            }
            if (ImGui::SmallButton("Move up"))
            {
                std::string error;
                if (!g_DemoCollections.MoveReference(selectedCollection->Id, selectedReference->Id, -1, &error)) ui.Status = error;
                else ui.CollectionsLoaded = false;
                ui.CollectionsSourceIndexDirty = true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Move down"))
            {
                std::string error;
                if (!g_DemoCollections.MoveReference(selectedCollection->Id, selectedReference->Id, 1, &error)) ui.Status = error;
                else ui.CollectionsLoaded = false;
                ui.CollectionsSourceIndexDirty = true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove reference...")) ImGui::OpenPopup("Remove collection reference");
            if (ImGui::BeginPopupModal("Remove collection reference", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::TextWrapped("Remove this entry from the collection? The source demo and any native bookmark remain untouched.");
                if (ImGui::Button("Remove reference"))
                {
                    std::string error;
                    if (g_DemoCollections.RemoveReference(selectedCollection->Id, selectedReference->Id, &error))
                    {
                        ui.Status = "Reference removed from the collection.";
                        ui.SelectedReferenceId = 0;
                        ui.EditReferenceId = 0;
                        collections = g_DemoCollections.Collections();
                    }
                    else ui.Status = error;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
        }
        else
        {
            ui.SelectedReferenceId = 0;
            ui.EditReferenceId = 0;
        }
    }
    else if (!collections.empty())
        TextSecondary("Select a collection to browse its references.");

    relinkDemoDialog.Display();
    if (relinkDemoDialog.HasSelected())
    {
        const auto file = relinkDemoDialog.GetSelected();
        const auto root = DemoCollectionSourceRoot(file, roots);
        std::string error;
        if (g_DemoCollections.RelinkReference(ui.RelinkCollectionId, ui.RelinkReferenceId,
                                              file, root, &error))
        {
            ui.Status = "Source demo relinked. The moment tick/range, title, notes, and rating were retained.";
            ui.EditReferenceId = 0;
            ui.CollectionsLoaded = false;
            ui.CollectionsSourceIndexDirty = true;
        }
        else ui.Status = error;
        relinkDemoDialog.ClearSelected();
    }

    if (!g_DemoCollections.Status().empty())
        TextSecondary("Store: %s", g_DemoCollections.Status().c_str());
    if (!ui.Status.empty())
        ImGui::TextWrapped("%s", ui.Status.c_str());
    TextSecondary("Curation data: %s", g_DemoCollections.Directory().u8string().c_str());
}


static bool DrawDemoLibraryAccentHeader(const DemoLibraryOverlayContext &context, const char *label, const ImVec4 &accent,
                                        bool &savedOpen, ImGuiTreeNodeFlags flags)
{
    const ImVec4 header(accent.x * 0.22f, accent.y * 0.22f, accent.z * 0.22f, 0.64f);
    const ImVec4 hovered(accent.x * 0.31f, accent.y * 0.31f, accent.z * 0.31f, 0.78f);
    const ImVec4 active(accent.x * 0.39f, accent.y * 0.39f, accent.z * 0.39f, 0.88f);
    ImGui::PushStyleColor(ImGuiCol_Header, header);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, hovered);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, active);
    ImGui::SetNextItemOpen(savedOpen, ImGuiCond_Always);
    const bool open = ImGui::CollapsingHeader(label, flags);
    if (ImGui::IsItemToggledOpen())
    {
        savedOpen = open;
        ImGui::MarkIniSettingsDirty();
        context.SaveOverlayPreferences();
    }
    ImGui::PopStyleColor(3);

    const ImVec2 minimum = ImGui::GetItemRectMin();
    const ImVec2 maximum = ImGui::GetItemRectMax();
    if (maximum.x > minimum.x && maximum.y > minimum.y)
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(minimum.x + 1.0f, minimum.y + 4.0f),
            ImVec2(minimum.x + 3.5f, maximum.y - 4.0f),
            ImGui::GetColorU32(accent), 1.25f);
    return open;
}

static void DrawDemoLibraryAccentLabel(const char *label, const ImVec4 &accent,
                                      const char *detail = nullptr)
{
    const ImVec2 marker = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(
        marker, ImVec2(marker.x + 3.0f, marker.y + ImGui::GetTextLineHeight()),
        ImGui::GetColorU32(accent), 1.5f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 9.0f);
    ImGui::TextUnformatted(label);
    if (detail && *detail)
    {
        ImGui::SameLine();
        TextSecondary("%s", detail);
    }
    ImGui::Separator();
}

template <typename TEvent>
static void DrawDemoLibrarySelectedEventInspector(const TEvent &event)
{
    const std::string summary = advancedfx::DemoTimeline::DisplaySummary(event);
    ImGui::TextUnformatted(DemoLibraryEventDisplayName(event.Name).c_str());
    TextSecondary("%s", event.Name.c_str());
    ImGui::TextWrapped("%s", summary.c_str());
    ImGui::Separator();
    ImGui::Text("Tick: %d", event.Tick);
    if (!event.EnrichedFields.empty())
    {
        TextSecondary("INTERPRETATION AND CONTEXT");
        for (const auto &field : event.EnrichedFields)
            ImGui::TextWrapped("%s: %s", field.Name.c_str(), field.Value.c_str());
    }
    if (!event.Fields.empty())
    {
        ImGui::Separator();
        TextSecondary("RECORDED GAME-EVENT FIELDS");
        for (const auto &field : event.Fields)
            ImGui::TextWrapped("%s: %s", field.first.c_str(), field.second.c_str());
    }
}

static void RefreshDemoLibraryUiSnapshot(DemoLibraryUiState &ui,
    advancedfx::DemoLibrary::Library &library)
{
    const auto generation = library.CatalogGeneration();
    if (ui.LibrarySnapshotGeneration == generation)
        return;
    // Roots and entries can be large. Copy them only when the catalogue or
    // per-entry indexing selection changes, not on every rendered frame.
    ui.LibrarySnapshotRoots = library.Roots();
    ui.LibrarySnapshotEntries = library.Entries();
    ui.LibrarySnapshotGeneration = generation;
}

static bool BookmarkDemoMatchesPlayback(const DemoLibraryOverlayContext &context,
    const std::filesystem::path &bookmarkFile)
{
    if (!TimelineMatchesDemo(context) || context.Sequencer.PlaybackFile.empty() || bookmarkFile.empty())
        return false;

    // Cache the bookmark-vs-playback canonical path comparison until either
    // selected file changes. Combined with TimelineMatchesDemo's own cached
    // playback/index identity, this keeps the bookmark tab off the filesystem
    // on steady-state frames.
    static std::filesystem::path lastPlaybackPath, lastBookmarkPath;
    static bool identityResolved = false, identityMatches = false;
    if (!identityResolved || lastPlaybackPath != context.Sequencer.PlaybackFile ||
        lastBookmarkPath != bookmarkFile)
    {
        std::error_code playbackError, bookmarkError;
        const auto playback = std::filesystem::weakly_canonical(context.Sequencer.PlaybackFile, playbackError);
        const auto bookmark = std::filesystem::weakly_canonical(bookmarkFile, bookmarkError);
        identityMatches = !playbackError && !bookmarkError && playback == bookmark;
        lastPlaybackPath = context.Sequencer.PlaybackFile;
        lastBookmarkPath = bookmarkFile;
        identityResolved = true;
    }
    return identityMatches;
}

void DrawDemoLibraryTab(const DemoLibraryOverlayContext &context)
{
    ApplyDemoLibraryOverlaySettings(context);
    PollDemoLibrary();
    auto &library = GetDemoLibrary();
    auto &ui = g_DemoLibraryUi;
    const bool searchWorkerActive = ui.SearchWorker.valid() &&
        ui.SearchWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    if (!ui.IndexConfigLoaded)
    {
        ui.IndexConfig = library.GetIndexOptions();
        ui.IndexConfigLoaded = true;
    }
    const ImVec4 demoLibraryAccent(0.40f, 0.69f, 0.91f, 1.0f);
    const ImVec4 bookmarkAccent(0.91f, 0.71f, 0.39f, 1.0f);
    if (!BeginSubTabBar("##demo_library_sections")) return;
    if (ImGui::BeginTabItem("Library"))
    {
    RefreshDemoLibraryUiSnapshot(ui, library);
    const auto &entries = ui.LibrarySnapshotEntries;
    const auto &roots = ui.LibrarySnapshotRoots;

    static ImGui::FileBrowser folderDialog(ImGuiFileBrowserFlags_CloseOnEsc |
                                           ImGuiFileBrowserFlags_EditPathString |
                                           ImGuiFileBrowserFlags_SelectDirectory |
                                           ImGuiFileBrowserFlags_HideRegularFiles);
    static ImGui::FileBrowser relinkFolderDialog(ImGuiFileBrowserFlags_CloseOnEsc |
                                                   ImGuiFileBrowserFlags_EditPathString |
                                                   ImGuiFileBrowserFlags_SelectDirectory |
                                                   ImGuiFileBrowserFlags_HideRegularFiles);
    static std::filesystem::path relinkFolderSource;
    ImGui::BeginDisabled(library.IsBusy() || searchWorkerActive);
    if (ImGui::Button("Add demo folder..."))
    {
        folderDialog.SetTitle("Add demo folder to library");
        if (!context.OverlayPaths.demoDir.empty())
            folderDialog.SetDirectory(context.OverlayPaths.demoDir);
        folderDialog.Open();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(library.IsBusy() || searchWorkerActive);
    if (ImGui::Button("Refresh folders"))
    {
        if (library.StartRefresh())
        {
            ResetDemoLibrarySearchResults();
            ui.SearchStatus = "Scanning configured demo folders. The overlay remains available while the catalogue is refreshed.";
        }
        else
            ui.SearchStatus = "The library is already busy; wait for the current operation to finish before refreshing.";
    }
    ImGui::SameLine();
    if (ImGui::Button("Index enabled pending demos"))
    {
        if (!library.StartIndexing())
            ui.SearchStatus = "There are no enabled demos with pending or stale indexes to index.";
        else
        {
            ResetDemoLibrarySearchResults();
            ui.SearchStatus = "Indexing pending demos. Search again when indexing finishes.";
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Open cache folder"))
    {
        const auto cachePath = library.CacheDirectory();
        if (cachePath.empty())
            g_DemoLibraryUi.SearchStatus = "The demo-library cache directory is not initialized.";
        else if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", cachePath.c_str(), nullptr, nullptr,
                                                          SW_SHOWNORMAL)) <= 32)
            g_DemoLibraryUi.SearchStatus = "Windows could not open the cache folder: " + cachePath.u8string();
        else
            g_DemoLibraryUi.SearchStatus = "Opened cache folder: " + cachePath.u8string();
    }
    if (library.IsRefreshing())
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Scanning demo folders...");
        ImGui::SameLine();
        if (ImGui::SmallButton("Cancel folder scan"))
        {
            library.Cancel();
            ui.SearchStatus = "Folder scan cancellation requested. The worker will stop at a safe point; completed catalogue data remains available.";
        }
    }
    else if (!library.RefreshError().empty())
    {
        ImGui::TextWrapped("Demo Library refresh failed: %s", library.RefreshError().c_str());
        if (!library.IsBusy() && ImGui::SmallButton("Retry folder scan"))
        {
            if (library.StartRefresh())
                ui.SearchStatus = "Retrying the Demo Library folder scan.";
        }
    }
    if (library.IsIndexing())
    {
        ImGui::SameLine();
        if (ImGui::Button("Cancel batch"))
            library.Cancel();
        const auto current = library.CurrentFile();
        const char *progressLabel = current.empty() ? "Indexing demos..." : current.c_str();
        ImGui::ProgressBar(library.Progress(), ImVec2(-1, 0), "");
        const ImVec2 progressMin = ImGui::GetItemRectMin();
        const ImVec2 progressMax = ImGui::GetItemRectMax();
        const ImVec2 progressTextSize = ImGui::CalcTextSize(progressLabel);
        ImDrawList *progressDrawList = ImGui::GetWindowDrawList();
        progressDrawList->PushClipRect(progressMin, progressMax, true);
        progressDrawList->AddText(
            ImVec2((progressMin.x + progressMax.x - progressTextSize.x) * 0.5f,
                   (progressMin.y + progressMax.y - progressTextSize.y) * 0.5f),
            ImGui::GetColorU32(ImGuiCol_Text), progressLabel);
        progressDrawList->PopClipRect();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", progressLabel);
        ImGui::Text("Completed %zu of %zu demos", library.CompletedCount(), library.TotalCount());
    }

    folderDialog.Display();
    if (folderDialog.HasSelected())
    {
        std::string error;
        if (!library.AddFolder(folderDialog.GetSelected(), &error))
            ui.SearchStatus = error;
        else
        {
            ResetDemoLibrarySearchResults();
            ui.SearchStatus = error.empty()
                ? "Folder added. Its demos are being discovered in the background; run the search again after the scan completes."
                : error;
        }
        folderDialog.ClearSelected();
    }

    relinkFolderDialog.Display();
    if (relinkFolderDialog.HasSelected())
    {
        const auto oldRoot = relinkFolderSource;
        const auto newRoot = relinkFolderDialog.GetSelected();
        std::string error;
        EnsureDemoCollections();
        if (!g_DemoCollections.IsInitialized())
        {
            ui.SearchStatus = "Folder was not relinked because collection storage is unavailable: " +
                g_DemoCollections.Status();
        }
        else if (library.RelinkFolder(oldRoot, newRoot, &error))
        {
            std::string collectionError;
            const bool collectionsRelinked =
                g_DemoCollections.RelinkSourceRoot(oldRoot, newRoot, &collectionError);
            ResetDemoLibrarySearchResults();
            const auto updatedRoots = library.Roots();
            if (!ui.SearchSourceRoot.empty() &&
                std::find(updatedRoots.begin(), updatedRoots.end(), ui.SearchSourceRoot) == updatedRoots.end())
                ui.SearchSourceRoot.clear();
            if (!ui.BookmarkSourceRoot.empty() &&
                std::find(updatedRoots.begin(), updatedRoots.end(), ui.BookmarkSourceRoot) == updatedRoots.end())
                ui.BookmarkSourceRoot.clear();
            ui.BookmarkRootSignature.clear();
            RequestDemoBookmarkListRefresh(ui);
            g_DemoCollectionsUi.CollectionsLoaded = false;
            g_DemoCollectionsUi.CollectionsSourceIndexDirty = true;
            g_DemoCollectionsUi.Status = collectionsRelinked
                ? "Source folder relinked. Matching indexes were retained; changed or missing demos may need re-indexing. Collections and bookmarks are refreshing."
                : "Source folder relinked, but collection references were left unchanged because their update failed: " +
                    collectionError + " Use each affected collection's Locate / relink source action to repair it.";
            ui.SearchStatus = g_DemoCollectionsUi.Status;
        }
        else
            ui.SearchStatus = error;
        relinkFolderDialog.ClearSelected();
        relinkFolderSource.clear();
    }

    const auto indexedCount = std::count_if(entries.begin(), entries.end(), [](const auto &entry) {
        return entry.State == advancedfx::DemoLibrary::EntryState::Indexed;
    });
    const auto missingCount = std::count_if(entries.begin(), entries.end(), [](const auto &entry) {
        return entry.State == advancedfx::DemoLibrary::EntryState::Missing;
    });
    const auto failedCount = std::count_if(entries.begin(), entries.end(), [](const auto &entry) {
        return entry.State == advancedfx::DemoLibrary::EntryState::Failed;
    });
    std::uint64_t totalCacheBytes = 0;
    std::array<std::uint64_t, advancedfx::DemoTimeline::CategoryCount> categoryTotals{};
    std::uint64_t totalEvents = 0;
    for (const auto &entry : entries)
        if (entry.State == advancedfx::DemoLibrary::EntryState::Indexed)
        {
            totalCacheBytes += entry.CacheBytes;
            totalEvents += entry.EventCount;
            for (std::size_t i = 0; i < categoryTotals.size(); ++i) categoryTotals[i] += entry.CategoryCounts[i];
        }
    ImGui::Text("%zu folders | %zu demos | %zu indexed | %zu failed | %zu missing", roots.size(), entries.size(),
                std::size_t(indexedCount), std::size_t(failedCount), std::size_t(missingCount));
    TextSecondary("Indexed cache: %.1f MiB | %llu events", double(totalCacheBytes) / (1024.0 * 1024.0),
                        static_cast<unsigned long long>(totalEvents));
    if (DrawDemoLibraryPersistentTreeNode(context, "Index breakdown",
            context.OverlayPaths.demoLibrary.IndexBreakdownOpen))
    {
        const char *categoryNames[] = {"Status effects", "Rounds", "Objectives", "Players", "Buildings", "Combat", "Deaths", "Support", "Movement", "Special", "Other"};
        for (std::size_t i = 0; i < categoryTotals.size(); ++i)
            ImGui::Text("%s: %llu", categoryNames[i], static_cast<unsigned long long>(categoryTotals[i]));
        ImGui::TreePop();
    }

    DrawDemoLibraryAccentLabel("DEMO LIBRARY & INDEXING", demoLibraryAccent,
        "Source folders, cache status, indexing batches and diagnostics");
    if (DrawDemoLibraryAccentHeader(context, "Source folders and cache management", demoLibraryAccent,
            context.OverlayPaths.demoLibrary.SourceFoldersOpen))
    {
        TextSecondary("Choose which demos future indexing batches include.");
        ImGui::SameLine();
        DrawDemoLibraryHint("Each demo belongs to its most specific configured source folder. Uncheck demos to exclude them from future indexing batches; existing caches remain searchable until you explicitly delete them.");
        ImGui::BeginDisabled(library.IsBusy() || searchWorkerActive);
        if (ImGui::Button("Delete caches for enabled demos..."))
        {
            ui.PendingDeleteEnabledCaches = true;
            ui.PendingCacheDeleteFolder.clear();
            ImGui::OpenPopup("Confirm demo cache deletion");
        }
        ImGui::EndDisabled();
        for (const auto &root : roots)
        {
            const auto rootKey = root.u8string();
            const auto rootLabel = DemoLibraryUniqueSourceFolderLabel(root, roots);
            std::vector<const advancedfx::DemoLibrary::Entry *> folderEntries;
            std::size_t indexed = 0, enabled = 0;
            for (const auto &entry : entries)
                if (entry.SourceRoot == root)
                {
                    folderEntries.push_back(&entry);
                    if (entry.State == advancedfx::DemoLibrary::EntryState::Indexed) ++indexed;
                    if (entry.IndexEnabled) ++enabled;
                }
            ImGui::PushID(rootKey.c_str());
            const std::string nodeLabel = rootLabel + " | " + std::to_string(folderEntries.size()) +
                " demos | " + std::to_string(indexed) + " indexed | " + std::to_string(enabled) + " enabled";
            auto sourceFolderState = context.OverlayPaths.demoLibrary.SourceFolderOpen.find(rootKey);
            if (sourceFolderState == context.OverlayPaths.demoLibrary.SourceFolderOpen.end())
                sourceFolderState = context.OverlayPaths.demoLibrary.SourceFolderOpen.emplace(rootKey, false).first;
            ImGui::SetNextItemOpen(sourceFolderState->second, ImGuiCond_Always);
            const bool sourceFolderOpen = ImGui::TreeNodeEx("##source_folder", ImGuiTreeNodeFlags_None,
                "%s", nodeLabel.c_str());
            if (ImGui::IsItemToggledOpen())
            {
                sourceFolderState->second = sourceFolderOpen;
                ImGui::MarkIniSettingsDirty();
                context.SaveOverlayPreferences();
            }
            if (sourceFolderOpen)
            {
                TextSecondary("%s", rootKey.c_str());
                ImGui::BeginDisabled(library.IsBusy() || searchWorkerActive);
                if (ImGui::SmallButton("Relink moved folder..."))
                {
                    relinkFolderSource = root;
                    relinkFolderDialog.SetTitle("Locate moved demo source folder");
                    relinkFolderDialog.SetDirectory(root.parent_path());
                    relinkFolderDialog.Open();
                }
                ImGui::EndDisabled();
                ImGui::BeginDisabled(library.IsBusy() || searchWorkerActive);
                if (ImGui::SmallButton("Enable all")) library.SetFolderIndexEnabled(root, true);
                ImGui::SameLine();
                if (ImGui::SmallButton("Disable all")) library.SetFolderIndexEnabled(root, false);
                ImGui::SameLine();
                if (ImGui::SmallButton("Search this folder"))
                {
                    ui.SearchSourceRoot = root;
                    ResetDemoLibrarySearchResults();
                    ui.SearchStatus = "Search scope set to " + root.u8string() + ". Run a search to browse only this folder.";
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Delete folder caches..."))
                {
                    ui.PendingDeleteEnabledCaches = false;
                    ui.PendingCacheDeleteFolder = root;
                    ImGui::OpenPopup("Confirm demo cache deletion");
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove folder"))
                {
                    std::string error;
                    if (library.RemoveFolder(root, &error))
                    {
                        ResetDemoLibrarySearchResults();
                        ui.SearchStatus = error.empty()
                            ? "Folder removed from the library. Existing cache files were left untouched."
                            : error;
                    }
                    else ui.SearchStatus = error;
                }
                ImGui::EndDisabled();
                ImGui::Separator();
                for (const auto *entry : folderEntries)
                {
                    ImGui::PushID(entry->File.u8string().c_str());
                    bool include = entry->IndexEnabled;
                    if (ImGui::Checkbox("##index_enabled", &include))
                        library.SetEntryIndexEnabled(entry->File, include);
                    ImGui::SameLine();
                    const auto relative = entry->File.lexically_relative(root).u8string();
                    ImGui::TextUnformatted(relative.empty() ? entry->File.filename().u8string().c_str() : relative.c_str());
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry->File.u8string().c_str());
                    ImGui::SameLine();
                    TextSecondary("[%s]", advancedfx::DemoLibrary::StateName(entry->State));
                    if (!entry->Map.empty())
                    {
                        ImGui::SameLine();
                        TextSecondary("%s", entry->Map.c_str());
                    }
                    if (entry->CacheBytes)
                    {
                        ImGui::SameLine();
                        TextSecondary("%.1f MiB", double(entry->CacheBytes) / (1024.0 * 1024.0));
                    }
                    ImGui::SameLine();
                    const bool mayHaveCache = entry->State == advancedfx::DemoLibrary::EntryState::Indexed ||
                        entry->State == advancedfx::DemoLibrary::EntryState::Stale ||
                        entry->State == advancedfx::DemoLibrary::EntryState::Failed;
                    ImGui::BeginDisabled(library.IsBusy() || searchWorkerActive || !mayHaveCache);
                    if (ImGui::SmallButton("Clear cache"))
                    {
                        std::string error;
                        if (library.DeleteCacheForFile(entry->File, &error))
                        {
                            ResetDemoLibrarySearchResults();
                            ui.SearchStatus = "Deleted the cached index for " + entry->File.filename().u8string() + ".";
                        }
                        else ui.SearchStatus = error;
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (roots.empty())
            TextSecondary("No source folders have been added yet.");

        if (ImGui::BeginPopupModal("Confirm demo cache deletion", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            if (ui.PendingDeleteEnabledCaches)
                ImGui::TextWrapped("Delete cached indexes for every enabled demo across all source folders? The original .dem files and indexing selections will not be changed.");
            else
                ImGui::TextWrapped("Delete cached indexes for every demo in %s? The original .dem files and indexing selections will not be changed.",
                    ui.PendingCacheDeleteFolder.u8string().c_str());
            ImGui::Separator();
            if (ImGui::Button("Delete caches", ImVec2(120, 0)))
            {
                std::size_t failed = 0;
                const auto removed = ui.PendingDeleteEnabledCaches
                    ? library.DeleteCachesForEnabledDemos(&failed)
                    : library.DeleteCachesForFolder(ui.PendingCacheDeleteFolder, &failed);
                ui.SearchStatus = "Deleted " + std::to_string(removed) + " cached indexes" +
                    (failed ? ("; " + std::to_string(failed) + " could not be deleted.") : ".");
                ResetDemoLibrarySearchResults();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(120, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    const bool networkDiagnosticsOpen = DrawDemoLibraryAccentHeader(
        context, "Network reconstruction diagnostics", demoLibraryAccent,
        context.OverlayPaths.demoLibrary.NetworkDiagnosticsOpen);
    ImGui::SameLine();
    DrawDemoLibraryHint("Summarizes network-state reconstruction across indexed demos: parsing availability, derived observations, and optional property-coverage diagnostics.");
    if (networkDiagnosticsOpen)
    {
        if (!PollDemoLibraryDiagnostics(ui, library))
            TextSecondary("%s", ui.DiagnosticsStatus.empty() ? "Loading diagnostics..." : ui.DiagnosticsStatus.c_str());
        else
        {
        const auto &networkDiagnostics = ui.DiagnosticsSummary;
        const auto &diagnosticEventCatalog = ui.DiagnosticsEventCatalog;
        if (networkDiagnostics.IndexedDemos == 0)
            TextSecondary("No indexed demos are available for network-state diagnostics.");
        else
        {
            ImGui::Text("Network state: %llu parsed | %llu disabled by profile | %llu unavailable (of %llu indexed demos)",
                static_cast<unsigned long long>(networkDiagnostics.ParsedDemos),
                static_cast<unsigned long long>(networkDiagnostics.DisabledDemos),
                static_cast<unsigned long long>(networkDiagnostics.UnavailableDemos),
                static_cast<unsigned long long>(networkDiagnostics.IndexedDemos));
            ImGui::Text("Derived observations: %llu generated | %llu merged into native events | %llu dropped at the storage cap",
                static_cast<unsigned long long>(networkDiagnostics.DerivedEventsGenerated),
                static_cast<unsigned long long>(networkDiagnostics.DerivedEventsMerged),
                static_cast<unsigned long long>(networkDiagnostics.DerivedEventsDropped));
            const std::uint64_t accountedAway = networkDiagnostics.DerivedEventsMerged +
                networkDiagnostics.DerivedEventsDropped;
            const std::uint64_t estimatedStandalone = networkDiagnostics.DerivedEventsGenerated > accountedAway
                ? networkDiagnostics.DerivedEventsGenerated - accountedAway : 0;
            ImGui::Text("Estimated standalone reconstructed records retained: %llu",
                static_cast<unsigned long long>(estimatedStandalone));
            std::vector<const advancedfx::DemoTimeline::EventTypeInfo *> frequentDerived;
            for (const auto &item : diagnosticEventCatalog)
                if (item.Name.compare(0, 8, "derived_") == 0 && item.Count > 0)
                    frequentDerived.push_back(&item);
            std::stable_sort(frequentDerived.begin(), frequentDerived.end(), [](const auto *a, const auto *b) {
                if (a->Count != b->Count) return a->Count > b->Count;
                return a->Name < b->Name;
            });
            if (!frequentDerived.empty() && DrawDemoLibraryPersistentTreeNode(context, 
                    "Most common retained reconstructed event types",
                    context.OverlayPaths.demoLibrary.MostCommonDerivedEventsOpen))
            {
                const std::size_t showCount = (std::min)(frequentDerived.size(), std::size_t(12));
                for (std::size_t i = 0; i < showCount; ++i)
                    ImGui::Text("%s: %u", frequentDerived[i]->Name.c_str(), frequentDerived[i]->Count);
                ImGui::TreePop();
            }
            const double processingSeconds = double(networkDiagnostics.ReadProcessingMilliseconds) / 1000.0;
            const double cacheWriteSeconds = double(networkDiagnostics.CacheWriteMilliseconds) / 1000.0;
            const double nativeSeconds = double(networkDiagnostics.NativeParseMilliseconds) / 1000.0;
            const double networkSeconds = double(networkDiagnostics.NetworkParseMilliseconds) / 1000.0;
            const double finalizeSeconds = double(networkDiagnostics.NetworkFinalizeMilliseconds) / 1000.0;
            ImGui::Text("Index processing: %.1f s total | cache serialization/write: %.1f s",
                processingSeconds, cacheWriteSeconds);
            TextSecondary("Average per indexed demo: %.2f s processing | %.2f s cache write",
                networkDiagnostics.IndexedDemos ? processingSeconds / double(networkDiagnostics.IndexedDemos) : 0.0,
                networkDiagnostics.IndexedDemos ? cacheWriteSeconds / double(networkDiagnostics.IndexedDemos) : 0.0);
            ImGui::Text("Processing breakdown: native packet scan %.1f s | network parser + handlers %.1f s | entity finalization %.1f s",
                nativeSeconds, networkSeconds, finalizeSeconds);
            TextSecondary("The processing total also includes event enrichment, reconciliation, filtering and catalogue construction.");
            TextSecondary("Average per indexed demo: %.2f s native packet scan",
                networkDiagnostics.IndexedDemos ? nativeSeconds / double(networkDiagnostics.IndexedDemos) : 0.0);
            TextSecondary("Average per network-parsed demo: %.2f s parser + callbacks | %.2f s entity finalization",
                networkDiagnostics.ParsedDemos ? networkSeconds / double(networkDiagnostics.ParsedDemos) : 0.0,
                networkDiagnostics.ParsedDemos ? finalizeSeconds / double(networkDiagnostics.ParsedDemos) : 0.0);
            TextSecondary("Parser timing wraps parser.run(handlers), including HLAE entity/direct-hit callbacks; it is not parser-only time.");
            ImGui::Text("Entity updates: %llu | server classes: %llu | player tracks: %llu",
                static_cast<unsigned long long>(networkDiagnostics.EntityChanges),
                static_cast<unsigned long long>(networkDiagnostics.ServerClasses),
                static_cast<unsigned long long>(networkDiagnostics.TrackedPlayers));
            if (ui.IndexConfig.CollectPropertyCoverageDiagnostics)
                ImGui::Text("Uninterpreted property changes: %llu | state-reader warnings: %llu",
                    static_cast<unsigned long long>(networkDiagnostics.UnmappedPropertyChanges),
                    static_cast<unsigned long long>(networkDiagnostics.SubdecodeWarnings));
            else
                TextSecondary("Uninterpreted-property audit is disabled (recommended for normal indexing).");
            TextSecondary("Temporary-entity and sound decoding are disabled; these streams do not create cached events.");
            if (!networkDiagnostics.UnmappedProperties.empty() &&
                DrawDemoLibraryPersistentTreeNode(context, "Most frequent uninterpreted network properties",
                    context.OverlayPaths.demoLibrary.UninterpretedPropertiesOpen))
            {
                for (const auto &property : networkDiagnostics.UnmappedProperties)
                    TextSecondary("%s: %u changes", property.Name.c_str(), property.ChangeCount);
                ImGui::TreePop();
            }
        }
        }
    }

    if (ImGui::BeginChild("Demo library files", ImVec2(0, 150), true))
    {
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::Columns(5, "DemoLibraryEntryColumns", false);
        ImGui::SetColumnWidth(0, width * 0.38f);
        ImGui::SetColumnWidth(1, width * 0.16f);
        ImGui::SetColumnWidth(2, width * 0.20f);
        ImGui::SetColumnWidth(3, width * 0.12f);
        TextSecondary("DEMO FILE"); ImGui::NextColumn();
        TextSecondary("STATUS"); ImGui::NextColumn();
        TextSecondary("MAP"); ImGui::NextColumn();
        TextSecondary("EVENTS"); ImGui::NextColumn();
        TextSecondary("CACHE"); ImGui::NextColumn();
        ImGui::Separator();
        ImGuiListClipper clipper;
        clipper.Begin(int(entries.size()));
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
            {
                const auto &entry = entries[std::size_t(i)];
                const auto filename = entry.File.filename().u8string();
                ImGui::PushID(i);
                ImGui::TextUnformatted(filename.c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry.File.u8string().c_str());
                ImGui::NextColumn();
                ImGui::TextColored(DemoLibraryStateColor(entry.State), "%s",
                                   advancedfx::DemoLibrary::StateName(entry.State));
                if (!entry.Error.empty() && ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", entry.Error.c_str());
                ImGui::NextColumn();
                if (entry.Map.empty()) TextSecondary("-");
                else ImGui::TextColored(ImVec4(0.54f, 0.76f, 0.98f, 1.0f), "%s", entry.Map.c_str());
                ImGui::NextColumn();
                if (entry.State == advancedfx::DemoLibrary::EntryState::Indexed)
                    ImGui::Text("%zu", entry.EventCount);
                else
                    TextSecondary("-");
                ImGui::NextColumn();
                if (entry.State == advancedfx::DemoLibrary::EntryState::Indexed)
                    ImGui::Text("%.1f MiB", double(entry.CacheBytes) / (1024.0 * 1024.0));
                else
                    TextSecondary("-");
                ImGui::NextColumn();
                ImGui::PopID();
            }
        ImGui::Columns(1);
    }
    ImGui::EndChild();

    if (DrawDemoLibraryAccentHeader(context, "Indexing options", demoLibraryAccent,
            context.OverlayPaths.demoLibrary.IndexingOptionsOpen))
    {
        TextSecondary("These options control what is stored in the cache. Changing them marks existing indexes for re-indexing.");
        auto applyIndexConfig = [&]() {
            library.SetIndexOptions(ui.IndexConfig);
            ResetDemoLibrarySearchResults();
            ui.SearchStatus = "Indexing profile saved. Existing indexes using another profile need to be re-indexed.";
        };
        auto makeCompact = [&]() {
            ui.IndexConfig = advancedfx::DemoTimeline::IndexOptions();
            for (std::size_t i = 5; i < advancedfx::DemoTimeline::CategoryCount; ++i) ui.IndexConfig.Categories[i] = false;
            // Compact omits routine combat/support activity but keeps death records searchable.
            ui.IndexConfig.Categories[6] = true;
            ui.IndexConfig.IncludeRoutineDamage = false;
            ui.IndexConfig.IncludeRoutineHealing = false;
            ui.IndexConfig.IncludeFrequentEvents = false;
        };
        auto makeBalanced = [&]() { ui.IndexConfig = advancedfx::DemoTimeline::IndexOptions(); };
        auto makeComprehensive = [&]() {
            ui.IndexConfig = advancedfx::DemoTimeline::IndexOptions();
            ui.IndexConfig.IncludeRoutineDamage = true;
            ui.IndexConfig.IncludeRoutineHealing = true;
            ui.IndexConfig.IncludeFrequentEvents = true;
        };
        auto makeNativeOnly = [&]() {
            ui.IndexConfig = advancedfx::DemoTimeline::IndexOptions();
            ui.IndexConfig.EnableNetworkReconstruction = false;
        };
        ImGui::BeginDisabled(library.IsBusy() || searchWorkerActive);
        if (ImGui::Button("Compact")) { makeCompact(); applyIndexConfig(); }
        ImGui::SameLine();
        if (ImGui::Button("Balanced")) { makeBalanced(); applyIndexConfig(); }
        ImGui::SameLine();
        if (ImGui::Button("Comprehensive")) { makeComprehensive(); applyIndexConfig(); }
        ImGui::SameLine();
        if (ImGui::Button("Native only")) { makeNativeOnly(); applyIndexConfig(); }
        TextSecondary("Compact keeps match essentials. Balanced keeps all categories but filters routine activity. Comprehensive includes routine damage, healing and frequent events. Native only skips network reconstruction and indexes native game events.");
        bool configChanged = false;
        const char *indexCategoryLabels[] = {"Status effects", "Rounds", "Objectives", "Players", "Buildings", "Combat", "Deaths", "Support", "Movement", "Special", "Other / unclassified"};
        for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount; ++i)
        {
            if (i == 5) ImGui::NewLine(); else if (i) ImGui::SameLine();
            configChanged |= ImGui::Checkbox(indexCategoryLabels[i], &ui.IndexConfig.Categories[i]);
        }
        configChanged |= ImGui::Checkbox("Include routine damage", &ui.IndexConfig.IncludeRoutineDamage);
        ImGui::SameLine();
        configChanged |= ImGui::Checkbox("Include routine healing", &ui.IndexConfig.IncludeRoutineHealing);
        configChanged |= ImGui::Checkbox("Include frequent events", &ui.IndexConfig.IncludeFrequentEvents);
        configChanged |= ImGui::Checkbox("Enable network reconstruction (additional parsing pass)",
            &ui.IndexConfig.EnableNetworkReconstruction);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Disable this to use the original native-game-event-only index. Network-derived moments and network player context will not be available.");
        configChanged |= ImGui::Checkbox("Collect uninterpreted property diagnostics (slower)",
            &ui.IndexConfig.CollectPropertyCoverageDiagnostics);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Audits every changed network property to find fields HLAE does not interpret. This can add substantial indexing overhead; leave it disabled for normal indexing.");
        if (configChanged) applyIndexConfig();
        ImGui::EndDisabled();
    }

        TextSecondary("Cache folder: %s", library.CacheDirectory().u8string().c_str());
        TextSecondary("Search reads completed cached indexes only.");
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Event search"))
    {
    const auto searchRoots = library.Roots();
    if (!ui.SearchSourceRoot.empty() &&
        std::find(searchRoots.begin(), searchRoots.end(), ui.SearchSourceRoot) == searchRoots.end())
    {
        ui.SearchSourceRoot.clear();
        ResetDemoLibrarySearchResults();
        ui.SearchStatus = "The selected search folder is no longer registered. Search scope reset to all folders.";
    }
    DrawDemoLibraryAccentLabel("EVENT SEARCH", demoLibraryAccent,
        "Query completed indexes and browse recorded event types");
    // Keep the table and both column children on one fixed viewport height.
    // Auto-sizing the children from remaining content can make the right pane's
    // scroll extent change while it is being scrolled.
    const float eventSearchLayoutHeight = (std::max)(1.0f, ImGui::GetContentRegionAvail().y);
    const float eventSearchColumnHeight = (std::max)(1.0f,
        eventSearchLayoutHeight - 2.0f * ImGui::GetStyle().CellPadding.y);
    if (!ImGui::BeginTable("##demo_event_search_layout", 2,
                           ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV,
                           ImVec2(0.0f, eventSearchLayoutHeight)))
    {
        ImGui::EndTabItem();
        return;
    }
    ImGui::TableSetupColumn("Filters", ImGuiTableColumnFlags_WidthFixed, 345.0f);
    ImGui::TableSetupColumn("Results and inspector", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::BeginChild("##demo_event_filters", ImVec2(0.0f, eventSearchColumnHeight), false);
    TextSecondary("Text matches event names, summaries and indexed fields within the selected scope.");
    TextSecondary("Search scope");
    ImGui::SameLine(120.0f);
    std::string scopePreview = ui.SearchSourceRoot.empty()
        ? "All source folders" : DemoLibraryUniqueSourceFolderLabel(ui.SearchSourceRoot, searchRoots);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##demo_library_search_scope", scopePreview.c_str()))
    {
        const bool allFoldersSelected = ui.SearchSourceRoot.empty();
        if (ImGui::Selectable("All source folders", allFoldersSelected) && !allFoldersSelected)
        {
            ui.SearchSourceRoot.clear();
            ResetDemoLibrarySearchResults();
            ui.SearchStatus = "Search scope set to all configured source folders.";
        }
        for (const auto &root : searchRoots)
        {
            const auto rootKey = root.u8string();
            const auto label = DemoLibraryUniqueSourceFolderLabel(root, searchRoots);
            ImGui::PushID(rootKey.c_str());
            const bool selected = ui.SearchSourceRoot == root;
            if (ImGui::Selectable(label.c_str(), selected) && !selected)
            {
                ui.SearchSourceRoot = root;
                ResetDemoLibrarySearchResults();
                ui.SearchStatus = "Search scope set to " + rootKey + ". Results, event suggestions and category browsing are now restricted to this folder.";
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", rootKey.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ui.SearchSourceRoot.empty())
        TextSecondary("Search includes indexed demos from every configured source folder.");
    else
        TextSecondary("Search is restricted to demos assigned to this exact source folder; similarly named folders are excluded.");

    const bool searchCatalogReady = PollDemoLibrarySearchCatalog(ui, library, ui.SearchSourceRoot);
    if (!searchCatalogReady)
        TextSecondary("%s", ui.SearchCatalogStatus.empty()
            ? "Loading event types and search suggestions..." : ui.SearchCatalogStatus.c_str());
    const auto &cachedEventCatalog = ui.SearchEventCatalog;
    const auto &autocompleteCatalog = ui.SearchAutocompleteCatalog;
    const auto &allSuggestions = ui.SearchSuggestionValues;
    DemoLibraryStringAutocomplete("##demo_library_query", ui.Query, sizeof(ui.Query), allSuggestions,
                                  "demo_library_query_suggestions");
    if (DrawDemoLibraryAccentHeader(context, "Advanced filters", demoLibraryAccent,
            context.OverlayPaths.demoLibrary.AdvancedFiltersOpen))
    {
        TextSecondary("Demo filename");
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(-1);
        DemoLibraryStringAutocomplete("##demo_library_demo_filter", ui.DemoFilter,
            sizeof(ui.DemoFilter), autocompleteCatalog.Demos, "demo_library_demo_suggestions");
        TextSecondary("Map name");
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(-1);
        DemoLibraryStringAutocomplete("##demo_library_map_filter", ui.MapFilter,
            sizeof(ui.MapFilter), autocompleteCatalog.Maps, "demo_library_map_suggestions");
        TextSecondary("Event name");
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(-1);
        DemoLibraryEventAutocomplete("##demo_library_event_filter", ui.EventFilter, sizeof(ui.EventFilter),
                                     cachedEventCatalog, "demo_library_event_suggestions");
        TextSecondary("Status effect");
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(-1);
        DemoLibraryStringAutocomplete("##demo_library_condition_filter", ui.ConditionFilter,
            sizeof(ui.ConditionFilter), autocompleteCatalog.Conditions, "demo_library_condition_suggestions");
        TextSecondary("Player name");
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(-1);
        DemoLibraryStringAutocomplete("##demo_library_player_filter", ui.PlayerFilter,
            sizeof(ui.PlayerFilter), autocompleteCatalog.Players, "demo_library_player_suggestions");
        TextSecondary("Weapon");
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(-1);
        DemoLibraryStringAutocomplete("##demo_library_weapon_filter", ui.WeaponFilter,
            sizeof(ui.WeaponFilter), autocompleteCatalog.Weapons, "demo_library_weapon_suggestions", true);
        DemoLibraryStringAutocomplete("Attacker name", ui.AttackerNameFilter,
            sizeof(ui.AttackerNameFilter), autocompleteCatalog.Players, "demo_library_attacker_suggestions");
        DemoLibraryStringAutocomplete("Victim name", ui.VictimNameFilter,
            sizeof(ui.VictimNameFilter), autocompleteCatalog.Players, "demo_library_victim_suggestions");
        DemoLibraryStringAutocomplete("Assister name", ui.AssisterNameFilter,
            sizeof(ui.AssisterNameFilter), autocompleteCatalog.Players, "demo_library_assister_suggestions");
        ImGui::Combo("Attacker class", &g_DemoLibraryUi.AttackerClassFilter,
            g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
        ImGui::Combo("Victim class", &g_DemoLibraryUi.VictimClassFilter,
            g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
        ImGui::Combo("Assister class", &g_DemoLibraryUi.AssisterClassFilter,
            g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
        ImGui::Combo("Attacker team", &g_DemoLibraryUi.AttackerTeamFilter,
            g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));
        ImGui::Combo("Victim team", &g_DemoLibraryUi.VictimTeamFilter,
            g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));
        ImGui::Combo("Assister team", &g_DemoLibraryUi.AssisterTeamFilter,
            g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));
        ImGui::Combo("Damage source", &g_DemoLibraryUi.DeathCauseFilter,
            g_DemoDeathCauseLabels, IM_ARRAYSIZE(g_DemoDeathCauseLabels));
        ImGui::Combo("Critical status", &g_DemoLibraryUi.DeathCriticalFilter,
            g_DemoDeathCriticalLabels, IM_ARRAYSIZE(g_DemoDeathCriticalLabels));
        ImGui::Combo("Kill method", &g_DemoLibraryUi.SpecialKillFilter,
            g_DemoSpecialKillLabels, IM_ARRAYSIZE(g_DemoSpecialKillLabels));
        if (ImGui::Combo("Gameplay moment", &g_DemoLibraryUi.MomentFilter,
            g_DemoMomentLabels, IM_ARRAYSIZE(g_DemoMomentLabels)))
        {
            // Subfilters belong to their parent moment and must not remain invisibly active.
            if (g_DemoLibraryUi.MomentFilter != 1) g_DemoLibraryUi.MedigunTypeFilter = 0;
            if (g_DemoLibraryUi.MomentFilter != 2) g_DemoLibraryUi.AirshotsOnly = false;
        }
        if (g_DemoLibraryUi.MomentFilter == 1)
            ImGui::Combo("Medigun type", &g_DemoLibraryUi.MedigunTypeFilter,
                g_DemoMedigunTypeLabels, IM_ARRAYSIZE(g_DemoMedigunTypeLabels));
        else if (g_DemoLibraryUi.MomentFilter == 2)
            ImGui::Checkbox("Airshots only", &g_DemoLibraryUi.AirshotsOnly);
        ImGui::Combo("Player class", &g_DemoLibraryUi.PlayerClassFilter,
            g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
        ImGui::Combo("Player team", &g_DemoLibraryUi.PlayerTeamFilter,
            g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));

        TextSecondary("Event categories");
        ImGui::SameLine(120.0f);
        // These labels also appear in Indexing options. Give the search controls
        // their own ID scope so ImGui never confuses the two sets of checkboxes.
        ImGui::PushID("DemoLibrarySearchCategories");
        ImGui::Checkbox("Status effects", &g_DemoLibraryUi.Categories[0]); ImGui::SameLine();
        ImGui::Checkbox("Rounds", &g_DemoLibraryUi.Categories[1]); ImGui::SameLine();
        ImGui::Checkbox("Objectives", &g_DemoLibraryUi.Categories[2]); ImGui::SameLine();
        ImGui::Checkbox("Player events", &g_DemoLibraryUi.Categories[3]); ImGui::SameLine();
        ImGui::Checkbox("Buildings", &g_DemoLibraryUi.Categories[4]);
        ImGui::NewLine();
        ImGui::Checkbox("Combat", &g_DemoLibraryUi.Categories[5]);
        ImGui::SameLine();
        ImGui::Checkbox("Deaths", &g_DemoLibraryUi.Categories[6]);
        ImGui::SameLine();
        ImGui::Checkbox("Support", &g_DemoLibraryUi.Categories[7]);
        ImGui::SameLine();
        ImGui::Checkbox("Movement", &g_DemoLibraryUi.Categories[8]);
        ImGui::NewLine();
        ImGui::Checkbox("Special", &g_DemoLibraryUi.Categories[9]);
        ImGui::SameLine();
        ImGui::Checkbox("Other / unclassified", &g_DemoLibraryUi.Categories[10]);
        ImGui::PopID();
        TextSecondary("Other / unclassified is hidden by default. Enable it to search native game events without a dedicated category.");
        TextSecondary("Tick range");
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(100.0f);
        ImGui::InputInt("From##demo_library_min_tick", &g_DemoLibraryUi.MinTick, 0, 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100.0f);
        ImGui::InputInt("To##demo_library_max_tick", &g_DemoLibraryUi.MaxTick, 0, 0);
        ImGui::SameLine();
        TextSecondary("negative = any");
        TextSecondary("Special filters");
        ImGui::SameLine(120.0f);
        ImGui::Checkbox("Recorder deaths only", &g_DemoLibraryUi.RecorderDeathsOnly);
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset filters"))
        {
            g_DemoLibraryUi.Query[0] = 0;
            g_DemoLibraryUi.DemoFilter[0] = 0;
            g_DemoLibraryUi.MapFilter[0] = 0;
            g_DemoLibraryUi.EventFilter[0] = 0;
            g_DemoLibraryUi.ConditionFilter[0] = 0;
            g_DemoLibraryUi.PlayerFilter[0] = 0;
            g_DemoLibraryUi.WeaponFilter[0] = 0;
            g_DemoLibraryUi.AttackerNameFilter[0] = 0;
            g_DemoLibraryUi.VictimNameFilter[0] = 0;
            g_DemoLibraryUi.AssisterNameFilter[0] = 0;
            g_DemoLibraryUi.AttackerClassFilter = g_DemoLibraryUi.VictimClassFilter =
                g_DemoLibraryUi.AssisterClassFilter = 0;
            g_DemoLibraryUi.AttackerTeamFilter = g_DemoLibraryUi.VictimTeamFilter =
                g_DemoLibraryUi.AssisterTeamFilter = 0;
            g_DemoLibraryUi.SpecialKillFilter = 0;
            g_DemoLibraryUi.DeathCauseFilter = g_DemoLibraryUi.DeathCriticalFilter = 0;
            g_DemoLibraryUi.MomentFilter = g_DemoLibraryUi.MedigunTypeFilter = 0;
            g_DemoLibraryUi.AirshotsOnly = false;
            g_DemoLibraryUi.PlayerClassFilter = g_DemoLibraryUi.PlayerTeamFilter = 0;
            for (bool &enabled : g_DemoLibraryUi.Categories) enabled = true;
            g_DemoLibraryUi.RecorderDeathsOnly = false;
            g_DemoLibraryUi.MinTick = g_DemoLibraryUi.MaxTick = -1;
        }
    }

    if (DrawDemoLibraryAccentHeader(context, "Browse indexed events by category", demoLibraryAccent,
            context.OverlayPaths.demoLibrary.EventBrowseOpen))
    {
        static int browseCategory = context.OverlayPaths.demoLibrary.EventBrowseCategory;
        const char *categoryLabels[] = {
            "Status effects", "Rounds", "Objectives", "Players", "Buildings",
            "Combat", "Deaths", "Support", "Movement", "Special", "Other / unclassified"
        };
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo("Category##demo_library_browse_category", &browseCategory,
                         categoryLabels, IM_ARRAYSIZE(categoryLabels)))
        {
            context.OverlayPaths.demoLibrary.EventBrowseCategory = browseCategory;
            ImGui::MarkIniSettingsDirty();
            context.SaveOverlayPreferences();
        }
        if (ImGui::Button("Search only this category"))
        {
            for (std::size_t i = 0; i < advancedfx::DemoTimeline::CategoryCount; ++i)
                ui.Categories[i] = i == static_cast<std::size_t>(browseCategory);
            ui.EventFilter[0] = 0;
            ui.SearchStatus = std::string("Search narrowed to the ") + categoryLabels[browseCategory] +
                " category. Run the search to find matching events.";
        }

        std::vector<const advancedfx::DemoTimeline::EventTypeInfo *> available;
        std::uint64_t categoryEventCount = 0;
        std::uint64_t categoryObservedCount = 0;
        std::uint64_t categoryDescriptorDemoCount = 0;
        for (const auto &item : cachedEventCatalog)
            if (static_cast<int>(item.Kind) == browseCategory)
            {
                available.push_back(&item);
                categoryEventCount += item.Count;
                categoryObservedCount += item.SeenCount;
                categoryDescriptorDemoCount += item.DescriptorDemoCount;
            }
        std::stable_sort(available.begin(), available.end(), [](const auto *a, const auto *b) {
            if (a->Count != b->Count) return a->Count > b->Count;
            return a->Name < b->Name;
        });
        TextSecondary("%zu event types | across indexed demos: %llu retained / %llu decoded | %llu descriptor registrations",
            available.size(), static_cast<unsigned long long>(categoryEventCount),
            static_cast<unsigned long long>(categoryObservedCount),
            static_cast<unsigned long long>(categoryDescriptorDemoCount));
        if (ImGui::BeginChild("demo_library_category_event_list", ImVec2(0.0f, 180.0f), true))
        {
            if (available.empty())
                TextSecondary("No event types from this category are present in the indexed caches.");
            for (const auto *item : available)
            {
                ImGui::PushID(item->Name.c_str());
                char label[640];
                const bool descriptorTracked = item->DescriptorDemoCount > 0;
                const bool networkDerived = item->Name.compare(0, 8, "derived_") == 0;
                if (descriptorTracked && item->Count == 0)
                    std::snprintf(label, sizeof(label), "[DEFINITION ONLY - NOT CACHED] %s [%s]  |  decoded: %u  |  registered in %u demos",
                        DemoLibraryEventDisplayName(item->Name).c_str(), item->Name.c_str(), item->SeenCount, item->DescriptorDemoCount);
                else if (descriptorTracked)
                    std::snprintf(label, sizeof(label), "[NATIVE EVENT] %s [%s]  |  cached: %u  |  decoded: %u  |  registered in %u demos",
                        DemoLibraryEventDisplayName(item->Name).c_str(), item->Name.c_str(), item->Count, item->SeenCount, item->DescriptorDemoCount);
                else if (networkDerived)
                    std::snprintf(label, sizeof(label), "[RECONSTRUCTED EVENT] %s [%s]  |  cached: %u",
                        DemoLibraryEventDisplayName(item->Name).c_str(), item->Name.c_str(), item->Count);
                else
                    std::snprintf(label, sizeof(label), "[NATIVE CACHED] %s [%s]  |  cached: %u  |  decoded: %u",
                        DemoLibraryEventDisplayName(item->Name).c_str(), item->Name.c_str(), item->Count, item->SeenCount);
                if (ImGui::Selectable(label))
                {
                    std::snprintf(ui.EventFilter, sizeof(ui.EventFilter), "%s", item->Name.c_str());
                    ui.Categories[browseCategory] = true;
                    ui.SearchStatus = std::string("Selected event type ") + item->Name +
                        ". The Event filter also matches equivalent network-derived aliases and merged reconstruction names.";
                }
                if (ImGui::IsItemHovered() && descriptorTracked)
                {
                    if (item->SeenCount == 0)
                        ImGui::SetTooltip("The event descriptor was registered in %u indexed demo(s), but no occurrences were decoded. It may not have occurred in those recordings.",
                            item->DescriptorDemoCount);
                    else if (item->SeenCount > item->Count)
                        ImGui::SetTooltip("The event descriptor was registered in %u indexed demo(s); %u occurrence(s) were decoded, and %u were filtered out by the indexing profile.",
                            item->DescriptorDemoCount, item->SeenCount, item->SeenCount - item->Count);
                    else
                        ImGui::SetTooltip("The event descriptor was registered in %u indexed demo(s), and %u occurrence(s) were decoded and retained.",
                            item->DescriptorDemoCount, item->SeenCount);
                }
                else if (ImGui::IsItemHovered() && item->SeenCount > item->Count)
                    ImGui::SetTooltip("Across indexed demos, %u occurrence(s) were decoded but not retained by the current indexing profile.",
                        item->SeenCount - item->Count);
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        TextSecondary("DEFINITION ONLY entries were declared in svc_GameEventList but have no cached occurrences; they remain here for reference.");
        TextSecondary("Only event types with cached occurrences appear in search suggestions. Decoded counts can include events excluded by the indexing profile.");
        TextSecondary("RECONSTRUCTED EVENT rows come from network-state analysis and have no native game-event descriptor.");
        TextSecondary("The Event filter also matches equivalent network-derived aliases and merged reconstruction names, even when the native event has zero cached occurrences.");
    }

    ImGui::EndChild();
    ImGui::TableSetColumnIndex(1);
    ImGui::BeginChild("##demo_event_results_inspector", ImVec2(0.0f, eventSearchColumnHeight), false);
    const bool searchRunning = ui.SearchWorker.valid() &&
        ui.SearchWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    const bool invalidTickRange = ui.MinTick >= 0 && ui.MaxTick >= 0 && ui.MinTick > ui.MaxTick;
    ImGui::BeginDisabled(searchRunning || library.IsBusy() || !DemoLibraryHasSearchCriteria() || invalidTickRange);
    if (ImGui::Button("Search indexed demos"))
    {
        if (ui.SearchWorker.valid())
        {
            try { ui.SearchWorker.get(); }
            catch (const std::exception &e) { ui.SearchStatus = std::string("Previous search failed: ") + e.what(); }
        }
        ui.Results.clear();
        ui.LastSearchDiagnostics = {};
        ui.SelectedResult = -1;
        ui.SearchCursor = advancedfx::DemoLibrary::SearchCursor();
        ui.SearchHasMore = false;
        ui.LastSearchFilters = BuildDemoLibrarySearchFilters();
        ui.SearchStatus = ui.SearchSourceRoot.empty()
            ? "Searching cached event indexes across all source folders..."
            : "Searching cached event indexes in " + ui.SearchSourceRoot.u8string() + "...";
        ui.SearchWorkerGeneration = ui.SearchGeneration;
        ui.SearchWorker = std::async(std::launch::async, [filters = ui.LastSearchFilters, libraryPtr = &library]() {
            return libraryPtr->SearchNext(filters, advancedfx::DemoLibrary::SearchCursor(), 2000);
        });
    }
    ImGui::EndDisabled();
    if (invalidTickRange)
        ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.42f, 1.0f), "Tick range is invalid: the From value must not exceed To.");
    if (ui.SearchWorker.valid() && ui.SearchWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try
        {
            auto batch = ui.SearchWorker.get();
            if (ui.SearchWorkerGeneration == ui.SearchGeneration)
            {
                const auto before = ui.Results.size();
                ui.Results.insert(ui.Results.end(), std::make_move_iterator(batch.Results.begin()),
                                  std::make_move_iterator(batch.Results.end()));
                ui.SearchCursor = batch.Next;
                ui.LastSearchDiagnostics = batch.Diagnostics;
                ui.SearchHasMore = !batch.Next.Complete;
                ui.SearchStatus = "Showing " + std::to_string(ui.Results.size()) + " matching events" +
                    (ui.SearchHasMore ? " (more available)." : ".");
                if (ui.RestoreSelectedResult)
                {
                    const auto &savedSelection = context.OverlayPaths.demoLibrary;
                    auto selected = std::find_if(ui.Results.begin(), ui.Results.end(), [&](const auto &result) {
                        return result.File.u8string() == savedSelection.SelectedResultFile &&
                            result.SourceRoot.u8string() == savedSelection.SelectedResultSourceRoot &&
                            result.EventTick() == savedSelection.SelectedResultTick &&
                            result.EventName() == savedSelection.SelectedResultName &&
                            DemoLibrarySettingsStringHash(result.EventSummary()) ==
                                savedSelection.SelectedResultSummaryHash;
                    });
                    if (selected != ui.Results.end())
                    {
                        ui.SelectedResult = static_cast<int>(selected - ui.Results.begin());
                        ui.BookmarkDemoFile = selected->File;
                        ui.RestoreSelectedResult = false;
                    }
                    else if (!ui.SearchHasMore)
                        ui.RestoreSelectedResult = false;
                }
                if (!ui.RestoreSelectedResult && ui.SelectedResult < 0 && !ui.Results.empty())
                {
                    ui.SelectedResult = 0;
                    ui.BookmarkDemoFile = ui.Results[0].File;
                }
            }
        }
        catch (const std::exception &e)
        {
            if (ui.SearchWorkerGeneration == ui.SearchGeneration)
            {
                ui.SearchStatus = std::string("Search failed: ") + e.what();
                ui.SearchHasMore = false;
            }
        }
    }
    const bool filtersStillMatch = DemoLibrarySameSearchFilters(BuildDemoLibrarySearchFilters(), ui.LastSearchFilters);
    if (ui.SearchHasMore && !searchRunning && filtersStillMatch)
    {
        ImGui::BeginDisabled(library.IsBusy());
        if (ImGui::Button("Load next 2,000 results"))
        {
            const auto cursor = ui.SearchCursor;
            ui.SearchWorkerGeneration = ui.SearchGeneration;
            ui.SearchWorker = std::async(std::launch::async, [filters = ui.LastSearchFilters, cursor, libraryPtr = &library]() {
                return libraryPtr->SearchNext(filters, cursor, 2000);
            });
        }
        ImGui::EndDisabled();
    }
    else if (ui.SearchHasMore && !filtersStillMatch)
        TextSecondary("Search filters changed. Run the search again to continue with the new criteria.");
    if (!g_DemoLibraryUi.Results.empty())
    {
        ImGui::Text("%zu results", ui.Results.size());
        ImGui::SameLine();
        TextSecondary("Single-click to select; double-click to seek.");
        const ImVec4 sourceFolderTextColor(0.62f, 0.65f, 0.68f, 1.0f); // Quiet neutral grey for path context.
        const ImVec4 demoFileTextColor(0.66f, 0.78f, 0.90f, 1.0f); // Muted blue-grey to make demo files easy to scan.
        // GetContentRegionAvail() is expressed in window content coordinates;
        // ImGui already accounts for scrolling when converting cursor positions.
        // Keep this sizing independent of the current scroll offset.
        const float resultsAvailableHeight = (std::max)(0.0f, ImGui::GetContentRegionAvail().y);
        const float resultsSplitterHeight = 7.0f;
        const float minimumResultsHeight = 88.0f;
        const float minimumInspectorHeight = 110.0f;
        const float footerReserveHeight = 56.0f;
        const float verticalItemSpacing = ImGui::GetStyle().ItemSpacing.y;
        const float maximumResultsHeight = (std::max)(minimumResultsHeight,
            resultsAvailableHeight - minimumInspectorHeight - footerReserveHeight -
            resultsSplitterHeight - 2.0f * verticalItemSpacing);
        auto &savedResultsHeight = context.OverlayPaths.demoLibrary.SearchResultsHeight;
        float resultsHeight = std::clamp(savedResultsHeight, minimumResultsHeight, maximumResultsHeight);
        const float inspectorHeight = (std::max)(minimumInspectorHeight,
            resultsAvailableHeight - resultsHeight - resultsSplitterHeight -
            footerReserveHeight - 2.0f * verticalItemSpacing);
        if (ImGui::BeginTable("DemoLibraryResultColumns", 6,
                ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY |
                ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuter,
                ImVec2(0.0f, resultsHeight)))
        {
            ImGui::TableSetupColumn("MAP", ImGuiTableColumnFlags_WidthFixed, 125.0f);
            ImGui::TableSetupColumn("SOURCE FOLDER", ImGuiTableColumnFlags_WidthFixed, 190.0f);
            ImGui::TableSetupColumn("DEMO FILE", ImGuiTableColumnFlags_WidthFixed, 220.0f);
            ImGui::TableSetupColumn("TICK", ImGuiTableColumnFlags_WidthFixed, 72.0f);
            ImGui::TableSetupColumn("TYPE", ImGuiTableColumnFlags_WidthFixed, 125.0f);
            ImGui::TableSetupColumn("EVENT", ImGuiTableColumnFlags_WidthFixed, 420.0f);
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
            ImGui::TableSetColumnIndex(0);
            TextSecondary("MAP"); ImGui::TableNextColumn();
            TextSecondary("SOURCE FOLDER"); ImGui::TableNextColumn();
            TextSecondary("DEMO FILE"); ImGui::TableNextColumn();
            TextSecondary("TICK"); ImGui::TableNextColumn();
            TextSecondary("TYPE"); ImGui::TableNextColumn();
            TextSecondary("EVENT");
            ImGuiListClipper clipper;
            clipper.Begin(int(g_DemoLibraryUi.Results.size()));
            while (clipper.Step())
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    const auto &result = ui.Results[std::size_t(i)];
                    const auto mapName = result.Map.empty() ? std::string("(unknown)") : result.Map;
                    const auto filename = result.File.filename().u8string();
                    ImGui::PushID(i);
                    const bool selected = ui.SelectedResult == i;
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.54f, 0.76f, 0.98f, 1.0f));
                    const bool clicked = ImGui::Selectable(mapName.c_str(), selected,
                        ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick);
                    ImGui::PopStyleColor();
                    if (clicked)
                    {
                        ui.SelectedResult = i;
                        ui.RestoreSelectedResult = false;
                        ui.BookmarkDemoFile = result.File;
                        // Selection is non-destructive; only an intentional
                        // double-click starts the open-and-seek action.
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                            ActivateDemoSearchResult(context, true);
                    }
                    ImGui::TableNextColumn();
                    const auto sourceFolder = DemoLibraryUniqueSourceFolderLabel(result.SourceRoot, searchRoots);
                    ImGui::TextColored(sourceFolderTextColor, "%s",
                        sourceFolder.empty() ? result.SourceRoot.u8string().c_str() : sourceFolder.c_str());
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", result.SourceRoot.u8string().c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextColored(demoFileTextColor, "%s", filename.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.42f, 1.0f), "%d", result.EventTick());
                    ImGui::TableNextColumn();
                    ImGui::TextColored(DemoLibraryCategoryColor(result.EventKind()), "%s",
                                       DemoLibraryCategoryName(result.EventKind()));
                    ImGui::TableNextColumn();
                    const std::string &displaySummary = result.DisplaySummary();
                    ImGui::Text("%s - %s", DemoLibraryEventDisplayName(result.EventName()).c_str(), displaySummary.c_str());
                    if (ImGui::IsItemHovered())
                    {
                        const auto eventView = result.EventView();
                        auto findField = [&](const std::string &key) -> const std::string * {
                            return advancedfx::DemoTimeline::GetField(eventView, key);
                        };
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
                        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.075f, 0.085f, 0.105f, 0.98f));
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(DemoLibraryEventDisplayName(result.EventName()).c_str());
                        TextSecondary("%s", result.EventName().c_str());
                        ImGui::TextColored(ImVec4(0.55f, 0.78f, 1.0f, 1.0f), "%s", result.EventName().c_str());
                        ImGui::Separator();
                        ImGui::TextWrapped("%s", displaySummary.c_str());
                        static const char *const contextRoles[] = {
                            "player", "victim", "attacker", "assister", "shooter", "attached_entity",
                            "deflector", "projectile_owner", "pushed", "builder", "owner", "healer", "patient"
                        };
                        bool wrotePlayerContext = false;
                        for (const char *role : contextRoles)
                        {
                            const std::string prefix(role);
                            const auto *name = findField(prefix + "_name");
                            const auto *playerClass = findField(prefix + "_class");
                            const auto *team = findField(prefix + "_team");
                            const auto *lifeState = findField(prefix + "_life_state");
                            const auto *lifeNumber = findField(prefix + "_life_number");
                            const auto *lifeTicks = findField(prefix + "_life_ticks");
                            const auto *airborne = findField(prefix + "_airborne");
                            if (!name && !playerClass && !team && !lifeState && !airborne) continue;
                            if (!wrotePlayerContext)
                            {
                                ImGui::Separator();
                                TextSecondary("PLAYER CONTEXT");
                                wrotePlayerContext = true;
                            }
                            std::string line = name && !name->empty() ? *name : prefix;
                            if (playerClass && !playerClass->empty()) line += " - " + *playerClass;
                            if (team && !team->empty()) line += " / " + *team;
                            if (lifeState && !lifeState->empty())
                            {
                                line += " - " + *lifeState;
                                if (lifeNumber && !lifeNumber->empty()) line += " (life " + *lifeNumber + ")";
                                if (lifeTicks && !lifeTicks->empty()) line += " for " + *lifeTicks + " ticks";
                            }
                            if (airborne) line += (*airborne == "1") ? " - airborne (event-derived)" : " - grounded (event-derived)";
                            ImGui::TextUnformatted(line.c_str());
                        }
                        if (const auto *kind = findField("inflictor_entity_kind"))
                        {
                            ImGui::Separator();
                            TextSecondary("ENTITY CONTEXT");
                            std::string line = "Inflictor: " + *kind;
                            if (const auto *type = findField("inflictor_building_type")) line += " (type " + *type + ")";
                            if (const auto *age = findField("inflictor_building_age_ticks")) line += " - age " + *age + " ticks";
                            ImGui::TextUnformatted(line.c_str());
                        }
                        if (const auto *achievement = findField("achievement_id"))
                        {
                            ImGui::Separator();
                            TextSecondary("EVENT DETAILS");
                            ImGui::Text("Achievement ID: %s", achievement->c_str());
                        }
                        const auto *networkEvent = findField("network_reconstructed_event");
                        const auto *conditionName = findField("condition_name");
                        const auto *conditionState = findField("condition_state");
                        const auto *evidenceSource = findField("evidence_source");
                        const auto *projectileClass = findField("projectile_class");
                        const auto *projectileKind = findField("projectile_kind");
                        if (networkEvent || conditionName || projectileClass || evidenceSource)
                        {
                            ImGui::Separator();
                            TextSecondary(networkEvent ? "RECONSTRUCTION EVIDENCE" : "NETWORK STATE DETAILS");
                            if (networkEvent)
                            {
                                const std::string reconstructedType = networkEvent->compare(0, 8, "derived_") == 0
                                    ? networkEvent->substr(8) : *networkEvent;
                                ImGui::Text("Also reconstructed as: %s", reconstructedType.c_str());
                            }
                            if (conditionName)
                                ImGui::Text("Condition: %s%s", conditionName->c_str(),
                                    conditionState ? (conditionState->compare("active") == 0 ? " (active)" : " (inactive)") : "");
                            if (projectileClass)
                                ImGui::Text("Projectile: %s%s%s", projectileClass->c_str(),
                                    projectileKind ? " / " : "", projectileKind ? projectileKind->c_str() : "");
                            if (evidenceSource)
                                ImGui::Text("Evidence: %s", evidenceSource->c_str());
                            if (const auto *corroborated = findField("network_reconstruction_corroborated"))
                                if (*corroborated == "1") ImGui::TextUnformatted("Native event corroborated by network state");
                        }
                        if (const auto *rocketJump = findField("victim_rocket_jumping"))
                            if (*rocketJump == "1") ImGui::TextUnformatted("Victim was rocket jumping");
                        if (const auto *airshot = findField("airshot"))
                            if (*airshot == "1") ImGui::TextUnformatted("Airshot (victim airborne at impact)");
                        if (const auto *fullCharge = findField("medic_had_full_charge"))
                            if (*fullCharge == "1") ImGui::TextUnformatted("Full ÜberCharge lost on death (drop)");
                        for (const char *key : {"weapon_def_index", "projectileType", "projectile_weapon_id", "deflection_weapon_id", "projectile_entindex", "deflected_object_entindex", "num_hit", "num_direct_hit"})
                            if (const auto *value = findField(key))
                                ImGui::Text("%s: %s", key, value->c_str());
                        if (result.HasDerivedFields())
                        {
                            ImGui::Separator();
                            TextSecondary("INTERPRETATIONS");
                            static const std::pair<const char *, const char *> interpretedLabels[] = {
                                {"death_cause_label", "Damage source"}, {"death_crit_label", "Critical status"},
                                {"condition_label", "Status effect"}, {"condition_state", "Status effect state"},
                                {"special_kill", "Kill method"}, {"direct_hit", "Direct hit"},
                                {"airshot", "Airshot"},
                                {"medigun_charge_drop", "Medigun charge drop"},
                                {"shield_charge_impact", "Shield charge impact"},
                                {"deflection", "Projectile deflection"},
                                {"deflection_kill", "Deflection kill"},
                                {"medic_pick", "Medic pick"}, {"player_push", "Player push"}
                            };
                            for (const auto &entry : interpretedLabels)
                            {
                                const auto *found = advancedfx::DemoTimeline::GetDerivedField(eventView, entry.first);
                                if (!found || *found != "1") continue;
                                ImGui::TextUnformatted(entry.second);
                            }
                            if (const auto *kill = advancedfx::DemoTimeline::GetDerivedField(eventView, "special_kill"))
                                ImGui::Text("Kill type: %s", kill->c_str());
                            if (const auto *medigunType = advancedfx::DemoTimeline::GetField(eventView, "medigun_type"))
                                ImGui::Text("Medigun type: %s", medigunType->c_str());
                            if (const auto *segments = advancedfx::DemoTimeline::GetField(eventView, "vaccinator_charge_segments_ready"))
                                ImGui::Text("Vaccinator charge segments ready: %s", segments->c_str());
                            if (const auto *resist = advancedfx::DemoTimeline::GetField(eventView, "vaccinator_resist_type"))
                                ImGui::Text("Vaccinator resistance: %s", resist->c_str());
                        }
                        bool hasRawFields = false;
                        if (eventView.Strings && eventView.Fields)
                        {
                            const auto fieldEnd = static_cast<std::size_t>(eventView.FirstField) + eventView.FieldCount;
                            for (std::size_t fieldIndex = eventView.FirstField; fieldIndex < fieldEnd; ++fieldIndex)
                                if ((*eventView.Fields)[fieldIndex].Layer == 0xff)
                                { hasRawFields = true; break; }
                        }
                        if (hasRawFields)
                        {
                            ImGui::Separator();
                            TextSecondary("RAW RECORDED FIELDS");
                            const auto fieldEnd = static_cast<std::size_t>(eventView.FirstField) + eventView.FieldCount;
                            for (std::size_t fieldIndex = eventView.FirstField; fieldIndex < fieldEnd; ++fieldIndex)
                            {
                                const auto &field = (*eventView.Fields)[fieldIndex];
                                if (field.Layer != 0xff || field.NameId >= eventView.Strings->size() ||
                                    field.ValueId >= eventView.Strings->size())
                                    continue;
                                ImGui::Text("%s: %s", (*eventView.Strings)[field.NameId].c_str(),
                                    (*eventView.Strings)[field.ValueId].c_str());
                            }
                        }
                        ImGui::EndTooltip();
                        ImGui::PopStyleColor();
                        ImGui::PopStyleVar();
                    }
                    ImGui::PopID();
                }
            ImGui::EndTable();
        }
        ImGui::InvisibleButton("##demo_library_results_splitter",
            ImVec2(ImGui::GetContentRegionAvail().x, resultsSplitterHeight));
        const bool resultsSplitterHovered = ImGui::IsItemHovered();
        const bool resultsSplitterActive = ImGui::IsItemActive();
        if (resultsSplitterHovered || resultsSplitterActive)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        const ImVec2 resultsSplitterMin = ImGui::GetItemRectMin();
        const ImVec2 resultsSplitterMax = ImGui::GetItemRectMax();
        const ImU32 resultsSplitterColor = ImGui::GetColorU32(
            resultsSplitterActive ? ImGuiCol_SeparatorActive
                : resultsSplitterHovered ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator);
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(resultsSplitterMin.x, (resultsSplitterMin.y + resultsSplitterMax.y) * 0.5f - 1.0f),
            ImVec2(resultsSplitterMax.x, (resultsSplitterMin.y + resultsSplitterMax.y) * 0.5f + 1.0f),
            resultsSplitterColor);
        if (resultsSplitterHovered)
            ImGui::SetTooltip("Drag to resize the event results and selected-event panels.");
        static bool resultsSplitterWasActive = false;
        static bool resultsSplitterChanged = false;
        if (resultsSplitterActive)
        {
            const float nextHeight = std::clamp(resultsHeight + ImGui::GetIO().MouseDelta.y,
                minimumResultsHeight, maximumResultsHeight);
            if (std::abs(nextHeight - savedResultsHeight) > 0.1f)
            {
                savedResultsHeight = nextHeight;
                resultsHeight = nextHeight;
                resultsSplitterChanged = true;
            }
            resultsSplitterWasActive = true;
        }
        else if (resultsSplitterWasActive)
        {
            resultsSplitterWasActive = false;
            if (resultsSplitterChanged)
            {
                ImGui::MarkIniSettingsDirty();
                if (context.SaveOverlayPreferences)
                    context.SaveOverlayPreferences();
            }
            resultsSplitterChanged = false;
        }
        const bool haveSelectedEvent = ui.SelectedResult >= 0 &&
            static_cast<std::size_t>(ui.SelectedResult) < ui.Results.size();
        if (ImGui::BeginChild("##demo_selected_event_inspector", ImVec2(0.0f, inspectorHeight), true))
        {
            if (haveSelectedEvent)
            {
                const auto &selectedEvent = ui.Results[static_cast<std::size_t>(ui.SelectedResult)];
                ImGui::TextUnformatted("Selected event");
                TextSecondary("%s | %s",
                    selectedEvent.File.filename().u8string().c_str(),
                    selectedEvent.Map.empty() ? "(unknown map)" : selectedEvent.Map.c_str());
                const bool inspectorIdentityChanged = ui.SearchInspectorFile != selectedEvent.File ||
                    ui.SearchInspectorEventIndex != selectedEvent.EventIndex ||
                    ui.SearchInspectorGeneration != ui.SearchGeneration;
                if (inspectorIdentityChanged)
                {
                    ui.SearchInspectorFile = selectedEvent.File;
                    ui.SearchInspectorEventIndex = selectedEvent.EventIndex;
                    ui.SearchInspectorGeneration = ui.SearchGeneration;
                    ui.SearchInspectorEvent.reset();
                    ui.SearchInspectorStatus.clear();
                    auto fullEvent = std::make_shared<advancedfx::DemoTimeline::Event>();
                    if (GetDemoLibrary().LoadEventAt(selectedEvent.File, selectedEvent.EventIndex,
                            selectedEvent.EventTick(), selectedEvent.EventName(), *fullEvent))
                        ui.SearchInspectorEvent = std::move(fullEvent);
                    else
                        ui.SearchInspectorStatus = "Full event details are unavailable; showing compact search fields.";
                }
                if (ui.SearchInspectorEvent)
                    DrawDemoLibrarySelectedEventInspector(*ui.SearchInspectorEvent);
                else
                {
                    DrawDemoLibrarySelectedEventInspector(selectedEvent.EventValue());
                    if (!ui.SearchInspectorStatus.empty()) TextSecondary("%s", ui.SearchInspectorStatus.c_str());
                }
            }
            else
                TextSecondary("Select an event result to inspect its recorded fields and reconstructed context.");
        }
        ImGui::EndChild();
        if (haveSelectedEvent)
        {
            const auto &selectedEvent = ui.Results[static_cast<std::size_t>(ui.SelectedResult)];
            DrawDemoCollectionQuickAdd("event",
                selectedEvent.File, selectedEvent.SourceRoot,
                selectedEvent.EventTick(),
                DemoLibraryEventDisplayName(selectedEvent.EventName()) + " - " +
                    selectedEvent.DisplaySummary(),
                selectedEvent.Map, selectedEvent.TotalTicks, selectedEvent.Interval,
                advancedfx::DemoCollections::ReferenceOrigin::IndexedEvent);
        }
        ImGui::BeginDisabled(ui.SelectedResult < 0);
        if (ImGui::Button("Open demo"))
            ActivateDemoSearchResult(context, false);
        ImGui::SameLine();
        if (ImGui::Button("Open and seek to event"))
            ActivateDemoSearchResult(context, true);
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
    ImGui::EndTable();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Bookmarks"))
    {
    const auto roots = library.Roots();
    std::string bookmarkRootSignature;
    for (const auto &root : roots)
    {
        bookmarkRootSignature += DemoBookmarkEditorKey(root);
        bookmarkRootSignature.push_back('\n');
    }
    if (ui.BookmarkRootSignature != bookmarkRootSignature)
    {
        ui.BookmarkRootSignature = std::move(bookmarkRootSignature);
        RequestDemoBookmarkListRefresh(ui);
        if (!ui.BookmarkSourceRoot.empty() &&
            std::find(roots.begin(), roots.end(), ui.BookmarkSourceRoot) == roots.end())
            ui.BookmarkSourceRoot.clear();
    }
    if (DrawDemoLibraryAccentHeader(context, "Demo bookmarks", bookmarkAccent,
            context.OverlayPaths.demoLibrary.BookmarksOpen))
    {
        DrawDemoLibraryAccentLabel("BOOKMARK BROWSER", bookmarkAccent,
            "Native bookmarks across configured source folders");
        PollDemoBookmarkListRefresh(ui, roots);
        if (ui.BookmarkWorker.valid())
        {
            TextSecondary(ui.BookmarkScanIncludesJsonOnly
                ? "Scanning per-demo JSON files for recovery entries. Existing results remain available until the scan completes."
                : "Reading folder-wide _events.txt files. Existing results remain available until the refresh completes.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Cancel bookmark scan"))
            {
                if (ui.BookmarkCancel) ui.BookmarkCancel->store(true);
                ++ui.BookmarkRequestGeneration;
                ui.BookmarkListDirty = false;
                ui.BookmarkListStatus = "Bookmark scan cancellation requested.";
            }
        }
        else if (!ui.BookmarkListStatus.empty())
            TextSecondary("%s", ui.BookmarkListStatus.c_str());
        if (ui.BookmarkRetryBlocked && !ui.BookmarkWorker.valid() && ImGui::SmallButton("Retry bookmark scan"))
            RequestDemoBookmarkListRefresh(ui, ui.BookmarkScanIncludesJsonOnly);
        ImGui::SetNextItemWidth(230.0f);
        if (ImGui::BeginCombo("Bookmark source folder", ui.BookmarkSourceRoot.empty()
                ? "All source folders"
                : DemoLibraryUniqueSourceFolderLabel(ui.BookmarkSourceRoot, roots).c_str()))
        {
            if (ImGui::Selectable("All source folders", ui.BookmarkSourceRoot.empty()))
            {
                ui.BookmarkSourceRoot.clear();
                ui.SelectedBookmarkResult = -1;
                ui.BookmarkFilterGeneration = 0;
            }
            for (const auto &root : roots)
            {
                const auto label = DemoLibraryUniqueSourceFolderLabel(root, roots);
                ImGui::PushID(root.u8string().c_str());
                if (ImGui::Selectable(label.c_str(), ui.BookmarkSourceRoot == root))
                {
                    ui.BookmarkSourceRoot = root;
                    ui.SelectedBookmarkResult = -1;
                    ui.BookmarkFilterGeneration = 0;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", root.u8string().c_str());
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Refresh bookmarks"))
        {
            RequestDemoBookmarkListRefresh(ui);
        }
        ImGui::SameLine();
        if (ImGui::Button("Find JSON-only bookmarks"))
        {
            RequestDemoBookmarkListRefresh(ui, true);
        }
        if (ui.BookmarkJsonOnlyRecoveryLoaded)
            TextSecondary("%zu JSON-only recovery bookmark(s) included.", ui.BookmarkJsonOnlyRecoveryCount);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##bookmark_query", "Search bookmark label, demo name, folder or tick...",
            ui.BookmarkQuery, sizeof(ui.BookmarkQuery));

        const auto query = DemoBookmarkSearchLower(ui.BookmarkQuery);
        if (ui.BookmarkFilterGeneration != ui.BookmarkResultsGeneration ||
            ui.BookmarkFilterQuery != query || ui.BookmarkFilterRoot != ui.BookmarkSourceRoot)
        {
            ui.VisibleBookmarkResults.clear();
            ui.VisibleBookmarkResults.reserve(ui.BookmarkResults.size());
            for (std::size_t i = 0; i < ui.BookmarkResults.size(); ++i)
            {
                const auto &bookmark = ui.BookmarkResults[i];
                if (!ui.BookmarkSourceRoot.empty() && bookmark.SourceRoot != ui.BookmarkSourceRoot)
                    continue;
                if (!query.empty() && bookmark.SearchKey.find(query) == std::string::npos)
                    continue;
                ui.VisibleBookmarkResults.push_back(i);
            }
            ui.BookmarkFilterQuery = query;
            ui.BookmarkFilterRoot = ui.BookmarkSourceRoot;
            ui.BookmarkFilterGeneration = ui.BookmarkResultsGeneration;
        }
        const auto &visibleBookmarks = ui.VisibleBookmarkResults;
        const bool showBookmarkEmptyState = !roots.empty() &&
            ui.BookmarkListLoaded && !ui.BookmarkListDirty && !ui.BookmarkWorker.valid() &&
            !ui.BookmarkRetryBlocked && query.empty() && visibleBookmarks.empty();
        TextSecondary("%zu matching bookmarks | %zu total", visibleBookmarks.size(), ui.BookmarkResults.size());
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.25f, 0.19f, 0.09f, 0.48f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.34f, 0.25f, 0.11f, 0.62f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.42f, 0.30f, 0.12f, 0.74f));
        if (showBookmarkEmptyState)
        {
            if (ImGui::BeginChild("Demo bookmark results", ImVec2(0, 190), true))
            {
                TextSecondary("No bookmarks found.");
                ImGui::TextWrapped(
                    "Bookmarks are listed from _events.txt. Per-demo .json files are needed to load and edit bookmark details; "
                    "keep both alongside the demos in the indexed folder.");
            }
        }
        else if (ImGui::BeginChild("Demo bookmark results", ImVec2(0, 190), true))
        {
            const float width = ImGui::GetContentRegionAvail().x;
            ImGui::Columns(5, "DemoBookmarkResultsColumns", false);
            ImGui::SetColumnWidth(0, width * 0.23f);
            ImGui::SetColumnWidth(1, width * 0.22f);
            ImGui::SetColumnWidth(2, width * 0.27f);
            ImGui::SetColumnWidth(3, width * 0.10f);
            TextSecondary("SOURCE FOLDER"); ImGui::NextColumn();
            TextSecondary("DEMO"); ImGui::NextColumn();
            TextSecondary("BOOKMARK"); ImGui::NextColumn();
            TextSecondary("TICK"); ImGui::NextColumn();
            TextSecondary("RECORDED"); ImGui::NextColumn();
            ImGui::Separator();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(visibleBookmarks.size()));
            while (clipper.Step())
            {
                for (int displayIndex = clipper.DisplayStart; displayIndex < clipper.DisplayEnd; ++displayIndex)
                {
                    const auto resultIndex = visibleBookmarks[static_cast<std::size_t>(displayIndex)];
                    const auto &bookmark = ui.BookmarkResults[resultIndex];
                    ImGui::PushID(static_cast<int>(resultIndex));
                    const auto sourceLabel = DemoLibraryUniqueSourceFolderLabel(bookmark.SourceRoot, roots);
                    const auto demoName = bookmark.DemoFile.filename().u8string();
                    const bool bookmarkSelected = ui.SelectedBookmarkResult == static_cast<int>(resultIndex);
                    const bool bookmarkRowClicked = ImGui::Selectable(
                        sourceLabel.c_str(), bookmarkSelected,
                        ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick);
                    const ImVec2 bookmarkRowMin = ImGui::GetItemRectMin();
                    const ImVec2 bookmarkRowMax = ImGui::GetItemRectMax();
                    if (bookmarkSelected)
                        ImGui::GetWindowDrawList()->AddRectFilled(
                            ImVec2(bookmarkRowMin.x + 1.0f, bookmarkRowMin.y + 2.0f),
                            ImVec2(bookmarkRowMin.x + 3.5f, bookmarkRowMax.y - 2.0f),
                            ImGui::GetColorU32(bookmarkAccent), 1.25f);
                    if (bookmarkRowClicked)
                    {
                        ui.SelectedBookmarkResult = static_cast<int>(resultIndex);
                        ui.BookmarkDemoFile = bookmark.DemoFile;
                        ui.BookmarkSelectedTick = bookmark.Tick;
                        ui.BookmarkSelectedLabel = bookmark.Label;
                        ui.BookmarkSelectedRecordedAt = bookmark.RecordedAt;
                        ui.BookmarkSelectedJsonEventIndex = bookmark.JsonEventIndex;
                        ui.BookmarkSelectedMasterLineIndex = bookmark.MasterLineIndex;
                        ui.BookmarkSelectionPending = true;
                        auto &editor = GetDemoBookmarkEditor(bookmark.DemoFile);
                        if (editor.Document.Loaded)
                        {
                            int selectedIndex = -1;
                            for (std::size_t n = 0; n < editor.Document.Bookmarks.size(); ++n)
                            {
                                const auto &candidate = editor.Document.Bookmarks[n];
                                if ((bookmark.MasterLineIndex != NoDemoBookmarkIndex &&
                                     candidate.MasterLineIndex == bookmark.MasterLineIndex) ||
                                    (bookmark.MasterLineIndex == NoDemoBookmarkIndex &&
                                     bookmark.JsonEventIndex != NoDemoBookmarkIndex &&
                                     candidate.JsonEventIndex == bookmark.JsonEventIndex) ||
                                    (bookmark.MasterLineIndex == NoDemoBookmarkIndex &&
                                     bookmark.JsonEventIndex == NoDemoBookmarkIndex &&
                                     candidate.Tick == bookmark.Tick && candidate.Label == bookmark.Label &&
                                     candidate.RecordedAt == bookmark.RecordedAt))
                                {
                                    selectedIndex = static_cast<int>(n);
                                    break;
                                }
                            }
                            SelectDemoBookmark(editor, selectedIndex);
                            ui.BookmarkSelectionPending = false;
                        }
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                            ActivateDemoBookmark(context, bookmark.DemoFile, bookmark.Tick,
                                                 context.OverlayPaths.demoLibrary.BookmarkSeekWithLeadIn);
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bookmark.SourceRoot.u8string().c_str());
                    ImGui::NextColumn();
                    TextSecondary("%s", demoName.c_str());
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bookmark.DemoFile.u8string().c_str());
                    ImGui::NextColumn();
                    ImGui::TextColored(ImVec4(0.94f, 0.77f, 0.48f, 1.0f), "%s", bookmark.Label.c_str());
                    ImGui::NextColumn();
                    ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.53f, 1.0f), "%d", bookmark.Tick);
                    ImGui::NextColumn();
                    TextSecondary("%s", bookmark.RecordedAt.empty()
                ? (bookmark.MasterLineIndex == NoDemoBookmarkIndex ? "JSON only" : "-")
                : bookmark.RecordedAt.c_str());
                    ImGui::NextColumn();
                    ImGui::PopID();
                }
            }
            ImGui::Columns(1);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(3);
        if (!ui.BookmarkListStatus.empty()) TextSecondary("%s", ui.BookmarkListStatus.c_str());

        if (!ui.BookmarkDemoFile.empty())
        {
            auto &selectedBookmarkEditor = GetDemoBookmarkEditor(ui.BookmarkDemoFile);
            if (ui.BookmarkSelectionPending && selectedBookmarkEditor.Document.Loaded)
            {
                int selectedIndex = -1;
                for (std::size_t i = 0; i < selectedBookmarkEditor.Document.Bookmarks.size(); ++i)
                {
                    const auto &candidate = selectedBookmarkEditor.Document.Bookmarks[i];
                    if ((ui.BookmarkSelectedMasterLineIndex != NoDemoBookmarkIndex &&
                         candidate.MasterLineIndex == ui.BookmarkSelectedMasterLineIndex) ||
                        (ui.BookmarkSelectedMasterLineIndex == NoDemoBookmarkIndex &&
                         ui.BookmarkSelectedJsonEventIndex != NoDemoBookmarkIndex &&
                         candidate.JsonEventIndex == ui.BookmarkSelectedJsonEventIndex) ||
                        (ui.BookmarkSelectedMasterLineIndex == NoDemoBookmarkIndex &&
                         ui.BookmarkSelectedJsonEventIndex == NoDemoBookmarkIndex &&
                         candidate.Tick == ui.BookmarkSelectedTick &&
                         candidate.Label == ui.BookmarkSelectedLabel &&
                         candidate.RecordedAt == ui.BookmarkSelectedRecordedAt))
                    {
                        selectedIndex = static_cast<int>(i);
                        break;
                    }
                }
                SelectDemoBookmark(selectedBookmarkEditor, selectedIndex);
                ui.BookmarkSelectionPending = false;
            }
            int suggestedBookmarkTick = ui.BookmarkSelectedTick >= 0 ? ui.BookmarkSelectedTick : 0;
            const bool bookmarkPlaybackMatches = BookmarkDemoMatchesPlayback(context, ui.BookmarkDemoFile);
            if (bookmarkPlaybackMatches)
                GetCurrentDemoTick(suggestedBookmarkTick);
            ImGui::Separator();
            TextSecondary("Selected demo: %s", ui.BookmarkDemoFile.u8string().c_str());
            DrawDemoBookmarkEditor(context, ui.BookmarkDemoFile, "Edit selected demo bookmarks", suggestedBookmarkTick,
                                   bookmarkPlaybackMatches, true);

            const DemoBookmarkListEntry *selectedBookmarkForQuickAdd = nullptr;
            if (ui.SelectedBookmarkResult >= 0 &&
                static_cast<std::size_t>(ui.SelectedBookmarkResult) < ui.BookmarkResults.size())
            {
                const auto &candidate = ui.BookmarkResults[static_cast<std::size_t>(ui.SelectedBookmarkResult)];
                if (DemoBookmarkResultMatchesSelection(candidate, ui))
                    selectedBookmarkForQuickAdd = &candidate;
            }
            if (selectedBookmarkForQuickAdd)
            {
                std::string bookmarkMap;
                advancedfx::DemoLibrary::Entry bookmarkEntry;
                if (library.FindEntry(selectedBookmarkForQuickAdd->DemoFile, bookmarkEntry))
                    bookmarkMap = bookmarkEntry.Map;
                DrawDemoCollectionQuickAdd("bookmark",
                    selectedBookmarkForQuickAdd->DemoFile, selectedBookmarkForQuickAdd->SourceRoot,
                    selectedBookmarkForQuickAdd->Tick, selectedBookmarkForQuickAdd->Label,
                    bookmarkMap, 0, 0.0,
                    advancedfx::DemoCollections::ReferenceOrigin::NativeBookmark);
            }
        }
        else
            TextSecondary("Select a bookmark above to edit its demo's native bookmarks.");
    }
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Collections"))
    {
    RefreshDemoLibraryUiSnapshot(ui, library);
    const auto &roots = ui.LibrarySnapshotRoots;
    const auto &entries = ui.LibrarySnapshotEntries;
    const advancedfx::DemoLibrary::SearchResult *selectedSearchResult =
        ui.SelectedResult >= 0 && static_cast<std::size_t>(ui.SelectedResult) < ui.Results.size()
            ? &ui.Results[static_cast<std::size_t>(ui.SelectedResult)] : nullptr;
    DrawDemoLibrarySectionDivider();
    DrawDemoCollectionsPanel(context, roots, entries, selectedSearchResult);
    if (!g_DemoLibraryUi.SearchStatus.empty())
        ImGui::TextWrapped("%s", g_DemoLibraryUi.SearchStatus.c_str());
    if (g_DemoLibraryUi.LastSearchDiagnostics.EntriesVisited ||
        g_DemoLibraryUi.LastSearchDiagnostics.SearchRowsExamined)
    {
        const auto &stats = g_DemoLibraryUi.LastSearchDiagnostics;
        TextSecondary("Search scan: %zu demos visited | %zu rows examined | %llu ms total",
            stats.EntriesVisited, stats.SearchRowsExamined,
            static_cast<unsigned long long>(stats.TotalMilliseconds));
    }
        ImGui::EndTabItem();
    }
    EndSubTabBar();
}


} // namespace CameraOverlay
} // namespace AfxHookSource

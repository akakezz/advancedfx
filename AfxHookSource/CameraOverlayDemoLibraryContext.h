#pragma once

// Internal shared state and dependency boundary for the CameraOverlay Demo Library UI.
// This header is private to AfxHookSource; it is not part of the public CameraOverlay API.

#include <shared/CommandSystem.h>
#include <shared/DemoTimeline.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

class WrpVEngineClient;

namespace AfxHookSource
{
namespace CameraOverlay
{

struct DemoLibraryOverlaySettings
{
	std::string Query, DemoFilter, MapFilter, EventFilter, ConditionFilter;
	std::string PlayerFilter, WeaponFilter, AttackerNameFilter, VictimNameFilter, AssisterNameFilter;
	std::string SearchSourceRoot, BookmarkQuery, BookmarkSourceRoot;
	std::string BookmarkDemoFile, BookmarkSelectedLabel, BookmarkSelectedRecordedAt;
	std::string CollectionSourceFilter;
	std::string SelectedResultFile, SelectedResultSourceRoot, SelectedResultName;
	std::string SequencerEventSearch, SequencerEventCondition, SequencerEventPlayerName;
	std::string SequencerEventAttackerName, SequencerEventVictimName, SequencerEventAssisterName;
	unsigned long long SelectedCollectionId = 0, SelectedReferenceId = 0;
	unsigned long long SelectedResultSummaryHash = 0;
	unsigned long long SequencerEventCategoriesMask = 0x3f7ull;
	unsigned long long BookmarkSelectedJsonEventIndex = ~0ull;
	int BookmarkSelectedTick = -1;
	int SelectedResultTick = -1;
	int SequencerDetailsTab = 0;
	int SequencerEventAttackerClass = 0, SequencerEventVictimClass = 0, SequencerEventAssisterClass = 0;
	int SequencerEventAttackerTeam = 0, SequencerEventVictimTeam = 0, SequencerEventAssisterTeam = 0;
	int SequencerEventSpecialKill = 0, SequencerEventMoment = 0, SequencerEventDeathCause = 0;
	int SequencerEventDeathCritical = 0, SequencerEventMedigunType = 0;
	int SequencerEventPlayerClass = 0, SequencerEventPlayerTeam = 0;
	int NewMomentEndTick = -1;
	bool SourceFoldersOpen = true;
	bool NetworkDiagnosticsOpen = true;
	bool IndexingOptionsOpen = true;
	bool AdvancedFiltersOpen = true;
	bool EventBrowseOpen = false;
	bool BookmarksOpen = true;
	bool CollectionsOpen = true;
	bool IndexBreakdownOpen = false;
	bool MostCommonDerivedEventsOpen = false;
	bool UninterpretedPropertiesOpen = false;
	bool EventsTabAdvancedFiltersOpen = false;
	bool SequencerEventAirshotsOnly = false, SequencerEventRecorderOnly = false;
	std::map<std::string, bool> SourceFolderOpen;
	std::map<std::string, bool> BookmarkEditorOpen;
	int AttackerClassFilter = 0, VictimClassFilter = 0, AssisterClassFilter = 0;
	int AttackerTeamFilter = 0, VictimTeamFilter = 0, AssisterTeamFilter = 0;
	int SpecialKillFilter = 0, MomentFilter = 0, DeathCauseFilter = 0, DeathCriticalFilter = 0;
	int MedigunTypeFilter = 0, PlayerClassFilter = 0, PlayerTeamFilter = 0;
	int MinTick = -1, MaxTick = -1, EventLeadTicks = 132, EventBrowseCategory = 0;
	unsigned long long CategoriesMask = (1ull << (advancedfx::DemoTimeline::CategoryCount - 1)) - 1ull;
	bool AirshotsOnly = false, RecorderDeathsOnly = false;
	bool AutoIndexOpenedDemos = true;
	bool BookmarkSeekWithLeadIn = false;
};
struct OverlayPathsSettings
{
	std::string campathDir, recordBrowseDir, demoDir;
	DemoLibraryOverlaySettings demoLibrary;
};

struct SequencerTimeline
{
	std::future<advancedfx::DemoTimeline::Index> Worker;
	std::shared_ptr<std::atomic_bool> Cancel;
	std::shared_ptr<std::atomic<float>> Progress;
	std::filesystem::path Pending;
	advancedfx::DemoTimeline::Index Index;
	std::vector<size_t> Filtered;
	bool Categories[advancedfx::DemoTimeline::CategoryCount] = {true, true, true, false, true, true, true, true, true, true, false}, RecorderOnly = false, FilterDirty = true;
	char Search[128] = {};
	int EventAttackerClass = 0, EventVictimClass = 0, EventAssisterClass = 0;
	int EventAttackerTeam = 0, EventVictimTeam = 0, EventAssisterTeam = 0;
	int EventSpecialKill = 0, EventMoment = 0, EventDeathCause = 0, EventDeathCritical = 0, EventMedigunType = 0;
	bool EventAirshotsOnly = false;
	char EventCondition[128] = {};
	char EventPlayerName[96] = {}, EventAttackerName[96] = {};
	char EventVictimName[96] = {}, EventAssisterName[96] = {};
	int EventPlayerClass = 0, EventPlayerTeam = 0;
	int SelectedTick = -1;
	unsigned long long DragCommand = 0;
	int DragCommandTick = 0, DragMouseTick = 0;
	unsigned long long SelectedCommand = 0, DraftRevision = ~0ull, DraftId = 0;
	CommandSystem::TickMarker Draft;
	char CommandName[129] = {}, CommandBody[16385] = {};
	std::filesystem::path CommandsFile;
	std::string Status;
	bool FocusEvents = false, FocusCommands = false;
	bool AutoIndex = true, MarkerContext = false, ContextEvent = false;
	int ContextTick = 0, EventLeadTicks = 132, GoToTick = 0;
    bool DragBookmarkActive = false;
    std::string DragBookmarkFileKey;
    int DragBookmarkIndex = -1, DragBookmarkOriginalTick = 0;
    int DragBookmarkMouseStart = 0, DragBookmarkPendingTick = 0;
	std::string RequestedDemo;
	std::filesystem::path PlaybackFile;
	std::filesystem::file_time_type IndexedStamp{};
	~SequencerTimeline()
	{
		if (Cancel)
			Cancel->store(true);
	}
};

struct DemoLibraryOverlayContext
{
	OverlayPathsSettings &OverlayPaths;
	SequencerTimeline &Sequencer;
	bool &LockKeyTimes;
	WrpVEngineClient *EngineClient = nullptr;

	std::function<void()> SaveOverlayPreferences;
	std::function<void(const char *)> ExecuteClientCommand;
	std::function<void(int)> GoToDemoTick;
	std::function<bool(int)> TryGoToDemoTick;
	std::function<void(int)> PreviewSeekTick;
	std::function<void(const std::filesystem::path &)> StartTimelineIndex;
	std::function<bool()> TimelineMatchesDemo;
	std::function<int(int)> EventSeekTick;
	std::function<void()> EnsureDemoLibrary;
};

} // namespace CameraOverlay
} // namespace AfxHookSource

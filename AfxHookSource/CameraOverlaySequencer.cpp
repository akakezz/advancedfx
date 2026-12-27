#include "CameraOverlaySequencer.h"
#include "CameraOverlayDemoLibrary.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace AfxHookSource
{
namespace CameraOverlay
{

static SequencerTimeline g_SequencerTimeline;

SequencerTimeline &GetSequencerTimeline()
{
	return g_SequencerTimeline;
}

void StartTimelineIndex(const std::filesystem::path &file)
{
	auto &state = GetSequencerTimeline();
	if (state.Worker.valid())
	{
		state.Pending = file;
		state.Cancel->store(true);
		return;
	}
	state.Index = {};
	state.Index.File = file;
	state.Filtered.clear();
	state.SelectedTick = -1;
	state.FilterDirty = true;
	state.Cancel = std::make_shared<std::atomic_bool>(false);
	state.Progress = std::make_shared<std::atomic<float>>(0.0f);
	auto cancel = state.Cancel;
	auto progress = state.Progress;
	try
	{
		state.Worker = std::async(std::launch::async, [file, cancel, progress]() {
			return advancedfx::DemoTimeline::Read(file, *cancel, *progress);
		});
	}
	catch (const std::exception &e)
	{
		state.Index.Error = e.what();
	}
}

void AutoIndexRequestedDemo(const DemoLibraryOverlayContext &context)
{
	auto &state = GetSequencerTimeline();
	if (state.RequestedDemo.empty())
		return;
	auto name = std::move(state.RequestedDemo);
	state.RequestedDemo.clear();
	if (!context.GameDirectory)
		return;
	try
	{
		std::filesystem::path file(name);
		if (!file.has_extension())
			file += ".dem";
		if (file.is_relative())
		{
			const char *directory = context.GameDirectory();
			if (!directory || !*directory)
				return;
			file = file.lexically_normal();
			auto game = std::filesystem::absolute(directory).lexically_normal();
			while (game.filename().empty() && game.parent_path() != game)
				game = game.parent_path();
			std::vector<std::filesystem::path> candidates{game / file};
			// Source/UI may report tf/name.dem instead of name.dem. Avoid tf/tf.
			if (_stricmp(file.begin()->string().c_str(), game.filename().string().c_str()) == 0)
				candidates.insert(candidates.begin(), game.parent_path() / file);
			candidates.push_back(std::filesystem::absolute(file));
			std::error_code error;
			auto found = std::find_if(candidates.begin(), candidates.end(), [&](const auto &candidate) {
				error.clear();
				return std::filesystem::is_regular_file(candidate, error);
			});
			if (found == candidates.end())
			{
				state.Status = "Automatic event indexing could not find " + name +
					" in the game directory: " + game.string() + ". Use Open demo... to select it.";
				return;
			}
			file = *found;
		}
		file = std::filesystem::weakly_canonical(file);
		state.PlaybackFile = file;
		if (!state.AutoIndex)
			return;
		if (state.Worker.valid() && state.Index.File == file && !state.Cancel->load())
		{
			state.Pending.clear();
			return;
		}
		if (!state.Worker.valid() && state.Index.File == file && state.Index.Error.empty() &&
		    std::filesystem::last_write_time(file) == state.IndexedStamp)
			return;
        EnsureDemoLibrary();
        if (!state.Worker.valid())
        {
            advancedfx::DemoTimeline::Index cached;
            if (GetDemoLibrary().LoadCached(file, cached))
            {
                state.Index = std::move(cached);
                state.Filtered.clear();
                state.SelectedTick = -1;
                state.FilterDirty = true;
                state.Status = "Loaded event index from persistent cache.";
                state.IndexedStamp = std::filesystem::last_write_time(file);
                return;
            }
        }
		StartTimelineIndex(file);
	}
	catch (const std::exception &e)
	{
		state.Status = std::string("Automatic event indexing: ") + e.what();
	}
}

void PollTimelineIndex()
{
	auto &state = GetSequencerTimeline();
	if (state.Worker.valid() && state.Worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
	{
		try
		{
			state.Index = state.Worker.get();
		}
		catch (const std::exception &e)
		{
			state.Index.Error = e.what();
		}
		state.FilterDirty = true;
		if (state.Index.Error.empty())
		{
            EnsureDemoLibrary();
            if (!GetDemoLibrary().SaveCached(state.Index))
                state.Status = "Event index completed, but its persistent cache could not be written.";
            else
                state.Status.clear();
			std::error_code error;
			state.IndexedStamp = std::filesystem::last_write_time(state.Index.File, error);
		}
		if (!state.Pending.empty())
		{
			auto next = state.Pending;
			state.Pending.clear();
			StartTimelineIndex(next);
		}
	}
}

bool TimelineMatchesDemo(const DemoLibraryOverlayContext &context)
{
	const auto &state = GetSequencerTimeline();
	const auto &index = state.Index;
	if (!context.IsPlayingDemo || !context.IsPlayingDemo() ||
	    index.File.empty() || !index.Error.empty())
		return false;
	// A matching canonical playback path is the strongest identity signal.
	// Some custom-map POV demos expose a differently normalized engine level
	// name, so do not reject the exact file solely because its map strings differ.
	// Keep the tick-count check even for path matches to guard against stale state.
	bool samePlaybackFile = false;
	if (!state.PlaybackFile.empty())
	{
		// Canonicalizing a path can touch a slow or network-backed filesystem.
		// The active playback/index paths are stable for a demo session, so do
		// that I/O only when either raw path changes, not on every overlay frame.
		static std::filesystem::path lastPlaybackPath, lastIndexPath;
		static bool identityResolved = false, identityMatches = false;
		if (!identityResolved || lastPlaybackPath != state.PlaybackFile || lastIndexPath != index.File)
		{
			std::error_code playbackError, indexError;
			const auto playback = std::filesystem::weakly_canonical(state.PlaybackFile, playbackError);
			const auto indexed = std::filesystem::weakly_canonical(index.File, indexError);
			identityMatches = !playbackError && !indexError && playback == indexed;
			lastPlaybackPath = state.PlaybackFile;
			lastIndexPath = index.File;
			identityResolved = true;
		}
		if (!identityMatches)
			return false;
		samePlaybackFile = true;
	}
	const int totalTicks = context.PlayingDemoTotalTicks ? context.PlayingDemoTotalTicks() : -1;
	if (totalTicks < 0 || totalTicks != index.TotalTicks)
		return false;
	if (samePlaybackFile)
		return true;
	const char *level = context.PlayingDemoLevelName ? context.PlayingDemoLevelName() : nullptr;
	return level && advancedfx::DemoTimeline::SameMap(level, index.Map);
}

void FilterTimelineEvents()
{
	auto &state = GetSequencerTimeline();
	if (!state.FilterDirty)
		return;
	state.Filtered.clear();
	std::string search = state.Search;
	for (auto &c : search)
		if ('A' <= c && c <= 'Z')
			c = char(c - 'A' + 'a');
	advancedfx::DemoTimeline::TextMatcher textMatcher(search);
	auto lower = [](std::string value) {
		for (auto &c : value)
			if ('A' <= c && c <= 'Z')
				c = char(c - 'A' + 'a');
		return value;
	};
	const auto playerName = lower(state.EventPlayerName);
	const auto attackerName = lower(state.EventAttackerName);
	const auto victimName = lower(state.EventVictimName);
	const auto assisterName = lower(state.EventAssisterName);
	auto fieldContains = [&](const advancedfx::DemoTimeline::Event &event, const char *field,
	                         const std::string &needle) {
		if (needle.empty()) return true;
		const auto *found = advancedfx::DemoTimeline::GetField(event, field);
		return found && lower(*found).find(needle) != std::string::npos;
	};
	for (size_t i = 0; i < state.Index.Events.size(); ++i)
	{
		const auto &event = state.Index.Events[i];
		if (!state.Categories[int(event.Kind)] || (state.RecorderOnly && !event.RecorderDeath))
			continue;
		if (!textMatcher.Matches(event))
			continue;
		if (!fieldContains(event, "player_name", playerName) ||
			!fieldContains(event, "attacker_name", attackerName) ||
			!fieldContains(event, "victim_name", victimName) ||
			!fieldContains(event, "assister_name", assisterName))
			continue;
		if (!advancedfx::DemoTimeline::MatchesRoleStateFilters(event, state.Index, "player",
			g_DemoClassValues[state.EventPlayerClass], g_DemoTeamValues[state.EventPlayerTeam]) ||
			!advancedfx::DemoTimeline::MatchesRoleStateFilters(event, state.Index, "attacker",
			g_DemoClassValues[state.EventAttackerClass], g_DemoTeamValues[state.EventAttackerTeam]) ||
			!advancedfx::DemoTimeline::MatchesRoleStateFilters(event, state.Index, "victim",
			g_DemoClassValues[state.EventVictimClass], g_DemoTeamValues[state.EventVictimTeam]) ||
			!advancedfx::DemoTimeline::MatchesRoleStateFilters(event, state.Index, "assister",
			g_DemoClassValues[state.EventAssisterClass], g_DemoTeamValues[state.EventAssisterTeam]) ||
			!advancedfx::DemoTimeline::MatchesSpecialKill(event,
			    g_DemoSpecialKillValues[state.EventSpecialKill]) ||
			!advancedfx::DemoTimeline::MatchesDeathType(event, g_DemoDeathCauseValues[state.EventDeathCause]) ||
			!advancedfx::DemoTimeline::MatchesDeathCritical(event, g_DemoDeathCriticalValues[state.EventDeathCritical]) ||
			!advancedfx::DemoTimeline::MatchesCondition(event, state.EventCondition) ||
			!advancedfx::DemoTimeline::MatchesMoment(event, g_DemoMomentValues[state.EventMoment]) ||
			(state.EventAirshotsOnly && !advancedfx::DemoTimeline::MatchesMoment(event, "airshot")) ||
			(state.EventMedigunType > 0 &&
			    (!advancedfx::DemoTimeline::MatchesMoment(event, "medigun_charge_drop") ||
			     !advancedfx::DemoTimeline::MatchesMedigunType(event,
			        g_DemoMedigunTypeValues[state.EventMedigunType]))))
			continue;
		state.Filtered.push_back(i);
	}
	state.FilterDirty = false;
}

int EventSeekTick(int tick)
{
	return (std::max)(0, tick - (std::max)(0, GetSequencerTimeline().EventLeadTicks));
}

} // namespace CameraOverlay
} // namespace AfxHookSource

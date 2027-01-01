// Adapted from Paper (papesgit/advancedfx), shared/overlay/OverlayDx9.cpp.
// MIT license; see shared/overlay/PORTING.md for provenance and scope.
#include "MirvCam.h"
#include "CameraOverlay.h"
#include "CameraOverlayDemoLibrary.h"
#include "CameraOverlaySequencer.h"
#include "CameraOverlayRecording.h"
#include "CameraOverlayPlayerRepairTrack.h"
#include "CameraOverlayWorkRangeTrack.h"
#include "CameraOverlayCommandMarkerTrack.h"
#include "CameraOverlayDemoEventTrack.h"
#include "RecordingResolution.h"
#include "Tf2RenderPass.h"
#include "CampathDrawer.h"
#include "Gui.h"
#include "MirvCalcs.h"
#include "MirvCam.h"
#include "MirvTime.h"
#include "RenderView.h"
#include "WrpVEngineClient.h"
#include "addresses.h"
#include <cerrno>
#include <climits>
#include "hlaeFolder.h"
#include "stdafx.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <cstdint>
#include <cstdarg>
#include <cstring>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <future>
#include <iterator>
#include <utility>
#include <cctype>
#include <shared/CommandSystem.h>
#include <shared/DemoTimeline.h>
#include <shared/DemoLibrary.h>
#include <shared/DemoBookmarks.h>
#include <shared/DemoCollections.h>
#include <shared/PlayerRepair.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <shared/AfxConsole.h>

#include <shared/overlay/third_party/imgui_filebrowser/imfilebrowser.h>
#include <shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h>
#include <shared/overlay/third_party/imguizmo/ImGuizmo.h>
#include <shellapi.h>
#include <string>
#include <vector>
extern WrpVEngineClient *g_VEngineClient;
extern CommandSystem g_CommandSystem;
extern bool GetCurrentDemoTick(int &);
extern bool GetCurrentDemoTime(double &);
extern bool GetDemoTickFromClientTime(double, double, int &);
extern bool MirvFix_SetPovScreenOverlay(bool);
extern bool MirvFix_GetPovScreenOverlay();
extern bool MirvFix_PovScreenOverlayAvailable();
extern bool MirvFix_SetRecorderSoundPosition(bool);
extern bool MirvFix_GetRecorderSoundPosition();
namespace AfxHookSource
{
namespace CameraOverlay
{
// Shared help tooltips wrap to a width that fits inside the active desktop viewport.
void DrawOverlayTooltip(const char *text)
{
	if (!text || !*text)
		return;

	const ImGuiViewport *viewport = ImGui::GetMainViewport();
	const ImGuiStyle &style = ImGui::GetStyle();
	const float workWidth = viewport && viewport->WorkSize.x > 0.0f
		? viewport->WorkSize.x : ImGui::GetIO().DisplaySize.x;
	const float safeWidth = (std::max)(1.0f,
		workWidth - 2.0f * style.DisplaySafeAreaPadding.x);
	const float maxWidth = (std::min)(640.0f, safeWidth);
	const float wrapWidth = (std::max)(1.0f, maxWidth - 2.0f * style.WindowPadding.x);

	ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(maxWidth, FLT_MAX));
	if (ImGui::BeginTooltip())
	{
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapWidth);
		ImGui::TextUnformatted(text);
		ImGui::PopTextWrapPos();
		ImGui::EndTooltip();
	}
}

// Keep secondary guidance compact. The marker shares the preceding row when
// there is room; the full explanation remains available on hover.
static void DrawOverlayHint(const char *text)
{
	if (!text || !*text)
		return;

	const ImVec2 itemMin = ImGui::GetItemRectMin();
	const ImVec2 itemMax = ImGui::GetItemRectMax();
	const float contentRight = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
	const float markerWidth = ImGui::CalcTextSize("?").x + ImGui::GetStyle().ItemSpacing.x;
	if (itemMax.x > itemMin.x && itemMax.y > itemMin.y &&
		itemMax.x + markerWidth <= contentRight)
		ImGui::SameLine();

	TextSecondary("?");
	if (ImGui::IsItemHovered())
		DrawOverlayTooltip(text);
}
static std::atomic_bool g_Open{false}, g_MouseLook{false};
static std::recursive_mutex g_SceneMutex;
static advancedfx::SceneCache g_SceneCache;
static bool g_SceneRecord = false, g_ScenePreview = false;
static double g_SceneCursor = 0;
static bool g_SceneDrivingCamera = false;
static bool g_ScenePlayerModels = false, g_ScenePlayerFilter = false;
struct ScenePlayerSelection
{
	int Index;
	std::string Name;
};
static std::map<int, ScenePlayerSelection>
    g_ScenePlayers; // Demo-local user ID -> identity, never only a slot.
static bool g_SceneSmoothAnimation = true;
static bool g_SceneProjectiles = false, g_SceneWeapons = false, g_SceneCosmetics = false;
static bool g_SceneRagdolls = false, g_SceneGibs = false;
static bool g_SceneBuildings = false, g_SceneProps = false;
static std::string g_ScenePoseStatus = "Pose capture disabled.";
static std::shared_ptr<const std::string> g_SceneModelStatus;
static void SceneModelStatus(const std::string &value)
{
	auto previous = std::atomic_load(&g_SceneModelStatus);
	if (!previous || *previous != value)
		std::atomic_store(&g_SceneModelStatus, std::make_shared<const std::string>(value));
}
static std::atomic_bool g_SceneDrawModels{true};
static advancedfx::SceneCache::DrawingOptions g_SceneDrawing;
static std::atomic_ullong g_SceneDrawEpoch{0};

// Window/device callbacks only publish state; engine resources stay on the engine thread.
static std::atomic_bool g_SceneFocused{true}, g_SceneDeviceReady{false};
static std::atomic_ullong g_SceneLifecycleEpoch{0};
static unsigned long long g_SceneReadyEpoch = 0;
static unsigned g_SceneReadyFrames = 0;
void SceneCacheFocus(bool focused)
{
	if (g_SceneFocused.exchange(focused) != focused)
	{
		++g_SceneLifecycleEpoch;
		++g_SceneDrawEpoch;
	}
}
void SceneCacheDevicePresent(bool success)
{
	if (g_SceneDeviceReady.exchange(success) != success)
	{
		++g_SceneLifecycleEpoch;
		++g_SceneDrawEpoch;
	}
}
static bool SceneCanDrawModels()
{
	return g_SceneFocused.load() && g_SceneDeviceReady.load() &&
	       g_SceneReadyEpoch == g_SceneLifecycleEpoch.load() && g_SceneReadyFrames >= 2;
}

static unsigned long long g_ScenePoseCaptured = 0, g_ScenePoseFailures = 0;
static bool SceneResolvePlayer(int index, int &user, ScenePlayerSelection &selection)
{
	char name[128];
	if (index < 1 || index > Mirv_Tf2_GetMaxPlayers() ||
	    !Mirv_Tf2_GetPlayerInfo(index, name, sizeof(name), &user) || user <= 0)
		return false;
	selection = {index, name};
	return true;
}
static bool ScenePlayerMatches(std::uint64_t user, int index = -1)
{
	if (!g_ScenePlayerFilter)
		return true;
	auto found = g_ScenePlayers.find(int(user));
	return found != g_ScenePlayers.end() && (index < 0 || found->second.Index == index);
}
static bool SceneSelectPosePlayer(int index)
{
	std::map<int, ScenePlayerSelection> selected;
	if (index > 0)
	{
		int user;
		ScenePlayerSelection player;
		if (!SceneResolvePlayer(index, user, player))
			return false;
		selected.emplace(user, std::move(player));
	}
	else if (index < -1)
		return false;
	g_ScenePlayerModels = index != 0;
	g_ScenePlayerFilter = index > 0;
	g_ScenePlayers = std::move(selected);
	g_ScenePoseStatus = "Capture preferences updated; changes affect future frames.";
	return true;
}
static ImGui::FrameIndexType g_SequencerFrame = 0;
// Session-local demo tick work range. Video/playback uses [In, Out); cache
// capture includes the Out sample so a cached loop can interpolate to it.
static int g_WorkIn = -1, g_WorkOut = -1;
static WorkRangeTimelineTrack g_WorkRangeTimelineTrack;
static bool g_WorkLoop = false;
static double g_WorkLoopFirst = 0, g_WorkLoopLast = 0;
static std::uint64_t g_WorkLoopRevision = 0;
enum class WorkTransport { Idle, Playback, Armed, Starting, Recording };
static WorkTransport g_WorkTransport = WorkTransport::Idle;
static bool g_WorkDispatching = false;
static int g_WorkPreviousTick = -1;
static std::chrono::steady_clock::time_point g_WorkStartDeadline;
static std::string g_WorkStatus;
static bool WorkRangeValid() { return g_WorkIn >= 0 && g_WorkOut > g_WorkIn; }
static bool WorkRangeBusy() { return g_WorkTransport != WorkTransport::Idle || g_WorkLoop; }
static int g_SceneLastTick = -1;
static bool g_SceneRangeEnabled = false;
static int g_SceneRangeFirst = 0, g_SceneRangeLast = 660;
static unsigned long long g_SceneCaptureFrames = 0;
static double g_SceneCaptureMs = 0, g_SceneCaptureTotalMs = 0, g_SceneCapturePeakMs = 0;
static double g_SceneCaptureFirstTime = 0, g_SceneCaptureLastTime = 0;
static void SceneResetProfile()
{
	g_SceneCaptureFrames = 0;
	g_SceneCaptureMs = g_SceneCaptureTotalMs = g_SceneCapturePeakMs = 0;
	g_SceneCaptureFirstTime = g_SceneCaptureLastTime = 0;
}
static bool SceneCaptureTick(int tick)
{
	if (g_SceneRangeEnabled)
	{
		if (g_SceneRangeFirst < 0 || g_SceneRangeLast < g_SceneRangeFirst)
		{
			g_SceneRecord = false;
			g_ScenePoseStatus = "Invalid capture range: end must be at or after start.";
			return false;
		}
		if (tick > g_SceneRangeLast)
		{
			g_SceneRecord = false;
			g_ScenePoseStatus = "Capture range passed; recording stopped. Only observed ticks were retained.";
			return false;
		}
		if (tick < g_SceneRangeFirst)
			return false;
	}
	return tick != g_SceneLastTick;
}
static int g_SceneScrubRate = 0;
static auto g_SceneScrubLast = std::chrono::steady_clock::now();
static double SceneTickInterval();
static void ScenePreviewTick(int tick);
static void ScenePreviewTime(double time);

static std::size_t SceneCacheBudgetBytes()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	return g_SceneCache.Limit();
}
static void SetSceneCacheBudgetBytes(std::size_t bytes)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	g_SceneCache.SetLimit(bytes);
}

struct SceneCacheTimelineSnapshot
{
	bool Preview = false;
	bool HasFrames = false;
	double Cursor = 0;
	double FirstClientTime = 0, LastClientTime = 0;
};

// Read the small UI-facing clock/bounds values atomically with respect to cache
// capture. Callers must not retain references into SceneCache after this returns.
static SceneCacheTimelineSnapshot GetSceneCacheTimelineSnapshot()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	SceneCacheTimelineSnapshot result;
	result.Preview = g_ScenePreview;
	result.Cursor = g_SceneCursor;
	const auto &frames = g_SceneCache.Frames();
	if (!frames.empty())
	{
		result.HasFrames = true;
		result.FirstClientTime = frames.front().ClientTime;
		result.LastClientTime = frames.back().ClientTime;
	}
	return result;
}

// Check the actual recorded clock, including internal gaps. A first sample
// within the In tick is acceptable; Out needs coverage for interpolation.
static bool WorkCacheBounds(double &first, double &last)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	const auto &frames = g_SceneCache.Frames();
	const double interval = SceneTickInterval();
	if (!WorkRangeValid() || frames.empty() || !std::isfinite(interval) || interval <= 0) return false;
	first = g_WorkIn * interval; last = g_WorkOut * interval;
	if (frames.front().DemoTime >= first + interval || frames.back().DemoTime < last - 1e-9) return false;
	first = (std::max)(first, frames.front().DemoTime);
	last = (std::min)(last, frames.back().DemoTime);
	if (!(last > first)) return false;
	auto it = std::lower_bound(frames.begin(), frames.end(), first,
		[](const auto &frame, double time){ return frame.DemoTime < time; });
	if (it != frames.begin()) --it;
	for (auto next = std::next(it); next != frames.end() && it->DemoTime < last; ++it, ++next)
		if (next->DemoTime > first && next->DemoTime - it->DemoTime > .1) return false;
	return true;
}
static double WorkWrapTime(double time, double first, double last)
{
	const double length = last - first;
	if (time >= first && time < last) return time;
	double offset = std::fmod(time - first, length);
	return first + (offset < 0 ? offset + length : offset);
}

static std::shared_ptr<const advancedfx::SceneCache::Frame> g_SceneView;
static bool g_SceneSampleReady = false, g_SceneSampleSmooth = false, g_SceneSamplePreview = false;
static std::uint64_t g_SceneSampleRevision = 0;
static double g_SceneSampleCursor = 0;
static void SceneClearHistory()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	++g_SceneDrawEpoch;
	g_SceneSampleReady = false;
	g_SceneCache.Clear();
	g_SceneDrawing.BoundEntities.clear();
	g_ScenePoseCaptured = g_ScenePoseFailures = 0;
	SceneResetProfile();
	g_SceneLastTick = -1;
	g_SceneScrubRate = 0;
	if (g_WorkLoop) g_WorkStatus = "Cached loop stopped: cache cleared.";
	g_WorkLoop = false;
	std::atomic_store(&g_SceneModelStatus, std::shared_ptr<const std::string>{});
	std::atomic_store(&g_SceneView, std::shared_ptr<const advancedfx::SceneCache::Frame>{});
}
std::shared_ptr<const advancedfx::SceneCache::Frame> SceneCacheView()
{
	return std::atomic_load(&g_SceneView);
}
bool SceneCachePreviewActive() { std::lock_guard<std::recursive_mutex> lock(g_SceneMutex); return g_ScenePreview; }
void VisitCameraSceneFrames(
	const std::function<void(const std::deque<advancedfx::SceneCache::Frame> &, std::uint64_t)> &visitor)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	visitor(g_SceneCache.Frames(), g_SceneCache.Revision());
}
bool SampleCameraScene(double clientTime, advancedfx::SceneCache::Frame &frame)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	const auto &frames = g_SceneCache.Frames();
	static auto revision = ~g_SceneCache.Revision();
	static bool sorted = false;
	if (revision != g_SceneCache.Revision())
	{
		revision = g_SceneCache.Revision();
		sorted = std::is_sorted(frames.begin(), frames.end(),
								[](const auto &a, const auto &b) { return a.ClientTime < b.ClientTime; });
	}
	if (sorted)
	{
		auto right = std::lower_bound(frames.begin(), frames.end(), clientTime,
									  [](const auto &f, double t) { return f.ClientTime < t; });
		if (right != frames.end() && std::abs(right->ClientTime - clientTime) < 1e-9)
		{
			frame = *right;
			return true;
		}
		if (right == frames.begin() || right == frames.end())
			return false;
		const auto &left = *std::prev(right);
		const double f = (clientTime - left.ClientTime) / (right->ClientTime - left.ClientTime);
		return g_SceneCache.Sample(left.DemoTime + f * (right->DemoTime - left.DemoTime), frame, .1, 256,
								   true);
	}
	for (size_t i = 0; i < frames.size(); ++i)
	{
		const auto &a = frames[i];
		if (std::abs(a.ClientTime - clientTime) < 1e-9)
		{
			frame = a;
			return true;
		}
		if (i + 1 < frames.size())
		{
			const auto &b = frames[i + 1];
			if (a.ClientTime < clientTime && clientTime < b.ClientTime)
			{
				const double f = (clientTime - a.ClientTime) / (b.ClientTime - a.ClientTime);
				return g_SceneCache.Sample(a.DemoTime + f * (b.DemoTime - a.DemoTime), frame, .1, 256, true);
			}
		}
	}
	return false;
}
double EditingClientTime(double liveTime)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (!g_ScenePreview) return liveTime;
	auto view = SceneCacheView();
	if (view)
		return view->ClientTime;
	// Missing entity coverage must not switch a cached sequence to the live clock.
	const auto &frames = g_SceneCache.Frames();
	if (frames.empty())
		return liveTime;
	auto right =
		std::lower_bound(frames.begin(), frames.end(), g_SceneCursor,
						 [](const advancedfx::SceneCache::Frame &f, double t) { return f.DemoTime < t; });
	if (right == frames.begin())
		return right->ClientTime + g_SceneCursor - right->DemoTime;
	if (right == frames.end())
		return frames.back().ClientTime + g_SceneCursor - frames.back().DemoTime;
	const auto &left = *std::prev(right);
	const double f = (g_SceneCursor - left.DemoTime) / (right->DemoTime - left.DemoTime);
	return left.ClientTime + f * (right->ClientTime - left.ClientTime);
}
void SceneCacheFrame(bool capture)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (capture)
	{
		Mirv_Tf2_SceneRenderFrame();
		const auto epoch = g_SceneLifecycleEpoch.load();
		if (g_SceneReadyEpoch != epoch)
		{
			g_SceneReadyEpoch = epoch;
			g_SceneReadyFrames = 0;
		}
		if (g_SceneFocused.load() && g_SceneDeviceReady.load())
			g_SceneReadyFrames = (std::min)(g_SceneReadyFrames + 1, 2u);
		else
			g_SceneReadyFrames = 0;
	}
	int tick;
	double time;
	if (capture)
	{
		auto now = std::chrono::steady_clock::now();
		double elapsed = std::chrono::duration<double>(now - g_SceneScrubLast).count();
		g_SceneScrubLast = now;
		if (g_WorkLoop)
		{
			if (!g_ScenePreview || !g_VEngineClient || !g_VEngineClient->IsPlayingDemo() ||
				g_VEngineClient->IsDrawingLoadingImage())
				g_WorkLoop = false;
			else if (g_WorkLoopRevision != g_SceneCache.Revision())
			{
				g_WorkLoop = WorkCacheBounds(g_WorkLoopFirst, g_WorkLoopLast);
				g_WorkLoopRevision = g_SceneCache.Revision();
			}
			if (g_WorkLoop)
				ScenePreviewTime(WorkWrapTime(g_SceneCursor + std::clamp(elapsed, 0.0, .1),
					g_WorkLoopFirst, g_WorkLoopLast));
			else
				g_WorkStatus = "Cached loop stopped: preview or coverage changed.";
		}
		if (g_ScenePreview && g_SceneScrubRate && !g_SceneCache.Frames().empty() && g_VEngineClient &&
		    g_VEngineClient->IsPlayingDemo() && !g_VEngineClient->IsDrawingLoadingImage())
		{
			const double first = g_SceneCache.Frames().front().DemoTime;
			const double last = g_SceneCache.Frames().back().DemoTime;
			ScenePreviewTime(std::clamp(g_SceneCursor + g_SceneScrubRate * std::clamp(elapsed, 0.0, .1) *
			                                                SceneTickInterval(),
			                            first, last));
		}
	}
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo())
	{
		if (capture)
			Mirv_Tf2_ReleaseSceneMaterials();
		if (g_ScenePreview)
			++g_SceneDrawEpoch;
		g_SceneSampleReady = false;
		g_ScenePreview = false;
		g_SceneScrubRate = 0;
		g_WorkLoop = false;
		std::atomic_store(&g_SceneView, std::shared_ptr<const advancedfx::SceneCache::Frame>{});
		return;
	}
	if (capture && g_SceneDeviceReady.load() && g_SceneRecord && !g_VEngineClient->IsSkippingDemo() &&
	    GetCurrentDemoTick(tick) && GetCurrentDemoTime(time) && SceneCaptureTick(tick))
	{
		const auto captureStart = std::chrono::steady_clock::now();
		if (g_SceneLastTick >= 0 && tick < g_SceneLastTick)
		{
			++g_SceneDrawEpoch;
			SceneResetProfile();
		}
		advancedfx::SceneCache::Frame frame;
		frame.DemoTime = time;
		frame.ClientTime = g_MirvTime.GetTime();
		if (auto globals = g_Hook_VClient_RenderView.GetGlobals())
			MirvCam_CaptureCameras(frame.ClientTime, globals->framecount_get(),
								   globals->absoluteframetime_get(), frame.Cameras);
		size_t selectedSeen = 0;
		std::vector<MirvTf2SceneEntity> entities;
		Mirv_Tf2_CollectSceneEntities(g_SceneProjectiles, g_SceneWeapons, g_SceneCosmetics, g_SceneRagdolls,
		                              g_SceneGibs, g_SceneBuildings, g_SceneProps, entities);
		unsigned int playerPoses = 0, projectilePoses = 0, weaponPoses = 0, cosmeticPoses = 0, failures = 0;
		unsigned int ragdollPoses = 0, gibPoses = 0, buildingPoses = 0, propPoses = 0;
		std::string lastIssue;
		for (auto &row : entities)
		{
			auto &entity = row.Snapshot;
			const bool player = entity.Category == MIRV_TF2_ENTITY_PLAYER;
			const bool selected = player && ScenePlayerMatches(entity.Identity, row.Index);
			selectedSeen += selected;
			if (player && !selected)
				continue; // A restrictive filter also excludes unselected player proxies.
			const bool gear =
			    entity.Category == MIRV_TF2_ENTITY_WEAPON || entity.Category == MIRV_TF2_ENTITY_COSMETIC;
			if (gear && entity.OwnerIdentity && !(entity.OwnerIdentity >> 63) &&
			    !ScenePlayerMatches(entity.OwnerIdentity))
				continue;

			if ((player && g_ScenePlayerModels && selected) ||
			    (entity.Category == MIRV_TF2_ENTITY_PROJECTILE && g_SceneProjectiles) || gear ||
			    (entity.Category == MIRV_TF2_ENTITY_RAGDOLL && g_SceneRagdolls) ||
			    (entity.Category == MIRV_TF2_ENTITY_GIB && g_SceneGibs) ||
			    (entity.Category == MIRV_TF2_ENTITY_BUILDING && g_SceneBuildings) ||
			    (entity.Category == MIRV_TF2_ENTITY_PROP && g_SceneProps))
			{
				std::string status;
				if (Mirv_Tf2_CaptureScenePose(row.Index, entity, status, row.ObservedObject))
				{
					++g_ScenePoseCaptured;
					if (player)
						++playerPoses;
					else if (entity.Category == MIRV_TF2_ENTITY_WEAPON)
						++weaponPoses;
					else if (entity.Category == MIRV_TF2_ENTITY_COSMETIC)
						++cosmeticPoses;
					else if (entity.Category == MIRV_TF2_ENTITY_RAGDOLL)
						++ragdollPoses;
					else if (entity.Category == MIRV_TF2_ENTITY_GIB)
						++gibPoses;
					else if (entity.Category == MIRV_TF2_ENTITY_BUILDING)
						++buildingPoses;
					else if (entity.Category == MIRV_TF2_ENTITY_PROP)
						++propPoses;
					else
						++projectilePoses;
				}
				else
				{
					++g_ScenePoseFailures;
					++failures;
					lastIssue = "Entity " + std::to_string(row.Index) + ": " + status;
				}
			}
			frame.Entities.push_back(std::move(entity));
		}
		if (g_ScenePlayerModels || g_SceneProjectiles || g_SceneRagdolls || g_SceneGibs || g_SceneBuildings ||
		    g_SceneProps || g_SceneWeapons || g_SceneCosmetics)
		{
			g_ScenePoseStatus =
			    "Tick " + std::to_string(tick) + ": " + std::to_string(playerPoses) + " player poses, " +
			    std::to_string(projectilePoses) + " projectile poses, " + std::to_string(weaponPoses) +
			    " weapon poses, " + std::to_string(cosmeticPoses) + " cosmetic poses, " +
			    std::to_string(ragdollPoses) + " ragdoll poses, " + std::to_string(gibPoses) +
			    " gib poses, " + std::to_string(buildingPoses) + " building poses, " +
			    std::to_string(propPoses) + " prop poses; " + std::to_string(failures) + " unavailable.";
			if (!lastIssue.empty())
				g_ScenePoseStatus += " " + lastIssue;
		}
		if (g_ScenePlayerFilter && g_ScenePlayerModels && selectedSeen < g_ScenePlayers.size())
			g_ScenePoseStatus += " " + std::to_string(selectedSeen) + "/" +
			                     std::to_string(g_ScenePlayers.size()) + " selected players available.";
		if (!g_SceneCache.Append(std::move(frame)))
			g_ScenePoseStatus = "Scene frame rejected (invalid data or payload budget too small).";
		g_SceneLastTick = tick;
		g_SceneCaptureMs =
		    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - captureStart)
		        .count();
		g_SceneCaptureTotalMs += g_SceneCaptureMs;
		g_SceneCapturePeakMs = (std::max)(g_SceneCapturePeakMs, g_SceneCaptureMs);
		if (!g_SceneCaptureFrames++)
			g_SceneCaptureFirstTime = time;
		g_SceneCaptureLastTime = time;
		if (g_SceneRangeEnabled && tick == g_SceneRangeLast)
		{
			g_SceneRecord = false;
			g_ScenePoseStatus += " Capture range complete; recording stopped.";
		}
	}
	// Reuse the published sample when idle; capture and render retirement above still run.
	if (g_SceneSampleReady && g_SceneSampleRevision == g_SceneCache.Revision() &&
	    g_SceneSampleCursor == g_SceneCursor && g_SceneSampleSmooth == g_SceneSmoothAnimation &&
	    g_SceneSamplePreview == g_ScenePreview)
		return;
	g_SceneSampleReady = true;
	g_SceneSampleRevision = g_SceneCache.Revision();
	g_SceneSampleCursor = g_SceneCursor;
	g_SceneSampleSmooth = g_SceneSmoothAnimation;
	g_SceneSamplePreview = g_ScenePreview;
	advancedfx::SceneCache::Frame frame;
	bool valid = false;
	if (g_ScenePreview)
	{
		valid = g_SceneCache.Sample(g_SceneCursor, frame, .1, 256, g_SceneSmoothAnimation);
	}
	std::atomic_store(&g_SceneView,
	                  valid ? std::make_shared<const advancedfx::SceneCache::Frame>(std::move(frame))
	                        : std::shared_ptr<const advancedfx::SceneCache::Frame>{});
}
// IStudioRender is an engine-thread front end: let Source queue its immutable
// draw state. Calling that front end in a render-worker functor races the game.

std::shared_ptr<const std::vector<advancedfx::SceneCache::Line>> SceneCacheLines()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	static std::shared_ptr<const advancedfx::SceneCache::Frame> last;
	static advancedfx::SceneCache::DrawingOptions previous;
	static std::uint64_t revision = ~0ull;
	static std::shared_ptr<const std::vector<advancedfx::SceneCache::Line>> lines;
	const auto view = SceneCacheView();
	if (!view || !SceneCanDrawModels())
	{
		last.reset();
		lines.reset();
		return {};
	}
	auto options = g_SceneDrawing;
	options.Meshes = g_SceneDrawModels.load();
	if (last != view || !(previous == options) || revision != g_SceneCache.Revision())
	{
		last = view;
		previous = options;
		revision = g_SceneCache.Revision();
		lines = std::make_shared<const std::vector<advancedfx::SceneCache::Line>>(
		    g_SceneCache.Drawing(*view, options));
	}
	return lines;
}
void SceneCacheDrawModels()
{
	if (!g_SceneDrawModels.load() || !SceneCanDrawModels())
		return;
	std::shared_ptr<const advancedfx::SceneCache::Frame> view;
	unsigned long long epoch;
	{
		// Read the frame and its invalidation epoch together. Release the lock
		// before queueing: render-thread callbacks must never wait on UI state.
		std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
		view = SceneCacheView();
		epoch = g_SceneDrawEpoch.load();
	}
	if (!view)
		return;
	if (std::none_of(view->Entities.begin(), view->Entities.end(), [](const auto &entity) {
		    return entity.ModelPose && entity.ModelPose->ModelInfo->WireEdges.empty();
	    }))
	{
		const bool brush = std::any_of(view->Entities.begin(), view->Entities.end(), [](const auto &entity) {
			return entity.ModelPose && !entity.ModelPose->ModelInfo->WireEdges.empty();
		});
		SceneModelStatus(brush ? "Drawing cached brush meshes through the shared line renderer."
		                       : "No cached mesh at this cursor. Enable a model category and record this "
		                         "interval again. Optional bounds remain available.");
		return;
	}
	std::string status = "No cached model could be submitted.";
	for (const auto &entity : view->Entities)
	{
		if (!g_SceneDrawModels.load() || !SceneCanDrawModels() || epoch != g_SceneDrawEpoch.load())
			return;
		if (entity.ModelPose && entity.ModelPose->ModelInfo->WireEdges.empty())
		{
			const auto found =
			    std::lower_bound(view->Entities.begin(), view->Entities.end(), entity.OwnerIdentity,
				                 [](const auto &row, std::uint64_t id) { return row.Identity < id; });
			const auto owner = entity.OwnerIdentity && found != view->Entities.end() &&
			                           found->Identity == entity.OwnerIdentity
			                       ? &*found
			                       : nullptr;
			Mirv_Tf2_DrawScenePose(entity, status, owner);
		}
	}
	if (epoch == g_SceneDrawEpoch.load())
		SceneModelStatus(status);
}
// Diagnostics report the actual sampled representation, not just the toggle.
static std::string SceneAnimationSummary(const advancedfx::SceneCache::Entity &entity)
{
	if (!entity.ModelPose)
		return "Player/entity " + std::to_string(entity.Identity) + ": no cached model pose (bounds only)";
	const auto &pose = *entity.ModelPose;
	if (!pose.ModelInfo->WireEdges.empty())
		return "Brush mesh " + pose.ModelInfo->Name + ": " +
		       std::to_string(pose.ModelInfo->WireVertices.size()) + " vertices, " +
		       std::to_string(pose.ModelInfo->WireEdges.size()) + " wire edges.";
	std::string text =
	    (entity.Category == 0 ? "Player user " : "Entity handle ") +
	    std::to_string(entity.Category == 0 ? entity.Identity : (entity.Identity & 0xffffffff)) + " | " +
	    pose.ModelInfo->Name + ": ";
	if (pose.Local.empty())
		text += "world-only pose (nearest); capture a fresh interval";
	else if (pose.BlendFraction < 0)
		text += "recorded/nearest pose; " + std::to_string(pose.Fixed.size()) + " preserved bone exceptions";
	else
	{
		char fraction[32];
		std::snprintf(fraction, sizeof(fraction), "%.3f", pose.BlendFraction);
		text += "blend " + std::string(fraction) + "; " + std::to_string(pose.BlendedBones) + " blended, " +
		        std::to_string(pose.HeldBones) + " preserved bones";
	}
	if (pose.BlendFraction >= 0 && pose.HeldBones > pose.Fixed.size())
		text += "\n  Additional preserved bones cross an adjacent exception or scale-handedness boundary.";
	for (size_t i = 0; i < (std::min)(size_t(8), pose.Fixed.size()); ++i)
	{
		const auto &fixed = pose.Fixed[i];
		text += "\n  Bone " + std::to_string(fixed.Index);
		if (!pose.ModelInfo->BoneNames.empty() && !pose.ModelInfo->BoneNames[fixed.Index].empty())
			text += " (" + pose.ModelInfo->BoneNames[fixed.Index] + ")";
		text += ": ";
		text += advancedfx::SceneCache::FallbackName(fixed.Reason);
		text += fixed.World ? "; recorded world transform" : "; recorded parent-relative transform";
	}
	if (pose.Fixed.size() > 8)
		text += "\n  More preserved bones: " + std::to_string(pose.Fixed.size() - 8);
	return text;
}
static double SceneTickInterval()
{
	auto gl = g_Hook_VClient_RenderView.GetGlobals();
	return gl && gl->interval_per_tick_get() > 0 ? gl->interval_per_tick_get() : 1.0 / 66.0;
}
static void ScenePreviewTime(double time)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	const double interval = SceneTickInterval();
	const int tick = int(std::floor(time / interval + 1e-9));
	g_SequencerFrame = tick;
	g_SceneCursor = time;
	const auto &frames = g_SceneCache.Frames();
	if (!frames.empty() && tick >= int(std::floor(frames.front().DemoTime / interval)) &&
	    tick <= int(std::floor(frames.back().DemoTime / interval)))
		g_SceneCursor = std::clamp(g_SceneCursor, frames.front().DemoTime, frames.back().DemoTime);
	SceneCacheFrame(false);
	auto view = SceneCacheView();
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	if (view && !MirvCam_RigPreviewActive() && MirvCampathPreview_IsActive() && path.CanEval())
	{
		const bool driving = std::exchange(g_SceneDrivingCamera, true);
		MirvCampathPreview_SetTime(view->ClientTime - path.GetOffset());
		g_SceneDrivingCamera = driving;
	}
}
static void ScenePreviewTick(int tick)
{
	ScenePreviewTime(tick * SceneTickInterval());
}
// Native campath navigation retains its exact keyframe time and selection. Map
// its clock back into recorded scene time without evaluating the camera again.
void SceneCacheFollowCameraTime(double clientTime)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	const auto &frames = g_SceneCache.Frames();
	if (!g_ScenePreview || g_SceneDrivingCamera || MirvCam_RigPreviewActive() || frames.empty() ||
		!std::isfinite(clientTime))
		return;
	const auto current = SceneCacheView();
	if (current && current->ClientTime == clientTime)
		return;
	if (g_WorkLoop) { g_WorkLoop = false; g_WorkStatus = "Cached loop paused."; }
	const auto *nearest = &frames.front();
	double demoTime = 0;
	bool mapped = false;
	for (size_t i = 0; i < frames.size(); ++i)
	{
		const auto &a = frames[i];
		if (std::abs(a.ClientTime - clientTime) < std::abs(nearest->ClientTime - clientTime))
			nearest = &a;
		if (a.ClientTime == clientTime)
		{
			demoTime = a.DemoTime;
			mapped = true;
			break;
		}
		if (i + 1 == frames.size())
			continue;
		const auto &b = frames[i + 1];
		if (a.ClientTime < clientTime && clientTime < b.ClientTime)
		{
			const double f = (clientTime - a.ClientTime) / (b.ClientTime - a.ClientTime);
			demoTime = a.DemoTime + f * (b.DemoTime - a.DemoTime);
			mapped = true;
			break;
		}
	}
	// Outside recorded coverage, keep the requested cursor but publish no scene;
	// never clamp the camera to a different key or use the live playback clock.
	if (!mapped)
		demoTime = nearest->DemoTime + clientTime - nearest->ClientTime;
	g_SceneCursor = demoTime;
	g_SequencerFrame = int(std::clamp(std::round(demoTime / SceneTickInterval()), 0.0, double(INT_MAX)));
	SceneCacheFrame(false);
}
void SceneCacheStopScrub()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	g_SceneScrubRate = 0;
	if (g_WorkLoop) { g_WorkLoop = false; g_WorkStatus = "Cached loop paused."; }
}
bool SceneCacheNavigationKey(unsigned int key, bool down)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (!g_ScenePreview || (key != VK_LEFT && key != VK_RIGHT && key != VK_UP && key != VK_DOWN &&
	                        key != VK_HOME && key != VK_END))
		return false;
	if (down && !g_SceneCache.Frames().empty())
	{
		SceneCacheStopScrub();
		int first = int(std::floor(g_SceneCache.Frames().front().DemoTime / SceneTickInterval()));
		int last = int(std::floor(g_SceneCache.Frames().back().DemoTime / SceneTickInterval()));
		int64_t target = g_SequencerFrame;
		if (key == VK_HOME)
			target = first;
		else if (key == VK_END)
			target = last;
		else if (key == VK_LEFT || key == VK_RIGHT)
			target += key == VK_LEFT ? -1 : 1;
		else
			target += (key == VK_DOWN ? -1 : 1) * int64_t(std::llround(1 / SceneTickInterval()));
		ScenePreviewTick(int(std::clamp(target, int64_t(first), int64_t(last))));
	}
	return true;
}
// Frame-driven held-key scrubbing keeps a fractional cache cursor. Taps still
// use SceneCacheNavigationKey and land on exact recorded demo ticks.
bool SceneCacheScrubKey(unsigned int key, double seconds)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (!g_ScenePreview || g_SceneCache.Frames().empty() || !std::isfinite(seconds) || seconds <= 0 ||
	    (key != VK_LEFT && key != VK_RIGHT && key != VK_UP && key != VK_DOWN))
		return false;
	const double interval = SceneTickInterval();
	const double step = (key == VK_LEFT    ? -1
	                     : key == VK_RIGHT ? 1
	                                       : (key == VK_UP ? 1 : -1) * std::llround(1 / interval));
	SceneCacheStopScrub();
	ScenePreviewTime(std::clamp(g_SceneCursor + step * (std::min)(seconds, .1) / .033 * interval,
	                            g_SceneCache.Frames().front().DemoTime,
	                            g_SceneCache.Frames().back().DemoTime));
	return true;
}
static void DrawSceneCoverage()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (!ImGui::BeginNeoTimelineEx("Scene Cache", nullptr, ImGuiNeoTimelineFlags_None)) return;
	const auto &frames = g_SceneCache.Frames();
	const double interval = SceneTickInterval();
	for (size_t i = 0; i < frames.size();)
	{
		size_t last = i;
		while (last+1 < frames.size() && frames[last+1].DemoTime-frames[last].DemoTime <= .1) ++last;
		int firstTick = int(std::floor(frames[i].DemoTime/interval));
		int lastTick = int(std::floor(frames[last].DemoTime/interval));
		if (lastTick >= firstTick) ImGui::NeoTimelineSpan(firstTick,lastTick,IM_COL32(70,190,220,180),"Recorded scene coverage");
		i = last+1;
	}
	int actualTick = 0;
	if (g_ScenePreview && GetCurrentDemoTick(actualTick))
		ImGui::NeoTimelineSpan(actualTick,actualTick,IM_COL32(180,180,180,180),"Actual demo position");
	ImGui::EndNeoTimeLine();
}
static bool g_Docking = true;
static bool g_OverlayDockTabCaptureRequested = false;
// Recording options remain independent of the active overlay tab.
static char g_RecordFps[64] = "60";
static bool g_RecordAutoResume = true, g_RecordAutoPause = true;
static bool g_RecordAutoClose = true, g_RecordAutoStopOnOpen = false;
static unsigned int g_RecordHotkey = 0; // Disabled until explicitly chosen.
static unsigned int g_RecordHotkeyMods = 0; // Shift=1, Ctrl=2, Alt=4
static bool g_RecordCapturingHotkey = false;
static void SaveOverlayPreferences();
static bool RecordModifierKey(unsigned int key)
{
	return key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT ||
		key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL ||
		key == VK_MENU || key == VK_LMENU || key == VK_RMENU ||
		key == VK_LWIN || key == VK_RWIN;
}
static unsigned int RecordModifiers()
{
	return (GetKeyState(VK_SHIFT) & 0x8000 ? 1u : 0u) |
		(GetKeyState(VK_CONTROL) & 0x8000 ? 2u : 0u) |
		(GetKeyState(VK_MENU) & 0x8000 ? 4u : 0u);
}
static std::string RecordHotkeyLabel()
{
	if (!g_RecordHotkey) return "Not bound";
	std::string result;
	if (g_RecordHotkeyMods & 2) result += "Ctrl+";
	if (g_RecordHotkeyMods & 1) result += "Shift+";
	if (g_RecordHotkeyMods & 4) result += "Alt+";
	char name[80] = {};
	const UINT scan = MapVirtualKeyA(g_RecordHotkey, MAPVK_VK_TO_VSC);
	const LONG code = LONG(scan) << 16;
	if (!scan || !GetKeyNameTextA(code, name, sizeof(name)))
		std::snprintf(name, sizeof(name), "VK %u", g_RecordHotkey);
	return result + name;
}
static std::atomic_bool g_RecordTogglePending{false};
static bool g_CurveKeyDrag = false, g_CancelGesture = false;
static std::unique_ptr<CamPathCollection::State> g_GestureStart;
static unsigned long long g_GestureOwner = 0, g_GestureRevision = 0;
static bool CancelEditGesture();
struct SpeedDrag
{
	int Index = -1;
	unsigned long long PathId = 0, Revision = 0;
	std::vector<CamPath::SpeedKey> Keys;
	double Duration = 0;
	float Maximum = 1;
};
static SpeedDrag g_SpeedDrag;
struct GizmoDrag
{
	bool HasModel = false, WasUsing = false, Changed = false;
	double KeyTime = 0;
	float Model[16] = {};
};
static GizmoDrag g_GizmoDrag;
struct TangentDrag
{
	struct Handle
	{
		size_t Index;
		CamPath::Channel Component;
		double Duration, Slope, Weight, ValuePerPixel;
	};
	std::vector<Handle> Handles;
	bool Outgoing = false, Group = false, MoveHandle = false, LengthOnly = false, Linked = true,
		 EditWeight = false;
	ImVec2 Mouse, LastMouse;
	double SecondsPerPixel = 0;
};
static TangentDrag g_TangentDrag;
static std::map<double, unsigned int> g_GraphChannels;
static unsigned long long g_GraphSelectionOwner = 0, g_GraphSelectionRevision = ~0ull;
static bool GraphChannelSelected(double time, int channel)
{
	const auto found = g_GraphChannels.find(time);
	return found != g_GraphChannels.end() && (found->second & (1u << channel));
}
static void SyncGraphSelection(CamPath &path)
{
	auto &document = g_Hook_VClient_RenderView.m_CamPaths;
	const auto owner = document.GetId(document.GetActive());
	if (owner == g_GraphSelectionOwner && g_GraphSelectionRevision == path.GetRevision())
		return;
	if (owner != g_GraphSelectionOwner)
		g_GraphChannels.clear();
	std::map<double, unsigned int> next;
	for (auto it = path.GetBegin(); it != path.GetEnd(); ++it)
		if (it.GetValue().Selected)
		{
			const auto found = g_GraphChannels.find(it.GetTime());
			next[it.GetTime()] = found == g_GraphChannels.end() ? 0x7f : found->second;
		}
	g_GraphChannels = std::move(next);
	g_GraphSelectionOwner = owner;
	g_GraphSelectionRevision = path.GetRevision();
}
static void PublishGraphSelection(CamPath &path)
{
	auto keys = path.CaptureState().Keys;
	for (auto &key : keys)
		key.second.Selected = g_GraphChannels.count(key.first) && g_GraphChannels.at(key.first) != 0;
	path.ReplaceKeys(keys);
	g_GraphSelectionRevision = path.GetRevision();
}

static void ResetSpeedDrag()
{
	g_SpeedDrag = SpeedDrag{};
}

static void EnsureEditGesture()
{
	if (g_GestureStart || !ImGui::IsMouseDown(0))
		return;
	auto &document = g_Hook_VClient_RenderView.m_CamPaths;
	g_GestureStart = std::make_unique<CamPathCollection::State>(document.CaptureState());
	g_GestureOwner = document.GetId(document.GetActive());
	g_GestureRevision = g_Hook_VClient_RenderView.m_CamPath.GetRevision();
}
static bool CancelEditGesture()
{
	if (!g_GestureStart && !g_CurveKeyDrag && g_SpeedDrag.Index < 0 && !g_GizmoDrag.HasModel &&
		!g_GizmoDrag.WasUsing && g_TangentDrag.Handles.empty())
		return false;
	g_GestureStart.reset();
	g_CurveKeyDrag = false;
	g_GizmoDrag = GizmoDrag{};
	g_TangentDrag = {};
	ResetSpeedDrag();
	g_CancelGesture = true;
	if (ImGui::GetCurrentContext())
		ImGui::ClearActiveID();
	g_Hook_VClient_RenderView.m_CamPaths.FinishEdit();
	return true;
}
static bool g_GraphRightCtrlHeld = false, g_GraphRightCtrlChord = false;
static bool g_Autosave = true;
static double g_AutosaveSeconds = 30;
static std::filesystem::path g_RecoveryFile;
static CamPathCollection::State g_RecoverySnapshot;
static bool g_RecoveryWritten = false;
static double g_RecoveryNextSave = 0;
static std::vector<std::filesystem::path> g_RecoveryCandidates;
static std::string g_DocumentStatus;
static void UpdateRecovery(bool force);
static void CancelCommandMarkerDrag();
static void SaveOverlayPreferences();
static bool g_RecordingPreferencesRestorePending = false;
static void RestoreRecordingPreferences();

bool IsOpen()
{
	return g_Open;
}
void SetOpen(bool value)
{
	if (value && !g_Open && g_RecordAutoStopOnOpen && Recording::IsActive())
		g_RecordTogglePending.store(true);
	const bool wasOpen = g_Open.load();
	if (value && !wasOpen && g_Docking)
		g_OverlayDockTabCaptureRequested = true;
	if (!value)
	{
		FinishEdit();
		g_CurveKeyDrag = false;
		g_GestureStart.reset();
		g_GraphRightCtrlHeld = false;
	}
	g_Open = value;
	if (!value)
		g_MouseLook = false;
	if (!value)
		UpdateRecovery(true);
	if (wasOpen && !value)
	{
		// Do not leave a hidden docked window as ImGui's navigation target.
		// DockNodeUpdateTabBar() derives the selected tab from NavWindow when it
		// belongs to the node, which would otherwise override the user's saved
		// tab when the overlay is shown again. Clearing focus does not change
		// the selected tab; it lets the dock node retain its own selection.
		if (ImGui::GetCurrentContext())
			ImGui::FocusWindow(nullptr);
		SaveOverlayPreferences();
		if (ImGui::GetCurrentContext())
		{
			ImGuiIO &io = ImGui::GetIO();
			if (io.IniFilename && *io.IniFilename)
				ImGui::SaveIniSettingsToDisk(io.IniFilename);
			else
				ImGui::MarkIniSettingsDirty();
		}
	}
}
bool IsMouseLook()
{
	return g_MouseLook;
}
void SetMouseLook(bool value)
{
	if (value && !g_MouseLook)
		CancelEditGesture();
	g_MouseLook = value;
}
static void HistoryObserve()
{
	g_Hook_VClient_RenderView.m_CamPaths.Observe();
}
void BeginEdit()
{
	g_Hook_VClient_RenderView.m_CamPaths.BeginEdit();
}
void FinishEdit()
{
	CancelCommandMarkerDrag();
	if (!CancelEditGesture())
		g_Hook_VClient_RenderView.m_CamPaths.FinishEdit();
	UpdateRecovery(false);
}
void UpdateHistory()
{
	HistoryObserve();
	if (!IsOpen())
		FinishEdit();
}
void HistoryUndo(bool redo)
{
	CancelEditGesture();
	ResetSpeedDrag();
	g_CurveKeyDrag = false;
	g_GestureStart.reset();
	g_CancelGesture = ImGui::GetCurrentContext() && ImGui::IsMouseDown(0);
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	// Commit pending path gestures before comparing their edit index to camera edits.
	paths.FinishEdit();
	const auto pathIndex = paths.LastHistoryIndex(redo);
	const auto cameraIndex = MirvCam_HistoryIndex(redo);
	if (cameraIndex && (!pathIndex || (redo ? cameraIndex < pathIndex : cameraIndex > pathIndex)))
		MirvCam_HistoryUndo(redo);
	else if (pathIndex)
		paths.Undo(redo);
}
static std::filesystem::path RecoveryDirectory()
{
#ifdef _WIN32
	const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
	if (local && *local) return std::filesystem::path(local) / L"advancedfx" / L"camera-recovery";
#else
	const char *local = std::getenv("LOCALAPPDATA");
	if (local && *local) return std::filesystem::u8path(local) / "advancedfx" / "camera-recovery";
#endif
	return std::filesystem::path(GetHlaeFolder()) / "camera-recovery";
}
static void ScanRecovery()
{
	g_RecoveryCandidates.clear();
	std::error_code error;
	const auto directory = RecoveryDirectory();
	if (!std::filesystem::is_directory(directory, error))
		return;
	for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end;
		 it.increment(error))
		if (it->is_regular_file(error) && it->path().extension() == ".xml" && it->path() != g_RecoveryFile)
			g_RecoveryCandidates.push_back(it->path());
	std::sort(g_RecoveryCandidates.begin(), g_RecoveryCandidates.end(),
			  [](const auto &a, const auto &b)
			  {
				  std::error_code ea, eb;
				  return std::filesystem::last_write_time(a, ea) > std::filesystem::last_write_time(b, eb);
			  });
}
static void NewRecoverySession()
{
	g_RecoverySnapshot = {};
	g_RecoveryWritten = false;
	g_RecoveryFile = RecoveryDirectory() /
					 ("campath-recovery-" +
					  std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".xml");
	ScanRecovery();
}
static void UpdateRecovery(bool force)
{
	if (!g_Autosave && !force)
		return;
	const double now =
		std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	// Idle frames must not touch the filesystem or traverse unchanged camera data.
	if (!force && (now < g_RecoveryNextSave || (ImGui::GetCurrentContext() && ImGui::IsMouseDown(0))))
		return;
	g_RecoveryNextSave = now + g_AutosaveSeconds;
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	std::error_code error;
	if (!paths.IsDirty())
	{
		if (g_RecoveryWritten)
		{
			std::filesystem::remove(g_RecoveryFile, error);
			if (!error)
			{
				g_RecoveryWritten = false;
				g_RecoverySnapshot = {};
			}
		}
		return;
	}
	auto snapshot = paths.CaptureState();
	if (g_RecoveryWritten && CamPathCollection::SameContent(snapshot, g_RecoverySnapshot))
		return;
	if (g_RecoveryFile.empty())
		NewRecoverySession();
	std::filesystem::create_directories(RecoveryDirectory(), error);
	if (error || !paths.SaveAll(g_RecoveryFile.wstring().c_str(), true))
		g_DocumentStatus = "Recovery autosave could not be written. Save your work to a writable folder.";
	else
	{
		g_RecoveryWritten = true;
		g_RecoverySnapshot = std::move(snapshot);
	}
}
void ResetProjectRecovery()
{
	NewRecoverySession();
}
void FlushRecovery()
{
	UpdateRecovery(true);
}
bool SaveDocument(const wchar_t *fileName, bool all)
{
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	const bool success = all ? paths.SaveAll(fileName) : paths.SaveOne(fileName);
	g_DocumentStatus =
		success ? "Saved camera paths." : "Could not save camera paths; the existing file was retained.";
	if (success)
		UpdateRecovery(true);
	return success;
}
bool LoadDocument(const wchar_t *fileName, bool all)
{
	UpdateRecovery(true);
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	const bool success = all ? paths.LoadAll(fileName) : paths.LoadOne(fileName);
	if (success)
		NewRecoverySession();
	g_DocumentStatus = success ? "Opened camera paths. Previous unsaved work remains recoverable."
							   : "Could not open camera paths; the current document was retained.";
	return success;
}
static double TickInterval()
{
	auto *globals = g_Hook_VClient_RenderView.GetGlobals();
	return globals ? globals->interval_per_tick_get() : 0;
}
static double UnwrapAngleNear(double value, double reference)
{
	double delta = std::fmod(value-reference, 360.0);
	if (delta > 180) delta -= 360;
	if (delta < -180) delta += 360;
	return reference+delta;
}
static inline void Afx_GetLastCameraData(double &x, double &y, double &z, double &rX, double &rY, double &rZ,
										 float &fov)
{
	x = g_Hook_VClient_RenderView.LastCameraOrigin[0];
	y = g_Hook_VClient_RenderView.LastCameraOrigin[1];
	z = g_Hook_VClient_RenderView.LastCameraOrigin[2];
	rX = g_Hook_VClient_RenderView.LastCameraAngles[0];
	rY = g_Hook_VClient_RenderView.LastCameraAngles[1];
	rZ = g_Hook_VClient_RenderView.LastCameraAngles[2];
	fov = (float)g_Hook_VClient_RenderView.LastCameraFov;
}

// Helpers mirroring the DX11 overlay API (Source 1 equivalents)
static inline float GetLastCameraFov()
{
	return (float)g_Hook_VClient_RenderView.LastCameraFov;
}
static inline float GetLastCameraRoll()
{
	return (float)g_Hook_VClient_RenderView.LastCameraAngles[2];
}

static inline void Afx_ExecClientCmd(const char *cmd)
{
	if (g_VEngineClient && cmd)
		g_VEngineClient->ClientCmd_Unrestricted(cmd);
}

static inline void Afx_GotoDemoTick(int tick)
{
	MirvCampathPreview_SeekTick(tick);
}

static inline bool Afx_TryGotoDemoTick(int tick)
{
	return MirvCampathPreview_SeekTick(tick);
}

static void StopWorkTransport(bool pause, const char *status);
namespace Recording
{
bool Toggle()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (!g_WorkDispatching && g_WorkTransport != WorkTransport::Idle)
	{
		StopWorkTransport(true, "Range stopped by recording toggle.");
		return true;
	}
	if (!g_VEngineClient)
		return false;
	if (IsActive())
	{
		std::string command = "mirv_streams record end; host_framerate 0";
		if (g_RecordAutoPause)
			command += "; demo_pause";
		g_VEngineClient->ClientCmd_Unrestricted(command.c_str());
	}
	else
	{
		if (!RecordingResolution::CanStart())
		{
			Tier0_Warning("Custom recording resolution is not verified. Apply or restore before recording.\n");
			return false;
		}
		if(SeparatePassSupported() && !SeparateConfigured() && !ScreenEnabled())g_VEngineClient->ClientCmd_Unrestricted("mirv_streams record screen enabled 1");
		const double fps = std::strtod(g_RecordFps, nullptr);
		const double rate = std::isfinite(fps) && fps >= 1 && fps <= 10000 ? fps : 60.0;
		char command[256];
		std::snprintf(command, sizeof(command),
			"host_framerate %.7g; mirv_streams record fps %.7g; mirv_streams record start%s",
			rate, rate, g_RecordAutoResume ? "; demo_resume" : "");
		g_VEngineClient->ClientCmd_Unrestricted(command);
		if (g_RecordAutoClose)
			AfxHookSource::Gui::SetOverlayOpen(false);
	}
	return true;
}
bool CaptureHotkey(unsigned int key)
{
	if (!g_RecordCapturingHotkey)
		return false;
	if (key == VK_ESCAPE)
	{
		g_RecordCapturingHotkey = false;
		return true;
	}
	if (key == VK_BACK)
	{
		g_RecordHotkey = 0;
		g_RecordHotkeyMods = 0;
		g_RecordCapturingHotkey = false;
		if (ImGui::GetCurrentContext()) { ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences(); }
		return true;
	}
	// Do not consume the operating system's window-management chords.
	if ((GetKeyState(VK_MENU) & 0x8000) &&
		(key == VK_TAB || key == VK_F4 || key == VK_ESCAPE))
		return false;
	if (key == VK_LWIN || key == VK_RWIN)
		return false;
	if (RecordModifierKey(key))
		return true;
	// F8 owns the overlay toggle, and Windows keys/system shortcuts are not
	// suitable single-key recording binds. Other keyboard keys are accepted.
	if (key == VK_F8 || key == VK_SNAPSHOT || key == VK_CANCEL)
		return true;
	g_RecordHotkey = key;
	g_RecordHotkeyMods = RecordModifiers();
	g_RecordCapturingHotkey = false;
	if (ImGui::GetCurrentContext()) { ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences(); }
	return true;
}
bool HandleHotkey(unsigned int key)
{
	if (g_RecordCapturingHotkey || !g_RecordHotkey || key != g_RecordHotkey ||
		RecordModifiers() != g_RecordHotkeyMods || !g_VEngineClient ||
		g_VEngineClient->Con_IsVisible() ||
		(ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput))
		return false;
	g_RecordTogglePending.store(true);
	return true;
}
} // namespace Recording

static void StopWorkTransport(bool pause, const char *status)
{
	const bool ownedRecording = g_WorkTransport == WorkTransport::Starting ||
		g_WorkTransport == WorkTransport::Recording;
	g_WorkTransport = WorkTransport::Idle;
	g_WorkPreviousTick = -1;
	g_WorkStatus = status;
	// An explicit end also cancels a start command that has not become active yet.
	if (ownedRecording)
		Afx_ExecClientCmd(pause ? "mirv_streams record end; host_framerate 0; demo_pause"
			: "mirv_streams record end; host_framerate 0");
	else if (pause) Afx_ExecClientCmd("demo_pause");
}
static bool StartWorkTransport(bool record)
{
	int tick = -1;
	if (WorkRangeBusy() || !WorkRangeValid() || g_ScenePreview || Recording::IsActive() ||
		!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() || g_VEngineClient->IsDrawingLoadingImage() ||
		g_VEngineClient->IsSkippingDemo() || MirvCampathPreview_IsSeeking() || !GetCurrentDemoTick(tick) ||
		tick > g_WorkIn)
	{
		g_WorkStatus = "Use actual demo playback, seek to or before In, and finish any active recording or seek.";
		return false;
	}
	if (auto *demo = g_VEngineClient->GetDemoInfoEx())
		if (demo->GetDemoPlaybackTotalTicks() > 0 && g_WorkOut > demo->GetDemoPlaybackTotalTicks())
		{
			g_WorkStatus = "Out is beyond the demo.";
			return false;
		}
	if (record && !RecordingResolution::CanStart())
	{
		g_WorkStatus = "Recording resolution is not verified.";
		return false;
	}
	g_WorkTransport = record ? WorkTransport::Armed : WorkTransport::Playback;
	g_WorkPreviousTick = tick;
	g_WorkStatus = record ? "Recording armed: waiting for In." : "Playing actual demo to Out.";
	auto *timeInfo = g_VEngineClient->GetDemoInfoEx();
	// The global cinematic clock is intentionally preserved for range takes.
	// A frozen scene is not a progressing actual-demo range.
	Afx_ExecClientCmd(MirvTime_Tf2CinematicEnabled() && timeInfo &&
		timeInfo->GetDemoPlaybackTimeScale() > 0 ? "demo_resume" : "demo_timescale 1; demo_resume");
	return true;
}
// Engine FRAME_START, even with the overlay closed. Never seek implicitly;
// abort on a demo change or discontinuous backwards playback.
static void WorkTransportFrame()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (g_WorkTransport == WorkTransport::Idle) return;
	int tick = -1;
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() ||
		g_VEngineClient->IsDrawingLoadingImage() || g_VEngineClient->IsSkippingDemo() ||
		MirvCampathPreview_IsSeeking() || g_ScenePreview || !GetCurrentDemoTick(tick) ||
		tick < g_WorkPreviousTick)
	{
		StopWorkTransport(false, "Range cancelled: demo or playback clock changed.");
		return;
	}
	g_WorkPreviousTick = tick;
	if ((g_WorkTransport == WorkTransport::Playback || g_WorkTransport == WorkTransport::Armed) &&
		Recording::IsActive())
	{
		g_WorkTransport = WorkTransport::Idle;
		g_WorkStatus = "Range cancelled: another recording started.";
		return;
	}
	if (g_WorkTransport == WorkTransport::Recording && !Recording::IsActive())
	{
		g_WorkTransport = WorkTransport::Idle;
		g_WorkStatus = "Range recording stopped manually.";
		return;
	}
	if (tick >= g_WorkOut)
	{
		StopWorkTransport(true, g_WorkTransport == WorkTransport::Armed
			? "Out reached before recording could start." : "Out reached; range finished.");
		return;
	}
	if (g_WorkTransport == WorkTransport::Armed && tick >= g_WorkIn && !g_VEngineClient->IsPaused())
	{
		g_WorkDispatching = true;
		const bool started = Recording::Toggle();
		g_WorkDispatching = false;
		if (started)
		{
			g_WorkTransport = WorkTransport::Starting;
			g_WorkStartDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
			g_WorkStatus = "Starting range recording...";
		}
		else StopWorkTransport(true, "Range recording could not start.");
	}
	if (g_WorkTransport == WorkTransport::Starting)
	{
		if (Recording::IsActive())
		{
			g_WorkTransport = WorkTransport::Recording;
			g_WorkStatus = "Recording selected range.";
		}
		else if (std::chrono::steady_clock::now() >= g_WorkStartDeadline)
			StopWorkTransport(true, "Recording did not become active; range cancelled.");
	}
}

static inline const char *AfxStreams_GetRecordNameUtf8()
{
	return Recording::GetName();
}
static inline void AfxStreams_SetRecordNameUtf8(const char *name)
{
	if (name)
		Recording::SetName(name);
}

// Overlay UI state (parity with DX11)
struct CampathCtx
{
	bool active = false;
	double time = 0.0;
	CamPathValue value{};
};
static CampathCtx g_LastCampathCtx;
static bool g_ShowSequencer = false;
static bool g_FocusStudioOnFirstDockLayout = false;
static bool g_StudioDockTabMigrationPending = false;
static bool g_StudioDockInitialTabSelectionPending = false;
struct OverlayDockTabSelection
{
	ImGuiID NodeId = 0;
	ImGuiID TabId = 0;
};
static std::vector<OverlayDockTabSelection> g_OverlayDockTabsToRestore;
static bool g_OverlayDockTabRestorePending = false;
static constexpr int kStudioDockLayoutVersion = 4;
static bool g_ShowProjectWindow = false, g_ShowSettingsWindow = false;
static bool g_ShowCameraControl = false;
static bool g_ShowGizmo = false;
static bool g_PreviewHudEnabled = true;
static std::uint64_t g_SelectedCameraClip = ~std::uint64_t(0);
static std::uint64_t g_SelectedSequenceModifier = ~std::uint64_t(0);
static std::uint64_t g_SelectedModifierDefinition = 0;
static bool g_FocusModifierLibrary = false;
static bool g_FocusCameraClipsResources = false;
static bool g_FocusSequenceModifierInspector = false;
static bool g_FocusSequenceModifierResources = false;
static bool g_FocusCommandMarkersResources = false;
static bool g_FocusResourcesEditor = false;
// One-shot inspector focus requests from the timeline context menus.
enum class ClipInspectorFocus { None, CameraStart, CameraTransition, AdjustmentStart, AdjustmentEnd };
static ClipInspectorFocus g_ClipInspectorFocus = ClipInspectorFocus::None;
static bool g_AdjustmentDuplicateDrag = false;
static void FocusClipField(ClipInspectorFocus field)
{
 if (g_ClipInspectorFocus == field) { ImGui::SetKeyboardFocusHere(); g_ClipInspectorFocus = ClipInspectorFocus::None; }
}
static bool g_ShowTransitionGuide = true;
static std::atomic<std::uint64_t> g_TransitionGuidePublished{~std::uint64_t(0)};
static std::atomic_bool g_TransitionGuidesPublished{true};
static bool g_ShowCameraGuides = false, g_CameraFrustums = true, g_FocusCameras = false,
			g_CamerasTabActive = false;
static std::atomic<bool> g_CameraGuidesPublished{false},g_CameraFrustumsPublished{true};
static ImGuizmo::OPERATION g_GizmoOp = ImGuizmo::TRANSLATE;
static ImGuizmo::MODE g_GizmoMode = ImGuizmo::LOCAL;

// Sequencer/curve editor shared state (parity with DX11)
static bool g_SequencerNeedsRefresh = false;
static CommandMarkerTimelineTrack g_CommandMarkerTrack;
void SceneCacheConsole(advancedfx::ICommandArgs *args)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	const char *op = args->ArgC() > 1 ? args->ArgV(1) : "help";
	auto parseInteger = [&](int index, int &value) {
		if (args->ArgC() <= index)
			return false;
		char *end = nullptr;
		errno = 0;
		long long parsed = std::strtoll(args->ArgV(index), &end, 10);
		if (end == args->ArgV(index) || *end || errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX)
			return false;
		value = int(parsed);
		return true;
	};
	auto integer = [&](int &value) { return args->ArgC() == 3 && parseInteger(2, value); };
	int value = 0;
	bool ok = false;
	if (!_stricmp(op, "record") && integer(value) && (value == 0 || value == 1))
	{
		g_SceneRecord = value != 0;
		ok = true;
	}
	else if (!_stricmp(op, "range"))
	{
		int first, last;
		if (args->ArgC() == 3 && !_stricmp(args->ArgV(2), "off"))
		{
			g_SceneRangeEnabled = false;
			ok = true;
		}
		else if (args->ArgC() == 4 && parseInteger(2, first) && parseInteger(3, last) && first >= 0 &&
		         last >= first)
		{
			g_SceneRangeFirst = first;
			g_SceneRangeLast = last;
			g_SceneRangeEnabled = true;
			ok = true;
		}
	}
	else if (!_stricmp(op, "preview") && integer(value) && (value == 0 || value == 1))
	{
		if (!value)
		{
			++g_SceneDrawEpoch;
			g_ScenePreview = false;
			SceneCacheStopScrub();
			SceneCacheFrame(false);
			ok = true;
		}
		else if (!g_SceneCache.Frames().empty() && g_VEngineClient && g_VEngineClient->IsPlayingDemo())
		{
			bool wasActive = g_ScenePreview;
			g_ScenePreview = true;
			ScenePreviewTick(
			    wasActive ? int(g_SequencerFrame)
				          : int(std::floor(g_SceneCache.Frames().back().DemoTime / SceneTickInterval())));
			ok = true;
		}
		g_SequencerNeedsRefresh = true;
	}
	else if (!_stricmp(op, "rate") && integer(value) && value >= -10000 && value <= 10000)
	{
		if (!value)
		{
			SceneCacheStopScrub();
			ok = true;
		}
		else if (g_ScenePreview && !g_SceneCache.Frames().empty())
		{
			g_WorkLoop = false;
			g_SceneScrubRate = value;
			g_SceneScrubLast = std::chrono::steady_clock::now();
			ok = true;
		}
	}
	else if ((!_stricmp(op, "goto") || !_stricmp(op, "step")) && integer(value))
	{
		const auto &frames = g_SceneCache.Frames();
		if (!frames.empty() && g_VEngineClient && g_VEngineClient->IsPlayingDemo())
		{
			int64_t target = !_stricmp(op, "step") ? int64_t(g_SequencerFrame) + value : value;
			int first = int(std::floor(frames.front().DemoTime / SceneTickInterval()));
			int last = int(std::floor(frames.back().DemoTime / SceneTickInterval()));
			if (!_stricmp(op, "step"))
				target = std::clamp(target, int64_t(first), int64_t(last));
			if (target >= first && target <= last)
			{
				g_SceneScrubRate = 0;
				g_WorkLoop = false;
				g_ScenePreview = true;
				ScenePreviewTick(int(target));
				g_SequencerNeedsRefresh = true;
				ok = true;
			}
		}
	}
	else if (!_stricmp(op, "players") || !_stricmp(op, "filter"))
	{
		const bool bodies = !_stricmp(op, "players");
		const char *mode = args->ArgC() > 2 ? args->ArgV(2) : "list";
		if (!bodies && args->ArgC() == 2)
		{
			advancedfx::Message(
			    "Filter: %s; %zu selected. Use mirv_cache filter all|none|set|add|remove <indices...>.\n",
			    g_ScenePlayerFilter ? "selected players" : "all players", g_ScenePlayers.size());
			return;
		}
		if (args->ArgC() == 3 &&
		    (!_stricmp(mode, "all") || !_stricmp(mode, "none") || (bodies && !strcmp(mode, "0"))))
		{
			if (bodies)
				SceneSelectPosePlayer(!_stricmp(mode, "all") ? -1 : 0);
			else
			{
				g_ScenePlayerFilter = _stricmp(mode, "all") != 0;
				g_ScenePlayers.clear();
			}
			ok = true;
		}
		else
		{
			const bool set = bodies || !_stricmp(mode, "set"), add = !bodies && !_stricmp(mode, "add"),
			           remove = !bodies && !_stricmp(mode, "remove");
			const int first = bodies ? 2 : 3;
			std::map<int, ScenePlayerSelection> selected;
			bool valid = (set || add || remove) && args->ArgC() > first && args->ArgC() - first <= 128;
			for (int arg = first; valid && arg < args->ArgC(); ++arg)
			{
				int index, user;
				ScenePlayerSelection player;
				valid = parseInteger(arg, index) && SceneResolvePlayer(index, user, player);
				if (valid)
					selected.emplace(user, std::move(player));
			}
			if (valid)
			{
				if (!set && !g_ScenePlayerFilter)
				{
					g_ScenePlayers.clear();
					for (int index = 1; index <= Mirv_Tf2_GetMaxPlayers(); ++index)
					{
						int user;
						ScenePlayerSelection player;
						if (SceneResolvePlayer(index, user, player))
							g_ScenePlayers.emplace(user, std::move(player));
					}
				}
				if (set)
					g_ScenePlayers = std::move(selected);
				else
					for (const auto &entry : selected)
						if (add)
							g_ScenePlayers[entry.first] = entry.second;
						else
							g_ScenePlayers.erase(entry.first);
				g_ScenePlayerFilter = true;
				if (bodies)
					g_ScenePlayerModels = true;
				ok = true;
			}
		}
	}
	else if (!_stricmp(op, "projectiles") || !_stricmp(op, "weapons") || !_stricmp(op, "cosmetics") ||
	         !_stricmp(op, "ragdolls") || !_stricmp(op, "gibs") || !_stricmp(op, "buildings") ||
	         !_stricmp(op, "props"))
	{
		int enabled;
		if (integer(enabled) && (enabled == 0 || enabled == 1))
		{
			if (!_stricmp(op, "weapons"))
				g_SceneWeapons = enabled != 0;
			else if (!_stricmp(op, "cosmetics"))
				g_SceneCosmetics = enabled != 0;
			else if (!_stricmp(op, "ragdolls"))
				g_SceneRagdolls = enabled != 0;
			else if (!_stricmp(op, "gibs"))
				g_SceneGibs = enabled != 0;
			else if (!_stricmp(op, "buildings"))
				g_SceneBuildings = enabled != 0;
			else if (!_stricmp(op, "props"))
				g_SceneProps = enabled != 0;
			else
				g_SceneProjectiles = enabled != 0;
			ok = true;
		}
	}
	else if (!_stricmp(op, "animation") && args->ArgC() == 3)
	{
		if (!_stricmp(args->ArgV(2), "smooth") || !_stricmp(args->ArgV(2), "nearest"))
		{
			g_SceneSmoothAnimation = !_stricmp(args->ArgV(2), "smooth");
			SceneCacheFrame(false);
			ok = true;
		}
	}

	else if (!_stricmp(op, "bounds"))
	{
		if (integer(value) && (value == 0 || value == 1))
		{
			g_SceneDrawing.Bounds = value != 0;
			ok = true;
		}
		else if (args->ArgC() == 4 && _stricmp(args->ArgV(2), "entities") && parseInteger(3, value) &&
		         (value == 0 || value == 1))
		{
			if (!_stricmp(args->ArgV(2), "missing"))
			{
				g_SceneDrawing.BoundsMissingOnly = value != 0;
				ok = true;
			}
			const char *names[] = {"players",  "projectiles", "weapons",   "cosmetics", "other",
			                       "ragdolls", "gibs",        "buildings", "props"};
			for (int i = 0; i < advancedfx::SceneCache::CategoryCount; ++i)
				if (!_stricmp(args->ArgV(2), names[i]) || !_stricmp(args->ArgV(2), "all"))
				{
					g_SceneDrawing.BoundCategories[i] = value != 0;
					ok = true;
				}
		}
		else if (args->ArgC() >= 4 && !_stricmp(args->ArgV(2), "entities"))
		{
			if (args->ArgC() == 4 && (!_stricmp(args->ArgV(3), "all") || !_stricmp(args->ArgV(3), "none")))
			{
				g_SceneDrawing.BoundsSelectedOnly = _stricmp(args->ArgV(3), "all") != 0;
				g_SceneDrawing.BoundEntities.clear();
				ok = true;
			}
			else
			{
				std::set<std::uint64_t> selected;
				bool valid = args->ArgC() <= 131;
				for (int i = 3; valid && i < args->ArgC(); ++i)
				{
					const char *word = args->ArgV(i);
					char *end = nullptr;
					errno = 0;
					auto id = std::strtoull(word, &end, 10);
					valid = *word >= '0' && *word <= '9' && end != word && !*end && !errno && id;
					if (valid)
						selected.insert(id);
				}
				if (valid)
				{
					g_SceneDrawing.BoundsSelectedOnly = true;
					g_SceneDrawing.BoundEntities = std::move(selected);
					ok = true;
				}
			}
		}
	}

	else if (!_stricmp(op, "trails"))
	{
		if (args->ArgC() == 3 && integer(value) && (value == 0 || value == 1))
		{
			g_SceneDrawing.Trails = value != 0;
			ok = true;
		}
		else if (args->ArgC() == 4 && !_stricmp(args->ArgV(2), "seconds"))
		{
			char *end = nullptr;
			const double seconds = std::strtod(args->ArgV(3), &end);
			if (end != args->ArgV(3) && !*end && std::isfinite(seconds) && seconds >= .05 && seconds <= 30)
			{
				g_SceneDrawing.TrailSeconds = seconds;
				ok = true;
			}
		}
		else if (args->ArgC() == 4 && parseInteger(3, value) && (value == 0 || value == 1))
		{
			const char *categories[] = {"players",  "projectiles", "weapons",   "cosmetics", "other",
			                            "ragdolls", "gibs",        "buildings", "props"};
			for (int i = 0; i < advancedfx::SceneCache::CategoryCount; ++i)
				if (!_stricmp(args->ArgV(2), categories[i]) || !_stricmp(args->ArgV(2), "all"))
				{
					g_SceneDrawing.TrailCategories[i] = value != 0;
					ok = true;
				}
		}
	}
	else if (!_stricmp(op, "models"))
	{
		int enabled;
		if (integer(enabled) && (enabled == 0 || enabled == 1))
		{
			if (g_SceneDrawModels.exchange(enabled != 0) != (enabled != 0))
				++g_SceneDrawEpoch;
			SceneModelStatus(enabled ? "Cached model drawing enabled." : "Cached model drawing disabled.");
			ok = true;
		}
	}
	else if (!_stricmp(op, "clear") && args->ArgC() == 2)
	{
		SceneClearHistory();
		ok = true;
	}
	else if (!_stricmp(op, "status") && args->ArgC() <= 2)
		ok = true;
	else if (!_stricmp(op, "help") && args->ArgC() <= 2)
	{
		advancedfx::Message(
		    "Scene cache commands:\n"
		    "  mirv_cache record <0|1> - Record while the actual demo plays forward.\n"
		    "  mirv_cache players <all|none|indices...> - Player model capture.\n"
		    "  mirv_cache filter <all|none|set|add|remove> [indices...] - Body/held-gear scope.\n"
		    "  mirv_cache <projectiles|weapons|cosmetics|ragdolls|gibs|buildings|props> <0|1>\n"
		    "  mirv_cache range <start tick> <end tick>|off - Inclusive capture bounds.\n"
		    "  mirv_cache clear - Clear recorded history.\n"
		    "  mirv_cache preview <0|1> - Preview retained history without seeking the demo.\n"
		    "  mirv_cache goto <tick> | step <signed ticks>\n"
		    "  mirv_cache rate <-10000..10000> - Cached ticks/sec; 0 stops.\n"
		    "  mirv_cache animation <smooth|nearest>\n"
		    "  mirv_cache models <0|1> | bounds <0|1>\n"
		    "  mirv_cache bounds <category|all|missing> <0|1>\n"
		    "  mirv_cache bounds entities <all|none|stable identities...>\n"
		    "  mirv_cache trails <0|1> | trails seconds <0.05..30>\n"
		    "  mirv_cache trails "
		    "<all|players|projectiles|weapons|cosmetics|other|ragdolls|gibs|buildings|props> <0|1>\n"
		    "  mirv_cache status - Detailed capture/render diagnostics.\n"
		    "Cached navigation: Right Ctrl + arrows / Home / End.\n");
		return;
	}
	if (!ok)
	{
		advancedfx::Warning("Scene cache command rejected. Use mirv_cache help for syntax.\n");
		return;
	}
	advancedfx::Message("Scene cache: record %d, preview %d; rate %d ticks/s; tick %d; %zu frames, %.2f MiB "
	                    "payload; coverage at cursor %s.\n",
	                    int(g_SceneRecord), int(g_ScenePreview), g_SceneScrubRate, int(g_SequencerFrame),
	                    g_SceneCache.Count(), g_SceneCache.Bytes() / 1048576.0,
	                    SceneCacheView() ? "yes" : "no");
	if (_stricmp(op, "status"))
	{
		if (ImGui::GetCurrentContext())
			ImGui::MarkIniSettingsDirty();
		return;
	}

	advancedfx::Message("Scene pose: players %d; filter %s (%zu selected); captured %llu, unavailable %llu; "
	                    "models %d; projectiles %d; weapons %d; cosmetics %d; ragdolls %d; gibs %d; "
	                    "buildings %d; props %d; animation %s. %s\n",
	                    int(g_ScenePlayerModels), g_ScenePlayerFilter ? "selected" : "all",
	                    g_ScenePlayers.size(), g_ScenePoseCaptured, g_ScenePoseFailures,
	                    int(g_SceneDrawModels.load()), int(g_SceneProjectiles), int(g_SceneWeapons),
	                    int(g_SceneCosmetics), int(g_SceneRagdolls), int(g_SceneGibs), int(g_SceneBuildings),
	                    int(g_SceneProps), g_SceneSmoothAnimation ? "smooth" : "nearest",
	                    g_ScenePoseStatus.c_str());
	if (g_SceneRangeEnabled)
		advancedfx::Message("Capture range: %d .. %d inclusive%s.\n", g_SceneRangeFirst, g_SceneRangeLast,
		                    g_SceneRecord ? " (armed)" : " (stopped)");
	advancedfx::Message(
	    "Capture cost: last %.3f ms, mean %.3f ms, peak %.3f ms over %llu observed frames; "
	    "%zu unique retained poses, %zu unchanged poses reused.\n",
	    g_SceneCaptureMs, g_SceneCaptureFrames ? g_SceneCaptureTotalMs / g_SceneCaptureFrames : 0,
	    g_SceneCapturePeakMs, g_SceneCaptureFrames, g_SceneCache.PoseCount(), g_SceneCache.ReusedPoses());
	if (g_ScenePreview)
		if (auto status = std::atomic_load(&g_SceneModelStatus))
			advancedfx::Message("%s\n", status->c_str());
	if (!_stricmp(op, "status"))
	{
		unsigned pending = 0, peak = 0;
		Mirv_Tf2_SceneRenderStatus(pending, peak);
		advancedfx::Message(
		    "Cached render: pending %u, peak %u; focus %d, device ready %d, drawing ready %d.\n", pending,
		    peak, int(g_SceneFocused.load()), int(g_SceneDeviceReady.load()), int(SceneCanDrawModels()));
		if (auto view = SceneCacheView())
		{
			advancedfx::Message("Scene animation at tick %.3f (%s):\n", g_SceneCursor / SceneTickInterval(),
			                    g_SceneSmoothAnimation ? "smooth" : "nearest");
			for (const auto &entity : view->Entities)
				advancedfx::Message("%s\n", SceneAnimationSummary(entity).c_str());
		}
	}
	if (!g_SceneCache.Frames().empty())
		advancedfx::Message("Cached tick bounds: %d .. %d (gaps may exist).\n",
		                    int(std::floor(g_SceneCache.Frames().front().DemoTime / SceneTickInterval())),
		                    int(std::floor(g_SceneCache.Frames().back().DemoTime / SceneTickInterval())));
}
static bool g_ShowCurveEditor = false, g_FocusGraph = false;
static bool g_ShowEditorInspector = true;
static bool g_EditorInspectorContextPending = true;
static std::vector<std::uint64_t> g_SelectedCameraIds;
static std::uint64_t g_ObservedCameraSelection = ~std::uint64_t(0);
static std::uint64_t g_CameraSelectionRangeAnchor = ~std::uint64_t(0);
static int g_SequencerPlayheadTick = 0;
static float g_CurvePadding = 26.0f;
static float g_CurveValueScale = 1.0f;
// View transforms are independent of camera data and undo history.
static float g_CurveValueOffset = 0.0f;
static double g_CurveTimeZoom = 1.0, g_CurveTimeCenter = 0.5;
static std::vector<int> g_CurveSelection;
static bool g_CurveShow[7] = {true, false, false, false, false, false, false};
static double g_DragFirst = 0, g_DragLast = 1;
static double g_DragCenters[7], g_DragHalves[7];
static bool g_CurveLocked[7] = {}, g_LockKeyTimes = false, g_FrameSelectedValues = false;
static bool g_ModifierRangeTool = false;
static double g_ModifierBegin = 0, g_ModifierEnd = 1;
static int g_ModifierSelection = -1;
static int g_CurveFocusChannel = -1; // -1 = none
struct CurveCache
{
	bool valid = false;
	std::vector<double> times;
	std::vector<CamPathValue> values;
} g_CurveCache;
static int g_CurveCtxKeyIndex = -1;
static int g_CurveCtxChannel = -1;
static unsigned long long g_CurveCtxRevision = 0;
static bool g_CurveNormalize = true; // normalize each channel to its own range

// UI SCALE
static float g_UiScale = 1.0f;

// Small, persistent appearance options for the shared HLAE overlay style.
// The neutral slate accent is intentionally restrained; category colors are
// authored by the Demo Library and remain independent of this theme.
struct OverlayAppearanceSettings
{
	ImVec4 Accent = ImVec4(0.62f, 0.65f, 0.69f, 1.0f);
	bool SectionBackgrounds = true;
	int Contrast = 0; // 0 = normal, 1 = high
	int Spacing = 0;  // 0 = compact, 1 = relaxed
};
static OverlayAppearanceSettings g_OverlayAppearance;

// Fonts
// Pointers to fonts we load at startup. We always have Default; the others
// may be null if the system TTF file isn't found.
static ImFont *g_FontDefault = nullptr;
static ImFont *g_FontMono = nullptr;
static ImFont *g_FontSans = nullptr;
static ImFont *g_FontSilly = nullptr;

// Current choice in Settings tab: 0=Default, 1=Monospace, 2=Sans Serif, 3=Silly.
static int g_FontChoice = 0;

void TextSecondary(const char *format, ...)
{
	if (!format) return;
	// Keep helper text on the active UI font. A separately rasterized tiny
	// bitmap font softens under UI scaling and makes explanations harder to read.
	va_list args;
	va_start(args, format);
	ImGui::TextDisabledV(format, args);
	va_end(args);
}

bool BeginMainTabBar(const char *id)
{
	const ImGuiStyle &style = ImGui::GetStyle();
	const ImVec4 base = style.Colors[ImGuiCol_Tab];
	const ImVec4 accent = g_OverlayAppearance.Accent;
	// Main workspaces are raised, filled tabs with visibly larger hit targets.
	ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(base.x, base.y, base.z, 1.0f));
	ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(accent.x, accent.y, accent.z, 0.30f));
	ImGui::PushStyleColor(ImGuiCol_TabActive, ImVec4(accent.x, accent.y, accent.z, 0.40f));
	ImGui::PushStyleColor(ImGuiCol_TabUnfocused, ImVec4(base.x * 0.78f, base.y * 0.78f, base.z * 0.78f, 1.0f));
	ImGui::PushStyleColor(ImGuiCol_TabUnfocusedActive, ImVec4(accent.x, accent.y, accent.z, 0.24f));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
		ImVec2(style.FramePadding.x + 5.0f * g_UiScale, style.FramePadding.y + 2.5f * g_UiScale));
	ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 4.0f * g_UiScale);
	if (ImGui::BeginTabBar(id))
		return true;
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor(5);
	return false;
}

void EndMainTabBar()
{
	ImGui::EndTabBar();
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor(5);
}

bool BeginSubTabBar(const char *id)
{
	const ImGuiStyle &style = ImGui::GetStyle();
	const ImVec4 base = style.Colors[ImGuiCol_Tab];
	const ImVec4 accent = g_OverlayAppearance.Accent;
	// Subsections are flat, nearly transparent and square-edged. Their text
	// stays at the normal font size; only their navigation chrome is smaller.
	ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(base.x, base.y, base.z, 0.08f));
	ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(accent.x, accent.y, accent.z, 0.18f));
	ImGui::PushStyleColor(ImGuiCol_TabActive, ImVec4(accent.x, accent.y, accent.z, 0.10f));
	ImGui::PushStyleColor(ImGuiCol_TabUnfocused, ImVec4(base.x, base.y, base.z, 0.04f));
	ImGui::PushStyleColor(ImGuiCol_TabUnfocusedActive, ImVec4(accent.x, accent.y, accent.z, 0.07f));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
		ImVec2(style.FramePadding.x, (std::max)(1.0f, style.FramePadding.y * 0.42f)));
	ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 0.0f);
	if (ImGui::BeginTabBar(id))
		return true;
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor(5);
	return false;
}

void EndSubTabBar()
{
	ImGui::EndTabBar();
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor(5);
}

// Guard to run font loading once.
static bool g_FontsLoaded = false;

// Persistent demo file dialog (Settings → Open demo)
static ImGui::FileBrowser g_DemoOpenDialog(ImGuiFileBrowserFlags_CloseOnEsc |
										   ImGuiFileBrowserFlags_EditPathString |
										   ImGuiFileBrowserFlags_CreateNewDir);
static bool g_DemoDialogInit = false;

// UI state mirrored for Mirv camera sliders so external changes (e.g., wheel in passthrough)
// stay in sync with the controls below.
static bool g_uiFovInit = false;
static float g_uiFov = 90.0f;
static float g_uiFovDefault = 90.0f;
static bool g_uiRollInit = false;
static float g_uiRoll = 0.0f;
static float g_uiRollDefault = 0.0f;
static bool g_uiKsensInit = false;
static float g_uiKsens = 1.0f;
static float g_uiKsensDefault = 1.0f;

static void CurveCache_Rebuild()
{
	g_CurveCache.valid = true;
	g_CurveCache.times.clear();
	g_CurveCache.values.clear();
	g_CurveCache.times.reserve(g_Hook_VClient_RenderView.m_CamPath.GetSize());
	g_CurveCache.values.reserve(g_Hook_VClient_RenderView.m_CamPath.GetSize());
	for (CamPathIterator it = g_Hook_VClient_RenderView.m_CamPath.GetBegin();
		 it != g_Hook_VClient_RenderView.m_CamPath.GetEnd(); ++it)
	{
		g_CurveCache.times.push_back(it.GetTime());
		g_CurveCache.values.push_back(it.GetValue());
	}
}

// Evaluated display samples are shared by all channels and rebuilt only when
// camera data or the visible time range changes. Never resample the whole path
// inside the per-key/per-channel drawing loops.
struct CurveSamples
{
	unsigned long long Revision = ~0ull;
	double Begin = 0, End = 0;
	int Resolution = 0;
	std::vector<double> Times;
	std::vector<CamPathValue> Values, Base;
	void Update(CamPath &path, double begin, double end, int resolution)
	{
		if (Revision == path.GetGeometryRevision() && Begin == begin && End == end &&
			Resolution == resolution)
			return;
		Revision = path.GetGeometryRevision();
		Begin = begin;
		End = end;
		Resolution = resolution;
		Times.clear();
		Values.clear();
		Base.clear();
		for (int i = 0; i <= resolution; ++i)
			Times.push_back(begin + (end - begin) * i / resolution);
		auto add = [&](double time)
		{
			if (begin <= time && time <= end)
				Times.push_back(time);
		};
		for (auto key = path.GetBegin(); key != path.GetEnd(); ++key)
		{
			add(key.GetTime());
			add(key.GetTime() + key.GetValue().HoldDuration);
		}
		for (const auto &modifier : path.GetModifiers())
		{
			add(modifier.Begin);
			add(modifier.End);
			add(modifier.Begin + modifier.FadeIn);
			add(modifier.End - modifier.FadeOut);
			for (const auto &key : modifier.Envelope)
				add(modifier.Begin + (modifier.End - modifier.Begin) * key.Time);
		}
		std::sort(Times.begin(), Times.end());
		Times.erase(std::unique(Times.begin(), Times.end()), Times.end());
		for (double time : Times)
		{
			Values.push_back(path.Eval(time));
			if (!path.GetModifiers().empty())
				Base.push_back(path.EvalUnmodified(time));
		}
	}
};
static CurveSamples g_CurveRangeSamples, g_CurveViewSamples;

// File dialogs for campath open/save
static ImGui::FileBrowser s_campathOpenDialog(ImGuiFileBrowserFlags_CloseOnEsc |
											  ImGuiFileBrowserFlags_EditPathString |
											  ImGuiFileBrowserFlags_CreateNewDir);
static ImGui::FileBrowser s_campathSaveDialog(ImGuiFileBrowserFlags_EnterNewFilename |
											  ImGuiFileBrowserFlags_CloseOnEsc |
											  ImGuiFileBrowserFlags_EditPathString |
											  ImGuiFileBrowserFlags_CreateNewDir);
static ImGui::FileBrowser s_campathFolderDialog(
	ImGuiFileBrowserFlags_SelectDirectory | ImGuiFileBrowserFlags_ConfirmOnEnter |
	ImGuiFileBrowserFlags_CloseOnEsc | ImGuiFileBrowserFlags_EditPathString |
	ImGuiFileBrowserFlags_CreateNewDir);
static bool s_campathDialogsInit = false;
static bool g_OpenAll = false, g_SaveAll = false, g_ExportClassic = false;
static bool g_FocusCampathFiles = false;
static std::string g_FocusCinematicBakePanel;
static double g_ExportFps = 120;

// Preferences share the existing ImGui settings file. Demo identities and running
// operations deliberately stay in memory; saved fixes are armed only for compatible demos.
static bool g_OverlayPreferencesReady = false;
static bool g_NoStaticPropFade = false;
static RecorderSoundMode g_DemoRecorderSoundMode = RecorderSoundMode::Default;
static bool g_DemoRecorderSoundModeExplicit = false;
static bool g_DemoDeathcam = false, g_DemoSmooth = false;
static bool g_DemoSniperPov = true, g_DemoPovScreenOverlay = true;
static double g_DemoInterpolation = .1;
static auto g_DemoFixAttempt = std::chrono::steady_clock::time_point{};
static OverlayPathsSettings g_OverlayPaths;
static std::pair<std::uint64_t, size_t> g_OverlayPreferenceStamp{};
static double g_SavedTrailSeconds = 2;
static std::pair<std::uint64_t, size_t> OverlayPreferenceStamp()
{
	std::uint64_t bits = 0;
	unsigned bit = 0;
	for (bool value : {g_ScenePlayerModels, g_SceneProjectiles, g_SceneWeapons, g_SceneCosmetics,
	                   g_SceneRagdolls, g_SceneGibs, g_SceneBuildings, g_SceneProps, g_SceneSmoothAnimation,
	                   g_SceneDrawModels.load(), g_ShowProjectWindow, g_ShowSettingsWindow, g_ShowSequencer, g_ShowCameraControl,
	                   g_ShowCurveEditor, g_ShowEditorInspector, g_ShowGizmo, g_PreviewHudEnabled, g_ShowCameraGuides, g_CameraFrustums,
	                   g_DemoRecorderSoundMode != RecorderSoundMode::Default, g_DemoDeathcam, g_DemoPovScreenOverlay, g_DemoSniperPov, g_NoStaticPropFade, g_DemoSmooth})
	{
		if (value)
			bits |= 1ull << bit;
		++bit;
	}
	for (bool value : g_SceneDrawing.TrailCategories)
	{
		if (value)
			bits |= 1ull << bit;
		++bit;
	}
	if (g_SceneDrawing.Bounds)
		bits |= 1ull << bit++;
	else
		++bit;
	if (g_SceneDrawing.Trails)
		bits |= 1ull << bit;
	++bit;
	for (bool value : g_SceneDrawing.BoundCategories)
	{
		if (value)
			bits |= 1ull << bit;
		++bit;
	}
	if (g_SceneDrawing.BoundsMissingOnly)
		bits |= 1ull << bit;
	++bit;
	if (g_SceneDrawing.BoundsSelectedOnly)
		bits |= 1ull << bit;
	std::size_t extra = SceneCacheBudgetBytes();
	auto mixValue = [&extra](std::uint64_t value) {
		extra ^= static_cast<std::size_t>(value + 0x9e3779b97f4a7c15ull + (extra << 6) + (extra >> 2));
	};
	auto mixText = [&mixValue](const std::string &value) {
		mixValue(value.size());
		for (unsigned char c : value) mixValue(c);
	};
	mixValue(static_cast<std::uint64_t>(g_DemoRecorderSoundMode));
	mixValue(static_cast<std::uint64_t>(std::lround(std::clamp(g_OverlayAppearance.Accent.x, 0.0f, 1.0f) * 1000.0f)));
	mixValue(static_cast<std::uint64_t>(std::lround(std::clamp(g_OverlayAppearance.Accent.y, 0.0f, 1.0f) * 1000.0f)));
	mixValue(static_cast<std::uint64_t>(std::lround(std::clamp(g_OverlayAppearance.Accent.z, 0.0f, 1.0f) * 1000.0f)));
	mixValue(g_OverlayAppearance.SectionBackgrounds ? 1u : 0u);
	mixValue(static_cast<std::uint64_t>(g_OverlayAppearance.Contrast));
	mixValue(static_cast<std::uint64_t>(g_OverlayAppearance.Spacing));
	for (bool value : {
		g_RecordAutoResume, g_RecordAutoPause, g_RecordAutoClose, g_RecordAutoStopOnOpen,
		g_OverlayPaths.recordMergeAudioVideo, g_OverlayPaths.recordWavAudio,
		g_OverlayPaths.recordWavAudioKnown, g_OverlayPaths.recordResolutionFit,
		g_OverlayPaths.recordResolutionConfigured, g_OverlayPaths.recordHideHud,
		g_OverlayPaths.recordHideHudKnown, g_OverlayPaths.recordGpuCapture,
		g_OverlayPaths.recordGpuCaptureKnown, g_OverlayPaths.recordScreenEnabled,
		g_OverlayPaths.recordScreenEnabledKnown, g_OverlayPaths.recordCinematicTime,
		g_OverlayPaths.recordCinematicTimeKnown, g_OverlayPaths.recordPassPreferencesStored,
		g_OverlayPaths.recordSeparatePassesConfigured, g_OverlayPaths.recordFullReference,
		g_OverlayPaths.recordPassAlpha, g_OverlayPaths.recordLogOpen,
		g_OverlayPaths.recordBehaviorOpen, g_OverlayPaths.recordResolutionOpen,
		g_OverlayPaths.recordPassesOpen, g_OverlayPaths.recordNamingOpen,
		g_OverlayPaths.recordProfileOpen
	}) mixValue(value ? 1 : 0);
	mixValue(g_RecordHotkey);
	mixValue(g_RecordHotkeyMods);
		mixValue(g_OverlayPaths.recordResolutionPreset);
	mixValue(g_OverlayPaths.recordResolutionWidth);
	mixValue(g_OverlayPaths.recordResolutionHeight);
	mixValue(g_OverlayPaths.recordPassMask);
	mixValue(g_OverlayPaths.recordPassBackground);
	mixValue(static_cast<std::uint64_t>(std::lround(g_OverlayPaths.graphSideRailWidth * 10.0f)));
	mixValue(static_cast<std::uint64_t>(std::lround(
		g_OverlayPaths.demoLibrary.SearchResultsHeight * 10.0f)));
	mixText(g_RecordFps);
	mixText(g_OverlayPaths.recordFolderTemplate);
	mixText(g_OverlayPaths.recordVideoFileTemplate);
	mixText(g_OverlayPaths.recordBrowseDir);
	mixText(g_OverlayPaths.recordOutputDir);
	return {bits, extra};
}
static void CheckOverlayPreferences()
{
	if (!g_OverlayPreferencesReady || !ImGui::GetCurrentContext())
		return;
	const auto stamp = OverlayPreferenceStamp();
	if (stamp != g_OverlayPreferenceStamp || g_SavedTrailSeconds != g_SceneDrawing.TrailSeconds)
	{
		g_OverlayPreferenceStamp = stamp;
		g_SavedTrailSeconds = g_SceneDrawing.TrailSeconds;
		ImGui::MarkIniSettingsDirty();
	}
}
static bool RecorderSoundModePlaybackActive()
{
	return g_VEngineClient && g_VEngineClient->IsPlayingDemo() &&
	       !g_VEngineClient->IsHLTV() && !g_VEngineClient->IsDrawingLoadingImage();
}
static void ApplyDemoRecorderSoundMode()
{
	switch (g_DemoRecorderSoundMode)
	{
	case RecorderSoundMode::Default:
		if (MirvFix_GetRecorderSoundPosition())
			MirvFix_SetRecorderSoundPosition(false);
		MirvFix_ArmRecorderSoundMute(false);
		if (MirvFix_GetRecorderSoundMute())
			MirvFix_SetRecorderSoundMute(false);
		break;
	case RecorderSoundMode::WorldSpace:
		MirvFix_ArmRecorderSoundMute(false);
		if (MirvFix_GetRecorderSoundMute())
			MirvFix_SetRecorderSoundMute(false);
		// The hook requires an active TF2/TF2C POV demo. PreferencesFrame retries
		// so selecting this mode before starting a demo still takes effect.
		if (RecorderSoundModePlaybackActive() && !MirvFix_GetRecorderSoundPosition())
			MirvFix_SetRecorderSoundPosition(true);
		break;
	case RecorderSoundMode::Muted:
		if (MirvFix_GetRecorderSoundPosition())
			MirvFix_SetRecorderSoundPosition(false);
		MirvFix_ArmRecorderSoundMute(true);
		if (RecorderSoundModePlaybackActive() && !MirvFix_GetRecorderSoundMute())
			MirvFix_SetRecorderSoundMute(true);
		break;
	}
}
RecorderSoundMode GetRecorderSoundMode()
{
	return g_DemoRecorderSoundMode;
}
void RememberDemoFixPreference(DemoFixPreference setting, double value)
{
	if (setting == DemoFixPreference::RecorderSoundMode)
	{
		if (!std::isfinite(value) || value < 0 || value > 2 || std::floor(value) != value)
			return;
		g_DemoRecorderSoundMode = static_cast<RecorderSoundMode>(static_cast<int>(value));
		ApplyDemoRecorderSoundMode();
	}
	else if (setting == DemoFixPreference::NoStaticPropFade)
		g_NoStaticPropFade = value != 0;
	else if (setting == DemoFixPreference::Deathcam)
		g_DemoDeathcam = value != 0;
	else if (setting == DemoFixPreference::SniperPov)
		g_DemoSniperPov = value != 0;
	else if (setting == DemoFixPreference::PovScreenOverlay)
		g_DemoPovScreenOverlay = value != 0;
	else
	{
		g_DemoSmooth = value >= .001 && value <= 1 && std::isfinite(value);
		if (g_DemoSmooth)
			g_DemoInterpolation = value;
	}
	g_DemoFixAttempt = {};
	if (ImGui::GetCurrentContext())
		ImGui::MarkIniSettingsDirty();
}
void PreferencesFrame()
{
	if (g_RecordTogglePending.exchange(false))
		Recording::Toggle();
	WorkTransportFrame();
	if (!g_OverlayPreferencesReady)
		return;
	if (g_RecordingPreferencesRestorePending && g_VEngineClient)
	{
		RestoreRecordingPreferences();
		g_RecordingPreferencesRestorePending = false;
	}
	CheckOverlayPreferences();
	const auto now = std::chrono::steady_clock::now();
	if (now - g_DemoFixAttempt < std::chrono::seconds(1))
		return;
	g_DemoFixAttempt = now;
	if (MirvFix_StaticPropFadeSupported() && g_NoStaticPropFade != MirvFix_GetNoStaticPropFade())
		MirvFix_SetNoStaticPropFade(g_NoStaticPropFade);
	if (g_DemoPovScreenOverlay != MirvFix_GetPovScreenOverlay())
		MirvFix_SetPovScreenOverlay(g_DemoPovScreenOverlay);
	ApplyDemoRecorderSoundMode();
	if (g_DemoDeathcam && !MirvFix_GetPovDeathcam())
		MirvFix_SetPovDeathcam(true);
	if (g_DemoSniperPov != MirvFix_GetSniperPov())
		MirvFix_SetSniperPov(g_DemoSniperPov);
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() || g_VEngineClient->IsDrawingLoadingImage())
		return;
	if (g_DemoSmooth && MirvFix_PlayerInterpolationAvailable() &&
	    std::abs(MirvFix_GetPlayerInterpolation() - g_DemoInterpolation) > 1e-6)
		MirvFix_SetPlayerInterpolation(g_DemoInterpolation);
}
// -1: automatic (hide empty), 0: hidden, 1: shown. Demo events defaults to shown.
static int g_SequencerTracks[7] = {-1, -1, -1, -1, -1, 1, -1};
static int g_SequencerTrackLayoutVersion = 0;
static int g_SequencerPathMode = 0;
static bool g_SequencerSourcesOpen = true, g_SequencerPathsOpen = true, g_SequencerSequenceOpen = true;
static bool SequencerTrackVisible(int track, bool populated)
{
	return g_SequencerTracks[track] > 0 || (g_SequencerTracks[track] < 0 && populated);
}
static bool SequencerRepairPopulated()
{
	auto &model = MirvFix_PlayerRepairModel();
	return !model.Samples().empty() || !model.GetEdits().Ranges.empty() || !model.GetEdits().Cuts.empty();
}
static bool SequencerPathVisible(size_t index)
{
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	if (!SequencerTrackVisible(0, paths.GetPath(index)->GetSize() != 0))
		return false;
	if (index == paths.GetActive() || g_SequencerPathMode == 2)
		return true;
	if (g_SequencerPathMode == 1)
		for (auto key = paths.GetPath(index)->GetBegin(); key != paths.GetPath(index)->GetEnd(); ++key)
			if (key.GetValue().Selected)
				return true;
	return false;
}
// Persisted overlay paths in imgui.ini

static bool DemoLibraryIsPlayingDemo()
{
	return g_VEngineClient && g_VEngineClient->IsPlayingDemo();
}
static int DemoLibraryPlayingDemoTotalTicks()
{
	if (!DemoLibraryIsPlayingDemo())
		return -1;
	auto *demo = g_VEngineClient->GetDemoInfoEx();
	return demo ? demo->GetDemoPlaybackTotalTicks() : -1;
}
static const char *DemoLibraryGameDirectory()
{
	return g_VEngineClient ? g_VEngineClient->GetGameDirectory() : nullptr;
}
static const char *DemoLibraryPlayingDemoLevelName()
{
	return g_VEngineClient ? g_VEngineClient->GetLevelName() : nullptr;
}
static DemoLibraryOverlayContext MakeDemoLibraryOverlayContext()
{
	return DemoLibraryOverlayContext{
		g_OverlayPaths, GetSequencerTimeline(), g_LockKeyTimes,
		&DemoLibraryIsPlayingDemo, &DemoLibraryPlayingDemoTotalTicks,
		&DemoLibraryGameDirectory, &DemoLibraryPlayingDemoLevelName,
		&SaveOverlayPreferences, &Afx_ExecClientCmd, &Afx_GotoDemoTick,
		&Afx_TryGotoDemoTick, &ScenePreviewTick
	};
}

std::string GetRecordingDemoBaseName()
{
	// The sequencer playback path is updated when the engine opens a demo,
	// independently of whether its event index has finished loading.
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo()) return {};
	const auto &file = GetSequencerTimeline().PlaybackFile;
	return file.empty() ? std::string() : file.stem().u8string();
}

std::string GetRecordingDemoPath()
{
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo()) return {};
	const auto &file = GetSequencerTimeline().PlaybackFile;
	return file.empty() ? std::string() : file.lexically_normal().u8string();
}



static bool OverlayPaths_ReadDemoLibraryLine(OverlayPathsSettings *settings,
	const std::string &key, const std::string &value)
{
	auto &d = settings->demoLibrary;
	if (key == "DemoLibrarySearchResultsHeight")
	{
		char *end = nullptr;
		errno = 0;
		const float height = std::strtof(value.c_str(), &end);
		if (!errno && end != value.c_str() && !*end && std::isfinite(height))
			d.SearchResultsHeight = std::clamp(height, 72.0f, 1200.0f);
		return true;
	}
	std::string *targetText = nullptr;
	if (key == "DemoLibraryQuery") targetText = &d.Query;
	else if (key == "DemoLibraryDemoFilter") targetText = &d.DemoFilter;
	else if (key == "DemoLibraryMapFilter") targetText = &d.MapFilter;
	else if (key == "DemoLibraryEventFilter") targetText = &d.EventFilter;
	else if (key == "DemoLibraryConditionFilter") targetText = &d.ConditionFilter;
	else if (key == "DemoLibraryPlayerFilter") targetText = &d.PlayerFilter;
	else if (key == "DemoLibraryWeaponFilter") targetText = &d.WeaponFilter;
	else if (key == "DemoLibraryAttackerNameFilter") targetText = &d.AttackerNameFilter;
	else if (key == "DemoLibraryVictimNameFilter") targetText = &d.VictimNameFilter;
	else if (key == "DemoLibraryAssisterNameFilter") targetText = &d.AssisterNameFilter;
	else if (key == "DemoLibrarySearchSourceRoot") targetText = &d.SearchSourceRoot;
	else if (key == "DemoLibraryBookmarkQuery") targetText = &d.BookmarkQuery;
	else if (key == "DemoLibraryBookmarkSourceRoot") targetText = &d.BookmarkSourceRoot;
	else if (key == "DemoLibraryBookmarkDemoFile") targetText = &d.BookmarkDemoFile;
	else if (key == "DemoLibraryBookmarkSelectedLabel") targetText = &d.BookmarkSelectedLabel;
	else if (key == "DemoLibraryBookmarkSelectedRecordedAt") targetText = &d.BookmarkSelectedRecordedAt;
	else if (key == "DemoLibraryCollectionSourceFilter") targetText = &d.CollectionSourceFilter;
	else if (key == "DemoLibrarySelectedResultFile") targetText = &d.SelectedResultFile;
	else if (key == "DemoLibrarySelectedResultSourceRoot") targetText = &d.SelectedResultSourceRoot;
	else if (key == "DemoLibrarySelectedResultName") targetText = &d.SelectedResultName;
	else if (key == "DemoLibrarySequencerEventSearch") targetText = &d.SequencerEventSearch;
	else if (key == "DemoLibrarySequencerEventCondition") targetText = &d.SequencerEventCondition;
	else if (key == "DemoLibrarySequencerEventPlayerName") targetText = &d.SequencerEventPlayerName;
	else if (key == "DemoLibrarySequencerEventAttackerName") targetText = &d.SequencerEventAttackerName;
	else if (key == "DemoLibrarySequencerEventVictimName") targetText = &d.SequencerEventVictimName;
	else if (key == "DemoLibrarySequencerEventAssisterName") targetText = &d.SequencerEventAssisterName;
	if (targetText) { *targetText = value; return true; }
	if (key == "DemoLibraryBookmarkSelectedJsonEventIndex")
		return true; // Legacy JSON-array selection index is no longer persisted.
	if (key == "DemoLibraryBookmarkSelectedMasterLineIndex" ||
	    key == "DemoLibrarySelectedCollectionId" || key == "DemoLibrarySelectedReferenceId" ||
	    key == "DemoLibrarySequencerEventCategoriesMask" ||
	    key == "DemoLibrarySelectedResultSummaryHash")
	{
		char *end = nullptr;
		errno = 0;
		const auto parsed = std::strtoull(value.c_str(), &end, 10);
		if (errno || end == value.c_str() || *end) return false;
		if (key == "DemoLibraryBookmarkSelectedMasterLineIndex") d.BookmarkSelectedMasterLineIndex = parsed;
		else if (key == "DemoLibrarySelectedCollectionId") d.SelectedCollectionId = parsed;
		else if (key == "DemoLibrarySelectedReferenceId") d.SelectedReferenceId = parsed;
		else if (key == "DemoLibrarySequencerEventCategoriesMask") d.SequencerEventCategoriesMask = parsed;
		else d.SelectedResultSummaryHash = parsed;
		return true;
	}
	auto readInt = [&](int &target, int minimum, int maximum)
	{
		char *end = nullptr;
		const long parsed = std::strtol(value.c_str(), &end, 10);
		if (end == value.c_str() || *end) return false;
		target = static_cast<int>(std::clamp(parsed, static_cast<long>(minimum), static_cast<long>(maximum)));
		return true;
	};
	if (key == "DemoLibraryAttackerClassFilter") return readInt(d.AttackerClassFilter, 0, 64);
	if (key == "DemoLibraryVictimClassFilter") return readInt(d.VictimClassFilter, 0, 64);
	if (key == "DemoLibraryAssisterClassFilter") return readInt(d.AssisterClassFilter, 0, 64);
	if (key == "DemoLibraryAttackerTeamFilter") return readInt(d.AttackerTeamFilter, 0, 16);
	if (key == "DemoLibraryVictimTeamFilter") return readInt(d.VictimTeamFilter, 0, 16);
	if (key == "DemoLibraryAssisterTeamFilter") return readInt(d.AssisterTeamFilter, 0, 16);
	if (key == "DemoLibrarySpecialKillFilter") return readInt(d.SpecialKillFilter, 0, 64);
	if (key == "DemoLibraryMomentFilter") return readInt(d.MomentFilter, 0, 32);
	if (key == "DemoLibraryDeathCauseFilter") return readInt(d.DeathCauseFilter, 0, 32);
	if (key == "DemoLibraryDeathCriticalFilter") return readInt(d.DeathCriticalFilter, 0, 16);
	if (key == "DemoLibraryMedigunTypeFilter") return readInt(d.MedigunTypeFilter, 0, 16);
	if (key == "DemoLibraryPlayerClassFilter") return readInt(d.PlayerClassFilter, 0, 64);
	if (key == "DemoLibraryPlayerTeamFilter") return readInt(d.PlayerTeamFilter, 0, 16);
	if (key == "DemoLibraryMinTick") return readInt(d.MinTick, -1, INT_MAX);
	if (key == "DemoLibraryMaxTick") return readInt(d.MaxTick, -1, INT_MAX);
	if (key == "DemoLibraryEventLeadTicks") return readInt(d.EventLeadTicks, 0, 1000000);
	if (key == "DemoLibraryEventBrowseCategory") return readInt(d.EventBrowseCategory, 0, advancedfx::DemoTimeline::CategoryCount - 1);
	if (key == "DemoLibraryCategoriesMask")
	{
		char *end = nullptr;
		const auto parsed = std::strtoull(value.c_str(), &end, 10);
		if (end == value.c_str() || *end) return false;
		d.CategoriesMask = parsed;
		return true;
	}
	auto readBool = [&](bool &target)
	{
		if (value != "0" && value != "1") return false;
		target = value == "1";
		return true;
	};
	if (key == "DemoLibraryAirshotsOnly") return readBool(d.AirshotsOnly);
	if (key == "DemoLibraryRecorderDeathsOnly") return readBool(d.RecorderDeathsOnly);
	if (key == "DemoLibraryAutoIndexOpenedDemos") return readBool(d.AutoIndexOpenedDemos);
	if (key == "DemoLibrarySourceFoldersOpen") return readBool(d.SourceFoldersOpen);
	if (key == "DemoLibraryNetworkDiagnosticsOpen") return readBool(d.NetworkDiagnosticsOpen);
	if (key == "DemoLibraryIndexingOptionsOpen") return readBool(d.IndexingOptionsOpen);
	if (key == "DemoLibraryAdvancedFiltersOpen") return readBool(d.AdvancedFiltersOpen);
	if (key == "DemoLibraryEventBrowseOpen") return readBool(d.EventBrowseOpen);
	if (key == "DemoLibraryBookmarksOpen") return readBool(d.BookmarksOpen);
	if (key == "DemoLibraryCollectionsOpen") return readBool(d.CollectionsOpen);
	if (key == "DemoLibraryIndexBreakdownOpen") return readBool(d.IndexBreakdownOpen);
	if (key == "DemoLibraryMostCommonDerivedEventsOpen") return readBool(d.MostCommonDerivedEventsOpen);
	if (key == "DemoLibraryUninterpretedPropertiesOpen") return readBool(d.UninterpretedPropertiesOpen);
	if (key == "DemoLibraryEventsTabAdvancedFiltersOpen") return readBool(d.EventsTabAdvancedFiltersOpen);
	if (key == "DemoLibrarySequencerEventAirshotsOnly") return readBool(d.SequencerEventAirshotsOnly);
	if (key == "DemoLibrarySequencerEventRecorderOnly") return readBool(d.SequencerEventRecorderOnly);
	if (key == "DemoLibrarySequencerDetailsTab") return readInt(d.SequencerDetailsTab, 0, 5);
	if (key == "DemoLibraryNewMomentEndTick") return readInt(d.NewMomentEndTick, -1, INT_MAX);
	if (key == "DemoLibraryBookmarkSelectedTick") return readInt(d.BookmarkSelectedTick, -1, INT_MAX);
	if (key == "DemoLibrarySelectedResultTick") return readInt(d.SelectedResultTick, -1, INT_MAX);
	if (key == "DemoLibrarySequencerEventAttackerClass") return readInt(d.SequencerEventAttackerClass, 0, 64);
	if (key == "DemoLibrarySequencerEventVictimClass") return readInt(d.SequencerEventVictimClass, 0, 64);
	if (key == "DemoLibrarySequencerEventAssisterClass") return readInt(d.SequencerEventAssisterClass, 0, 64);
	if (key == "DemoLibrarySequencerEventAttackerTeam") return readInt(d.SequencerEventAttackerTeam, 0, 16);
	if (key == "DemoLibrarySequencerEventVictimTeam") return readInt(d.SequencerEventVictimTeam, 0, 16);
	if (key == "DemoLibrarySequencerEventAssisterTeam") return readInt(d.SequencerEventAssisterTeam, 0, 16);
	if (key == "DemoLibrarySequencerEventSpecialKill") return readInt(d.SequencerEventSpecialKill, 0, 64);
	if (key == "DemoLibrarySequencerEventMoment") return readInt(d.SequencerEventMoment, 0, 32);
	if (key == "DemoLibrarySequencerEventDeathCause") return readInt(d.SequencerEventDeathCause, 0, 32);
	if (key == "DemoLibrarySequencerEventDeathCritical") return readInt(d.SequencerEventDeathCritical, 0, 16);
	if (key == "DemoLibrarySequencerEventMedigunType") return readInt(d.SequencerEventMedigunType, 0, 16);
	if (key == "DemoLibrarySequencerEventPlayerClass") return readInt(d.SequencerEventPlayerClass, 0, 64);
	if (key == "DemoLibrarySequencerEventPlayerTeam") return readInt(d.SequencerEventPlayerTeam, 0, 16);
	auto readExpansion = [&](std::map<std::string, bool> &target)
	{
		if (value.size() < 3 || value[1] != '|' || (value[0] != '0' && value[0] != '1')) return false;
		const auto item = value.substr(2);
		if (item.empty() || item.size() > 32768) return false;
		if (target.size() < 2048 || target.find(item) != target.end())
			target[item] = value[0] == '1';
		return true;
	};
	if (key == "DemoLibrarySourceFolderOpen") return readExpansion(d.SourceFolderOpen);
	if (key == "DemoLibraryBookmarkEditorOpen") return readExpansion(d.BookmarkEditorOpen);
	if (key == "DemoLibraryBookmarkSeekWithLeadIn")
	{
		// New format is one global boolean. Accept the earlier per-demo records
		// as well so upgrading preserves an enabled preference from older ini files.
		if (readBool(d.BookmarkSeekWithLeadIn)) return true;
		const auto first = value.find('|');
		const auto second = first == std::string::npos ? std::string::npos : value.find('|', first + 1);
		if (first != 1 || second == std::string::npos || (value[0] != '0' && value[0] != '1')) return false;
		const auto lengthText = value.substr(first + 1, second - first - 1);
		char *end = nullptr;
		const auto pathLength = std::strtoull(lengthText.c_str(), &end, 10);
		const auto path = value.substr(second + 1);
		if (end == lengthText.c_str() || *end || pathLength != path.size()) return false;
		// When several legacy per-demo values exist, retain the enabled choice.
		if (value[0] == '1') d.BookmarkSeekWithLeadIn = true;
		return true;
	}
	return false;
}

static void *OverlayPaths_ReadOpen(ImGuiContext *, ImGuiSettingsHandler *, const char *name)
{
	return (0 == strcmp(name, "Paths")) ? (void *)&g_OverlayPaths : nullptr;
}
static void OverlayPaths_ReadLine(ImGuiContext *, ImGuiSettingsHandler *, void *entry, const char *line)
{
	OverlayPathsSettings *s = (OverlayPathsSettings *)entry;
	const char *eq = strchr(line, '=');
	if (!eq)
		return;
	std::string key(line, eq - line);
	std::string val(eq + 1);

	if (key == "AppearanceAccentColor")
	{
		float red = 0.0f, green = 0.0f, blue = 0.0f;
		if (3 == std::sscanf(val.c_str(), "%f %f %f", &red, &green, &blue) &&
			std::isfinite(red) && std::isfinite(green) && std::isfinite(blue))
		{
			g_OverlayAppearance.Accent = ImVec4(
				std::clamp(red, 0.0f, 1.0f),
				std::clamp(green, 0.0f, 1.0f),
				std::clamp(blue, 0.0f, 1.0f), 1.0f);
		}
		return;
	}
	if (key == "AppearanceSectionBackgrounds")
	{
		if (val == "0" || val == "1")
			g_OverlayAppearance.SectionBackgrounds = val == "1";
		return;
	}
	if (key == "AppearanceContrast")
	{
		g_OverlayAppearance.Contrast = std::clamp(std::atoi(val.c_str()), 0, 1);
		return;
	}
	if (key == "AppearanceSpacing")
	{
		g_OverlayAppearance.Spacing = std::clamp(std::atoi(val.c_str()), 0, 1);
		return;
	}

	if (key == "SequencerTrackLayoutVersion")
	{
		g_SequencerTrackLayoutVersion = std::clamp(std::atoi(val.c_str()), 0, 3);
		return;
	}
	if (OverlayPaths_ReadDemoLibraryLine(s, key, val))
		return;

	if (key == "SequencerTracks")
	{
		int values[7];
		if (std::sscanf(val.c_str(), "%d %d %d %d %d %d %d", &values[0], &values[1], &values[2], &values[3],
						&values[4], &values[5], &values[6]) == 7)
		{
			for (int i = 0; i < 7; ++i)
				g_SequencerTracks[i] = std::clamp(values[i], -1, 1);
			// Older bookmark-enabled layouts could leave Demo events hidden by
			// default. Force it visible once during this migration; users can still
			// hide it explicitly afterwards from the Tracks menu.
			if (g_SequencerTrackLayoutVersion < 3 && g_SequencerTracks[5] <= 0)
				g_SequencerTracks[5] = 1;
			g_SequencerTrackLayoutVersion = 3;
		}
		return;
	}
	if (key == "SequencerSourcesOpen" || key == "SequencerPathsOpen" || key == "SequencerSequenceOpen")
	{
		if (val == "0" || val == "1")
		{
			if (key == "SequencerSourcesOpen") g_SequencerSourcesOpen = val == "1";
			else if (key == "SequencerPathsOpen") g_SequencerPathsOpen = val == "1";
			else g_SequencerSequenceOpen = val == "1";
		}
		return;
	}
	if (key == "SequencerPathMode")
	{
		g_SequencerPathMode = std::clamp(std::atoi(val.c_str()), 0, 2);
		return;
	}
	if (key == "CameraInspectorTab")
	{
		g_OverlayPaths.cameraInspectorTab = std::clamp(std::atoi(val.c_str()), 0, 7);
		return;
	}
	if (key == "StudioDockLayoutVersion")
	{
		g_OverlayPaths.studioDockLayoutVersion = std::clamp(std::atoi(val.c_str()), 0, kStudioDockLayoutVersion);
		return;
	}
	if (key == "CampathEditorTab")
	{
		const int savedTab = std::clamp(std::atoi(val.c_str()), 0, 3);
		g_OverlayPaths.campathEditorTab = savedTab == 3 ? 0 : savedTab;
		return;
	}
	if (key == "EditorWorkspaceTab")
	{
		g_OverlayPaths.editorWorkspaceTab = std::clamp(std::atoi(val.c_str()), 0, 5);
		return;
	}
	if (key == "EditorInspectorContext")
	{
		g_OverlayPaths.editorInspectorContext = std::clamp(std::atoi(val.c_str()), 0, 6);
		return;
	}
	if (key == "GraphSideRailWidth")
	{
		char *end = nullptr;
		errno = 0;
		const float width = std::strtof(val.c_str(), &end);
		if (!errno && end != val.c_str() && !*end && std::isfinite(width))
			s->graphSideRailWidth = std::clamp(width, 140.0f, 320.0f);
		return;
	}
	if (key == "CacheTrailSeconds")
	{
		char *end = nullptr;
		const double seconds = std::strtod(val.c_str(), &end);
		if (end != val.c_str() && !*end && std::isfinite(seconds) && seconds >= .05 && seconds <= 30)
			g_SceneDrawing.TrailSeconds = seconds;
		return;
	}
	bool *option = nullptr;
	if (key == "CacheBoundsMissingOnly")
		option = &g_SceneDrawing.BoundsMissingOnly;
	for (int i = 0; i < advancedfx::SceneCache::CategoryCount; ++i)
		if (key == "CacheBoundCategory" + std::to_string(i))
			option = &g_SceneDrawing.BoundCategories[i];
	if (key == "CacheBounds")
		option = &g_SceneDrawing.Bounds;
	if (key == "CacheTrails")
		option = &g_SceneDrawing.Trails;
	for (int i = 0; i < advancedfx::SceneCache::CategoryCount; ++i)
		if (key == "CacheTrailCategory" + std::to_string(i))
			option = &g_SceneDrawing.TrailCategories[i];
	if (key == "CachePlayers")
		option = &g_ScenePlayerModels;
	if (key == "CacheProjectiles")
		option = &g_SceneProjectiles;
	if (key == "CacheWeapons")
		option = &g_SceneWeapons;
	if (key == "CacheCosmetics")
		option = &g_SceneCosmetics;
	if (key == "CacheRagdolls")
		option = &g_SceneRagdolls;
	if (key == "CacheGibs")
		option = &g_SceneGibs;
	if (key == "CacheBuildings")
		option = &g_SceneBuildings;
	if (key == "CacheProps")
		option = &g_SceneProps;
	if (key == "CacheSmooth")
		option = &g_SceneSmoothAnimation;
	if (key == "ShowProjectWindow") option = &g_ShowProjectWindow;
	if (key == "ShowSettingsWindow") option = &g_ShowSettingsWindow;
	if (key == "ShowSequencer")
		option = &g_ShowSequencer;
	if (key == "ShowCameraControl")
		option = &g_ShowCameraControl;
	if (key == "ShowCurveEditor")
		option = &g_ShowCurveEditor;
	if (key == "ShowEditorInspector")
		option = &g_ShowEditorInspector;
	if (key == "ShowGizmo")
		option = &g_ShowGizmo;
	if (key == "CameraGuides") option=&g_ShowCameraGuides;
	if (key == "CameraFrustums") option=&g_CameraFrustums;
	if (key == "PreviewHud")
		option = &g_PreviewHudEnabled;
	if (key == "FixRecorderSoundMode")
	{
		if (val == "0" || val == "1" || val == "2")
		{
			g_DemoRecorderSoundMode = static_cast<RecorderSoundMode>(std::atoi(val.c_str()));
			g_DemoRecorderSoundModeExplicit = true;
		}
		return;
	}
	// Migrate the old boolean preference when no new-format value is present.
	if (key == "FixRecorderMute")
	{
		if (!g_DemoRecorderSoundModeExplicit && (val == "0" || val == "1"))
			g_DemoRecorderSoundMode = val == "1" ? RecorderSoundMode::Muted : RecorderSoundMode::Default;
		return;
	}
	if (key == "FixNoStaticPropFade")
		option = &g_NoStaticPropFade;
	if (key == "FixDeathcam")
		option = &g_DemoDeathcam;
	if (key == "FixSniperPov")
		option = &g_DemoSniperPov;
	if (key == "FixPovScreenOverlay")
		option = &g_DemoPovScreenOverlay;
	if (key == "FixSmoothMovement")
		option = &g_DemoSmooth;
	if (option)
	{
		if (val == "0" || val == "1")
			*option = val == "1";
		return;
	}
	if (key == "CacheModels")
	{
		if (val == "0" || val == "1")
			g_SceneDrawModels.store(val == "1");
		return;
	}
	if (key == "CacheBudgetMiB")
	{
		char *end = nullptr;
		errno = 0;
		const auto budget = std::strtol(val.c_str(), &end, 10);
		if (!errno && end != val.c_str() && !*end && budget >= 1 && budget <= 1024)
			SetSceneCacheBudgetBytes(size_t(budget) * 1048576);
		return;
	}
	if (key == "FixInterpolationSeconds")
	{
		char *end = nullptr;
		const double seconds = std::strtod(val.c_str(), &end);
		if (end != val.c_str() && !*end && std::isfinite(seconds) && seconds >= .001 && seconds <= 1)
			g_DemoInterpolation = seconds;
		return;
	}
	if (key == "CampathDir")
	{
		s->campathDir = val;
		if (!val.empty())
		{
			s_campathOpenDialog.SetDirectory(val);
			s_campathSaveDialog.SetDirectory(val);
		}
	}
	else if (key == "RecordBrowseDir")
		s->recordBrowseDir = val;
	else if (key == "RecordOutputDir")
		s->recordOutputDir = val;
	else if (key == "DemoDir")
		s->demoDir = val;
	else if (key == "UiScale")
	{
		float v = std::strtof(val.c_str(), nullptr);
		if (std::isfinite(v))
			g_UiScale = std::clamp(v, 0.5f, 2.0f);
	}
	else if (key == "Font")
		g_FontChoice = std::clamp(atoi(val.c_str()), 0, 3);
	else if (key == "DrawNames")
		g_CampathDrawer.SetDrawNames(atoi(val.c_str()) != 0);
	else if (key == "DrawHolds")
		g_CampathDrawer.SetDrawHolds(atoi(val.c_str()) != 0);
	else if (key == "DrawDurations")
		g_CampathDrawer.SetDrawDurations(atoi(val.c_str()) != 0);
	else if (key == "SeekMode")
		MirvCampathPreview_SetSeekOptions(atoi(val.c_str()), MirvCampathPreview_GetSeekScale());
	else if (key == "SeekScale")
		MirvCampathPreview_SetSeekOptions(MirvCampathPreview_GetSeekMode(),
										  std::strtod(val.c_str(), nullptr));
	else if (key == "Autosave")
		g_Autosave = atoi(val.c_str()) != 0;
	else if (key == "AutosaveSeconds")
	{
		double v = std::strtod(val.c_str(), nullptr);
		if (std::isfinite(v))
			g_AutosaveSeconds = std::clamp(v, 5.0, 3600.0);
	}
	else if (key == "Docking")
		g_Docking = atoi(val.c_str()) != 0;
	else if (key == "RecordFps")
	{
		if (!val.empty() && val.size() < sizeof(g_RecordFps))
			std::snprintf(g_RecordFps, sizeof(g_RecordFps), "%s", val.c_str());
	}
	else if (key == "RecordAutoResume") g_RecordAutoResume = atoi(val.c_str()) != 0;
	else if (key == "RecordAutoPause") g_RecordAutoPause = atoi(val.c_str()) != 0;
	else if (key == "RecordAutoClose") g_RecordAutoClose = atoi(val.c_str()) != 0;
	else if (key == "RecordAutoStopOnOpen") g_RecordAutoStopOnOpen = atoi(val.c_str()) != 0;
	else if (key == "RecordHotkeyMods")
		g_RecordHotkeyMods = (unsigned int)atoi(val.c_str()) & 7u;
	else if (key == "RecordHotkey")
	{
		int value = atoi(val.c_str());
		if (value >= 0 && value <= 255 && value != VK_F8 && !RecordModifierKey((unsigned int)value))
			g_RecordHotkey = (unsigned int)value;
	}
	else if (key == "RecordOrganizationMode")
	{
		// Migrate the previous grouped-by-demo preference into the optional folder field.
		s->recordFolderTemplate = atoi(val.c_str()) == 1 ? "{demo}" : "";
	}
	else if (key == "RecordDemoFolderTemplate")
	{
		if (!s->recordFolderTemplate.empty() && val.size() <= 512)
			s->recordFolderTemplate = val.empty() ? "{demo}" : val;
	}
	else if (key == "RecordFolderTemplate") { if (val.size() <= 512) s->recordFolderTemplate = val; }
	else if (key == "RecordVideoFileTemplate")
	{
		if (val.size() <= 512)
		{
			s->recordVideoFileTemplate = val;
			const std::string legacyLabel = "_{name}";
			std::size_t at = 0;
			while ((at = s->recordVideoFileTemplate.find(legacyLabel, at)) != std::string::npos)
				s->recordVideoFileTemplate.erase(at, legacyLabel.size());
			at = 0;
			while ((at = s->recordVideoFileTemplate.find("{name}", at)) != std::string::npos)
				s->recordVideoFileTemplate.erase(at, 6);
		}
	}
	else if (key == "RecordMergeAudioVideo") s->recordMergeAudioVideo = atoi(val.c_str()) != 0;
	else if (key == "RecordWavAudio") { s->recordWavAudio = atoi(val.c_str()) != 0; s->recordWavAudioKnown = true; }
	else if (key == "RecordResolutionPreset") s->recordResolutionPreset = std::clamp(atoi(val.c_str()), 0, 6);
	else if (key == "RecordResolutionWidth") s->recordResolutionWidth = std::clamp(atoi(val.c_str()), 0, 16384);
	else if (key == "RecordResolutionHeight") s->recordResolutionHeight = std::clamp(atoi(val.c_str()), 0, 16384);
	else if (key == "RecordResolutionFit") s->recordResolutionFit = atoi(val.c_str()) != 0;
	else if (key == "RecordResolutionConfigured") s->recordResolutionConfigured = atoi(val.c_str()) != 0;
	else if (key == "RecordHideHud") { s->recordHideHud = atoi(val.c_str()) != 0; s->recordHideHudKnown = true; }
	else if (key == "RecordGpuCapture") { s->recordGpuCapture = atoi(val.c_str()) != 0; s->recordGpuCaptureKnown = true; }
	else if (key == "RecordScreenEnabled") { s->recordScreenEnabled = atoi(val.c_str()) != 0; s->recordScreenEnabledKnown = true; }
	else if (key == "RecordCinematicTime") { s->recordCinematicTime = atoi(val.c_str()) != 0; s->recordCinematicTimeKnown = true; }
	else if (key == "RecordPassPreferencesStored") s->recordPassPreferencesStored = atoi(val.c_str()) != 0;
	else if (key == "RecordSeparatePassesConfigured") s->recordSeparatePassesConfigured = atoi(val.c_str()) != 0;
	else if (key == "RecordPassMask") s->recordPassMask = std::strtoul(val.c_str(), nullptr, 10) & 31u;
	else if (key == "RecordFullReference") s->recordFullReference = atoi(val.c_str()) != 0;
	else if (key == "RecordPassAlpha") s->recordPassAlpha = atoi(val.c_str()) != 0;
	else if (key == "RecordPassBackground") s->recordPassBackground = std::strtoul(val.c_str(), nullptr, 10) & 0xffffffu;
	else if (key == "RecordPanelLogOpen") s->recordLogOpen = atoi(val.c_str()) != 0;
	else if (key == "RecordPanelBehaviorOpen") s->recordBehaviorOpen = atoi(val.c_str()) != 0;
	else if (key == "RecordPanelResolutionOpen") s->recordResolutionOpen = atoi(val.c_str()) != 0;
	else if (key == "RecordPanelPassesOpen") s->recordPassesOpen = atoi(val.c_str()) != 0;
	else if (key == "RecordPanelNamingOpen") s->recordNamingOpen = atoi(val.c_str()) != 0;
	else if (key == "RecordPanelProfileOpen") s->recordProfileOpen = atoi(val.c_str()) != 0;
}
static void OverlayPaths_WriteAll(ImGuiContext *, ImGuiSettingsHandler *handler, ImGuiTextBuffer *out_buf)
{
	out_buf->appendf("[%s][%s]\n", handler->TypeName, "Paths");
	if (!g_OverlayPaths.campathDir.empty())
		out_buf->appendf("CampathDir=%s\n", g_OverlayPaths.campathDir.c_str());
	if (!g_OverlayPaths.recordBrowseDir.empty())
		out_buf->appendf("RecordBrowseDir=%s\n", g_OverlayPaths.recordBrowseDir.c_str());
	if (!g_OverlayPaths.recordOutputDir.empty())
		out_buf->appendf("RecordOutputDir=%s\n", g_OverlayPaths.recordOutputDir.c_str());
	if (!g_OverlayPaths.demoDir.empty())
		out_buf->appendf("DemoDir=%s\n", g_OverlayPaths.demoDir.c_str());
	out_buf->appendf("DrawNames=%d\nDrawHolds=%d\nDrawDurations=%d\n", g_CampathDrawer.GetDrawNames(),
					 g_CampathDrawer.GetDrawHolds(), g_CampathDrawer.GetDrawDurations());
	out_buf->appendf("SeekMode=%d\nSeekScale=%.6f\n", MirvCampathPreview_GetSeekMode(),
					 MirvCampathPreview_GetSeekScale());
	out_buf->appendf("Autosave=%d\nAutosaveSeconds=%.3f\n", g_Autosave ? 1 : 0, g_AutosaveSeconds);
	out_buf->appendf("UiScale=%.3f\nFont=%d\nDocking=%d\n", g_UiScale, g_FontChoice, g_Docking ? 1 : 0);
	out_buf->appendf("AppearanceAccentColor=%.3f %.3f %.3f\nAppearanceSectionBackgrounds=%d\n"
		"AppearanceContrast=%d\nAppearanceSpacing=%d\n",
		g_OverlayAppearance.Accent.x, g_OverlayAppearance.Accent.y, g_OverlayAppearance.Accent.z,
		int(g_OverlayAppearance.SectionBackgrounds), g_OverlayAppearance.Contrast, g_OverlayAppearance.Spacing);
	out_buf->appendf("RecordFps=%s\nRecordAutoResume=%d\nRecordAutoPause=%d\n"
		"RecordAutoClose=%d\nRecordAutoStopOnOpen=%d\nRecordHotkey=%u\nRecordHotkeyMods=%u\n\n",
		g_RecordFps, (int)g_RecordAutoResume, (int)g_RecordAutoPause,
		(int)g_RecordAutoClose, (int)g_RecordAutoStopOnOpen, g_RecordHotkey, g_RecordHotkeyMods);
	out_buf->appendf("RecordFolderTemplate=%s\nRecordVideoFileTemplate=%s\nRecordMergeAudioVideo=%d\n",
		g_OverlayPaths.recordFolderTemplate.c_str(), g_OverlayPaths.recordVideoFileTemplate.c_str(),
		(int)g_OverlayPaths.recordMergeAudioVideo);
	out_buf->appendf("RecordWavAudio=%d\nRecordWavAudioKnown=%d\n",
		(int)g_OverlayPaths.recordWavAudio, (int)g_OverlayPaths.recordWavAudioKnown);
	out_buf->appendf("RecordResolutionPreset=%d\nRecordResolutionWidth=%d\nRecordResolutionHeight=%d\n"
		"RecordResolutionFit=%d\nRecordResolutionConfigured=%d\n",
		g_OverlayPaths.recordResolutionPreset, g_OverlayPaths.recordResolutionWidth,
		g_OverlayPaths.recordResolutionHeight, (int)g_OverlayPaths.recordResolutionFit,
		(int)g_OverlayPaths.recordResolutionConfigured);
	out_buf->appendf("RecordHideHud=%d\nRecordGpuCapture=%d\nRecordScreenEnabled=%d\n"
		"RecordCinematicTime=%d\n", (int)g_OverlayPaths.recordHideHud,
		(int)g_OverlayPaths.recordGpuCapture, (int)g_OverlayPaths.recordScreenEnabled,
		(int)g_OverlayPaths.recordCinematicTime);
	out_buf->appendf("RecordPassPreferencesStored=%d\nRecordSeparatePassesConfigured=%d\n"
		"RecordPassMask=%u\nRecordFullReference=%d\nRecordPassAlpha=%d\nRecordPassBackground=%u\n",
		(int)g_OverlayPaths.recordPassPreferencesStored, (int)g_OverlayPaths.recordSeparatePassesConfigured,
		g_OverlayPaths.recordPassMask, (int)g_OverlayPaths.recordFullReference,
		(int)g_OverlayPaths.recordPassAlpha, g_OverlayPaths.recordPassBackground);
	out_buf->appendf("RecordPanelLogOpen=%d\nRecordPanelBehaviorOpen=%d\nRecordPanelResolutionOpen=%d\n"
		"RecordPanelPassesOpen=%d\nRecordPanelNamingOpen=%d\nRecordPanelProfileOpen=%d\n",
		(int)g_OverlayPaths.recordLogOpen, (int)g_OverlayPaths.recordBehaviorOpen,
		(int)g_OverlayPaths.recordResolutionOpen, (int)g_OverlayPaths.recordPassesOpen,
		(int)g_OverlayPaths.recordNamingOpen, (int)g_OverlayPaths.recordProfileOpen);
	out_buf->appendf("RecordHideHudKnown=%d\nRecordGpuCaptureKnown=%d\nRecordScreenEnabledKnown=%d\n"
		"RecordCinematicTimeKnown=%d\n\n", (int)g_OverlayPaths.recordHideHudKnown,
		(int)g_OverlayPaths.recordGpuCaptureKnown, (int)g_OverlayPaths.recordScreenEnabledKnown,
		(int)g_OverlayPaths.recordCinematicTimeKnown);
	out_buf->appendf("SequencerSourcesOpen=%d\nSequencerPathsOpen=%d\nSequencerSequenceOpen=%d\n",
					 int(g_SequencerSourcesOpen), int(g_SequencerPathsOpen), int(g_SequencerSequenceOpen));
	out_buf->appendf("SequencerTrackLayoutVersion=3\nSequencerTracks=%d %d %d %d %d %d %d\nSequencerPathMode=%d\n", g_SequencerTracks[0],
					 g_SequencerTracks[1], g_SequencerTracks[2], g_SequencerTracks[3], g_SequencerTracks[4],
					 g_SequencerTracks[5], g_SequencerTracks[6], g_SequencerPathMode);
	out_buf->appendf("CachePlayers=%d\n", int(g_ScenePlayerModels));
	out_buf->appendf("CacheProjectiles=%d\n", int(g_SceneProjectiles));
	out_buf->appendf("CacheWeapons=%d\n", int(g_SceneWeapons));
	out_buf->appendf("CacheCosmetics=%d\n", int(g_SceneCosmetics));
	out_buf->appendf("CacheRagdolls=%d\n", int(g_SceneRagdolls));
	out_buf->appendf("CacheGibs=%d\n", int(g_SceneGibs));
	out_buf->appendf("CacheBuildings=%d\n", int(g_SceneBuildings));
	out_buf->appendf("CacheProps=%d\n", int(g_SceneProps));
	out_buf->appendf("CacheSmooth=%d\n", int(g_SceneSmoothAnimation));
	out_buf->appendf("CacheModels=%d\n", int(g_SceneDrawModels.load()));
	out_buf->appendf("CacheBounds=%d\nCacheTrails=%d\nCacheTrailSeconds=%.3f\n",
	                 int(g_SceneDrawing.Bounds && !g_SceneDrawing.BoundsSelectedOnly),
	                 int(g_SceneDrawing.Trails), g_SceneDrawing.TrailSeconds);
	for (int i = 0; i < advancedfx::SceneCache::CategoryCount; ++i)
		out_buf->appendf("CacheTrailCategory%d=%d\n", i, int(g_SceneDrawing.TrailCategories[i]));
	out_buf->appendf("CacheBoundsMissingOnly=%d\n", int(g_SceneDrawing.BoundsMissingOnly));
	for (int i = 0; i < advancedfx::SceneCache::CategoryCount; ++i)
		out_buf->appendf("CacheBoundCategory%d=%d\n", i, int(g_SceneDrawing.BoundCategories[i]));
	out_buf->appendf("CameraInspectorTab=%d\nStudioDockLayoutVersion=%d\nCampathEditorTab=%d\n"
		"EditorWorkspaceTab=%d\nEditorInspectorContext=%d\n",
		g_OverlayPaths.cameraInspectorTab, g_OverlayPaths.studioDockLayoutVersion, g_OverlayPaths.campathEditorTab,
		g_OverlayPaths.editorWorkspaceTab, g_OverlayPaths.editorInspectorContext);
	out_buf->appendf("GraphSideRailWidth=%.1f\n", g_OverlayPaths.graphSideRailWidth);
	out_buf->appendf("ShowProjectWindow=%d\n", int(g_ShowProjectWindow));
	out_buf->appendf("ShowSettingsWindow=%d\n", int(g_ShowSettingsWindow));
	out_buf->appendf("ShowSequencer=%d\n", int(g_ShowSequencer));
	out_buf->appendf("ShowCameraControl=%d\n", int(g_ShowCameraControl));
	out_buf->appendf("ShowCurveEditor=%d\n", int(g_ShowCurveEditor));
	out_buf->appendf("ShowEditorInspector=%d\n", int(g_ShowEditorInspector));
	out_buf->appendf("ShowGizmo=%d\n", int(g_ShowGizmo));
	out_buf->appendf("PreviewHud=%d\n", int(g_PreviewHudEnabled));
	out_buf->appendf("CameraGuides=%d\nCameraFrustums=%d\n",int(g_ShowCameraGuides),int(g_CameraFrustums));
	out_buf->appendf("FixRecorderSoundMode=%d\n", static_cast<int>(g_DemoRecorderSoundMode));
	out_buf->appendf("FixNoStaticPropFade=%d\n", int(g_NoStaticPropFade));
	out_buf->appendf("FixDeathcam=%d\n", int(g_DemoDeathcam));
	out_buf->appendf("FixSniperPov=%d\n", int(g_DemoSniperPov));
	out_buf->appendf("FixPovScreenOverlay=%d\n", int(g_DemoPovScreenOverlay));
	out_buf->appendf("FixSmoothMovement=%d\n", int(g_DemoSmooth));
	out_buf->appendf("CacheBudgetMiB=%zu\nFixInterpolationSeconds=%.6f\n\n", SceneCacheBudgetBytes() / 1048576,
	                 g_DemoInterpolation);

	const auto &d = g_OverlayPaths.demoLibrary;
	out_buf->appendf("DemoLibraryQuery=%s\nDemoLibraryDemoFilter=%s\nDemoLibraryMapFilter=%s\n"
	                 "DemoLibraryEventFilter=%s\nDemoLibraryConditionFilter=%s\n"
	                 "DemoLibraryPlayerFilter=%s\nDemoLibraryWeaponFilter=%s\n"
	                 "DemoLibraryAttackerNameFilter=%s\nDemoLibraryVictimNameFilter=%s\n"
	                 "DemoLibraryAssisterNameFilter=%s\n",
		d.Query.c_str(), d.DemoFilter.c_str(), d.MapFilter.c_str(), d.EventFilter.c_str(),
		d.ConditionFilter.c_str(), d.PlayerFilter.c_str(), d.WeaponFilter.c_str(),
		d.AttackerNameFilter.c_str(), d.VictimNameFilter.c_str(), d.AssisterNameFilter.c_str());
	out_buf->appendf("DemoLibrarySearchSourceRoot=%s\nDemoLibraryBookmarkQuery=%s\n"
	                 "DemoLibraryBookmarkSourceRoot=%s\nDemoLibraryBookmarkDemoFile=%s\n"
	                 "DemoLibraryBookmarkSelectedLabel=%s\nDemoLibraryBookmarkSelectedRecordedAt=%s\n"
	                 "DemoLibraryBookmarkSelectedTick=%d\nDemoLibraryBookmarkSelectedMasterLineIndex=%llu\n"
	                 "DemoLibrarySelectedCollectionId=%llu\nDemoLibrarySelectedReferenceId=%llu\n"
	                 "DemoLibraryCollectionSourceFilter=%s\n"
	                 "DemoLibrarySequencerDetailsTab=%d\nDemoLibraryNewMomentEndTick=%d\n",
		d.SearchSourceRoot.c_str(), d.BookmarkQuery.c_str(), d.BookmarkSourceRoot.c_str(),
		d.BookmarkDemoFile.c_str(), d.BookmarkSelectedLabel.c_str(), d.BookmarkSelectedRecordedAt.c_str(),
		d.BookmarkSelectedTick, d.BookmarkSelectedMasterLineIndex,
		d.SelectedCollectionId, d.SelectedReferenceId, d.CollectionSourceFilter.c_str(),
		d.SequencerDetailsTab, d.NewMomentEndTick);
	out_buf->appendf("DemoLibrarySelectedResultFile=%s\nDemoLibrarySelectedResultSourceRoot=%s\n"
	                 "DemoLibrarySelectedResultName=%s\nDemoLibrarySelectedResultTick=%d\n"
	                 "DemoLibrarySelectedResultSummaryHash=%llu\n",
		d.SelectedResultFile.c_str(), d.SelectedResultSourceRoot.c_str(),
		d.SelectedResultName.c_str(), d.SelectedResultTick, d.SelectedResultSummaryHash);
	out_buf->appendf("DemoLibrarySearchResultsHeight=%.1f\n", d.SearchResultsHeight);
	out_buf->appendf("DemoLibrarySequencerEventSearch=%s\nDemoLibrarySequencerEventCondition=%s\n"
	                 "DemoLibrarySequencerEventPlayerName=%s\nDemoLibrarySequencerEventAttackerName=%s\n"
	                 "DemoLibrarySequencerEventVictimName=%s\nDemoLibrarySequencerEventAssisterName=%s\n",
		d.SequencerEventSearch.c_str(), d.SequencerEventCondition.c_str(),
		d.SequencerEventPlayerName.c_str(), d.SequencerEventAttackerName.c_str(),
		d.SequencerEventVictimName.c_str(), d.SequencerEventAssisterName.c_str());
	out_buf->appendf("DemoLibrarySourceFoldersOpen=%d\nDemoLibraryNetworkDiagnosticsOpen=%d\n"
	                 "DemoLibraryIndexingOptionsOpen=%d\nDemoLibraryAdvancedFiltersOpen=%d\n"
	                 "DemoLibraryEventBrowseOpen=%d\nDemoLibraryBookmarksOpen=%d\n"
	                 "DemoLibraryCollectionsOpen=%d\nDemoLibraryIndexBreakdownOpen=%d\n"
	                 "DemoLibraryMostCommonDerivedEventsOpen=%d\nDemoLibraryUninterpretedPropertiesOpen=%d\n"
	                 "DemoLibraryEventsTabAdvancedFiltersOpen=%d\n",
		int(d.SourceFoldersOpen), int(d.NetworkDiagnosticsOpen), int(d.IndexingOptionsOpen),
		int(d.AdvancedFiltersOpen), int(d.EventBrowseOpen), int(d.BookmarksOpen),
		int(d.CollectionsOpen), int(d.IndexBreakdownOpen), int(d.MostCommonDerivedEventsOpen),
		int(d.UninterpretedPropertiesOpen), int(d.EventsTabAdvancedFiltersOpen));
	for (const auto &entry : d.SourceFolderOpen)
		out_buf->appendf("DemoLibrarySourceFolderOpen=%d|%s\n", int(entry.second), entry.first.c_str());
	for (const auto &entry : d.BookmarkEditorOpen)
		out_buf->appendf("DemoLibraryBookmarkEditorOpen=%d|%s\n", int(entry.second), entry.first.c_str());
	out_buf->appendf("DemoLibraryAttackerClassFilter=%d\nDemoLibraryVictimClassFilter=%d\n"
	                 "DemoLibraryAssisterClassFilter=%d\nDemoLibraryAttackerTeamFilter=%d\n"
	                 "DemoLibraryVictimTeamFilter=%d\nDemoLibraryAssisterTeamFilter=%d\n"
	                 "DemoLibrarySpecialKillFilter=%d\nDemoLibraryMomentFilter=%d\n"
	                 "DemoLibraryDeathCauseFilter=%d\nDemoLibraryDeathCriticalFilter=%d\n"
	                 "DemoLibraryMedigunTypeFilter=%d\nDemoLibraryPlayerClassFilter=%d\n"
	                 "DemoLibraryPlayerTeamFilter=%d\nDemoLibraryMinTick=%d\nDemoLibraryMaxTick=%d\n"
	                 "DemoLibraryEventLeadTicks=%d\nDemoLibraryEventBrowseCategory=%d\n"
	                 "DemoLibraryCategoriesMask=%llu\n",
		d.AttackerClassFilter, d.VictimClassFilter, d.AssisterClassFilter,
		d.AttackerTeamFilter, d.VictimTeamFilter, d.AssisterTeamFilter,
		d.SpecialKillFilter, d.MomentFilter, d.DeathCauseFilter, d.DeathCriticalFilter,
		d.MedigunTypeFilter, d.PlayerClassFilter, d.PlayerTeamFilter,
		d.MinTick, d.MaxTick, d.EventLeadTicks, d.EventBrowseCategory, d.CategoriesMask);
	out_buf->appendf("DemoLibrarySequencerEventAttackerClass=%d\nDemoLibrarySequencerEventVictimClass=%d\n"
	                 "DemoLibrarySequencerEventAssisterClass=%d\nDemoLibrarySequencerEventAttackerTeam=%d\n"
	                 "DemoLibrarySequencerEventVictimTeam=%d\nDemoLibrarySequencerEventAssisterTeam=%d\n"
	                 "DemoLibrarySequencerEventSpecialKill=%d\nDemoLibrarySequencerEventMoment=%d\n"
	                 "DemoLibrarySequencerEventDeathCause=%d\nDemoLibrarySequencerEventDeathCritical=%d\n"
	                 "DemoLibrarySequencerEventMedigunType=%d\nDemoLibrarySequencerEventPlayerClass=%d\n"
	                 "DemoLibrarySequencerEventPlayerTeam=%d\nDemoLibrarySequencerEventCategoriesMask=%llu\n",
		d.SequencerEventAttackerClass, d.SequencerEventVictimClass, d.SequencerEventAssisterClass,
		d.SequencerEventAttackerTeam, d.SequencerEventVictimTeam, d.SequencerEventAssisterTeam,
		d.SequencerEventSpecialKill, d.SequencerEventMoment, d.SequencerEventDeathCause,
		d.SequencerEventDeathCritical, d.SequencerEventMedigunType, d.SequencerEventPlayerClass,
		d.SequencerEventPlayerTeam, d.SequencerEventCategoriesMask);
	out_buf->appendf("DemoLibraryAirshotsOnly=%d\nDemoLibraryRecorderDeathsOnly=%d\n"
	                 "DemoLibraryAutoIndexOpenedDemos=%d\nDemoLibraryBookmarkSeekWithLeadIn=%d\n",
		int(d.AirshotsOnly), int(d.RecorderDeathsOnly), int(d.AutoIndexOpenedDemos),
		int(d.BookmarkSeekWithLeadIn));
	out_buf->appendf("DemoLibrarySequencerEventAirshotsOnly=%d\nDemoLibrarySequencerEventRecorderOnly=%d\n",
	                int(d.SequencerEventAirshotsOnly), int(d.SequencerEventRecorderOnly));
	out_buf->append("\n");
}

static void SaveOverlayPreferences()
{
	if (!g_OverlayPreferencesReady || !ImGui::GetCurrentContext())
		return;
	CheckOverlayPreferences();
	const char *file = ImGui::GetIO().IniFilename;
	if (file && *file)
		ImGui::SaveIniSettingsToDisk(file);
}

// Keep the selected output directory separate from the file browser's last
// location. The former controls recording; the latter only improves browsing.
static void SetRecordingOutputDirectory(const char *path)
{
	if (!path)
		return;
	AfxStreams_SetRecordNameUtf8(path);
	g_OverlayPaths.recordOutputDir = path;
}

static void RestoreRecordingOutputDirectory()
{
	if (!g_OverlayPaths.recordOutputDir.empty())
		SetRecordingOutputDirectory(g_OverlayPaths.recordOutputDir.c_str());
}

static void RestoreRecordingPreferences()
{
	Recording::SetOutputTemplates(g_OverlayPaths.recordFolderTemplate.c_str(),
		g_OverlayPaths.recordVideoFileTemplate.c_str());
	Recording::SetAudioVideoMerge(g_OverlayPaths.recordMergeAudioVideo);
	if (g_OverlayPaths.recordWavAudioKnown)
		Recording::SetWavAudioEnabled(g_OverlayPaths.recordWavAudio);
	if (g_OverlayPaths.recordGpuCaptureKnown)
		Recording::SetGpuCaptureEnabled(g_OverlayPaths.recordGpuCapture);
	if (g_OverlayPaths.recordScreenEnabledKnown && !g_OverlayPaths.recordPassPreferencesStored)
		Recording::SetScreenEnabled(g_OverlayPaths.recordScreenEnabled);
	if (g_OverlayPaths.recordPassPreferencesStored && Recording::SeparatePassSupported())
	{
		Recording::ResetSeparateOutputs();
		if (g_OverlayPaths.recordSeparatePassesConfigured)
		{
			for (unsigned i = 0; i < unsigned(Tf2RenderPass::Count); ++i)
				Recording::SetPassEnabled(i, (g_OverlayPaths.recordPassMask & (1u << i)) != 0);
			Recording::SetFullReference(g_OverlayPaths.recordFullReference);
		}
		Recording::SetPassAlpha(g_OverlayPaths.recordPassAlpha);
		Recording::SetPassBackground(g_OverlayPaths.recordPassBackground);
	}
	if (g_OverlayPaths.recordHideHudKnown)
		Afx_ExecClientCmd(g_OverlayPaths.recordHideHud ? "cl_drawhud 0" : "cl_drawhud 1");
	if (g_OverlayPaths.recordCinematicTimeKnown && (g_SourceSdkVer == SourceSdkVer_TF2 || g_SourceSdkVer == SourceSdkVer_TF2Classified))
		Afx_ExecClientCmd(g_OverlayPaths.recordCinematicTime ? "mirv_timescale enable" : "mirv_timescale off");
	if (g_OverlayPaths.recordResolutionConfigured && g_SourceSdkVer == SourceSdkVer_TF2)
	{
		char command[128];
		std::snprintf(command, sizeof(command), "mirv_resolution apply %d %d %d",
			g_OverlayPaths.recordResolutionWidth, g_OverlayPaths.recordResolutionHeight,
			(int)g_OverlayPaths.recordResolutionFit);
		Afx_ExecClientCmd(command);
	}
}

bool RecordingPanelHeader(const char *label, unsigned panel, bool defaultOpen)
{
	bool *open = nullptr;
	switch (panel)
	{
	case 0: open = &g_OverlayPaths.recordLogOpen; break;
	case 1: open = &g_OverlayPaths.recordBehaviorOpen; break;
	case 2: open = &g_OverlayPaths.recordResolutionOpen; break;
	case 3: open = &g_OverlayPaths.recordPassesOpen; break;
	case 4: open = &g_OverlayPaths.recordNamingOpen; break;
	case 5: open = &g_OverlayPaths.recordProfileOpen; break;
	default: return ImGui::CollapsingHeader(label, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
	}
	ImGui::SetNextItemOpen(*open, ImGuiCond_Always);
	const bool expanded = ImGui::CollapsingHeader(label);
	if (ImGui::IsItemToggledOpen())
	{
		*open = expanded;
		ImGui::MarkIniSettingsDirty();
		SaveOverlayPreferences();
	}
	return expanded;
}

static void PathChanged(void *)
{
	g_SequencerNeedsRefresh = true;
	g_CurveCache.valid = false;
	if (g_LastCampathCtx.active)
	{
		bool found = false;
		for (auto it = g_Hook_VClient_RenderView.m_CamPath.GetBegin();
			 it != g_Hook_VClient_RenderView.m_CamPath.GetEnd(); ++it)
			if (it.GetTime() == g_LastCampathCtx.time)
			{
				found = true;
				g_LastCampathCtx.value = it.GetValue();
				break;
			}
		if (!found)
			g_LastCampathCtx.active = false;
	}
}
bool PreviewInsert()
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (g_ScenePreview)
		SceneCacheFrame(false);
	const bool cachedMode = SceneCachePreviewActive();
	auto cachedView = cachedMode ? SceneCacheView() : nullptr;
	if (cachedMode && !cachedView)
	{
		g_DocumentStatus = "Cached time has no coverage. Choose a recorded frame before inserting.";
		return false;
	}
	CancelEditGesture();
	BeginEdit();
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	const double time = cachedMode ? cachedView->ClientTime - path.GetOffset() : MirvCampathPreview_GetTime();
	const bool ok = path.Insert(time);
	FinishEdit();
	if (!ok)
	{
		g_DocumentStatus = "Insert requires an unoccupied interior time and Custom or Linear channels. The "
		                   "path was retained.";
		advancedfx::Warning("%s\n", g_DocumentStatus.c_str());
	}
	return ok;
}
bool PreviewCapture(bool replace)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (g_ScenePreview)
	{
		SceneCacheFrame(false);
		if (!SceneCacheView())
		{
			g_DocumentStatus = "Cached time has no coverage. Choose a recorded frame before capture.";
			return false;
		}
	}
	CancelEditGesture();
	BeginEdit();
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	double x, y, z, p, yaw, roll;
	float fov;
	Afx_GetLastCameraData(x, y, z, p, yaw, roll, fov);
	CamPathValue pose(x, y, z, p, yaw, roll, fov);
	bool ok = false;
	if (replace)
	{
		auto keys = path.CaptureState().Keys;
		auto selected = keys.end();
		size_t count = 0;
		for (auto it = keys.begin(); it != keys.end(); ++it)
			if (it->second.Selected)
			{
				selected = it;
				++count;
			}
		if (count == 1)
		{
			unsigned int channels = 0;
			for (int ch = 0; ch < 7; ++ch)
				if (!g_CurveLocked[ch])
					channels |= 1u << ch;
			ok = path.ReplacePose(selected->first, pose, channels);
		}
	}
	else
	{
		if (!path.GetSize())
		{
			path.PositionInterpMethod_set(CamPath::DI_CUSTOM);
			path.RotationInterpMethod_set(CamPath::QI_CUSTOM);
			path.FovInterpMethod_set(CamPath::DI_CUSTOM);
		}
		ok = path.AddPose(EditingClientTime(g_MirvTime.GetTime()) - path.GetOffset(), pose);
	}
	if (!ok)
	{
		g_DocumentStatus =
			replace ? "Replace requires one selected key and a pose compatible with neighbouring holds."
					: "Capture conflicts with an existing hold.";
		advancedfx::Warning("%s\n", g_DocumentStatus.c_str());
	}
	if (!IsOpen())
		FinishEdit();
	return ok;
}
bool PreviewHold(bool clear)
{
	CancelEditGesture();
	if (g_LockKeyTimes)
	{
		g_DocumentStatus = "Key times are locked; unlock them to edit holds.";
		return false;
	}
	BeginEdit();
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	auto keys = path.CaptureState().Keys;
	bool any = false;
	for (auto &key : keys)
		if (key.second.Selected)
		{
			any = true;
			key.second.HoldDuration = clear ? 0 : g_MirvTime.GetTime() - path.GetOffset() - key.first;
		}
	const bool ok = any && path.ReplaceKeys(keys);
	if (!ok)
	{
		g_DocumentStatus = "Select keys and capture a release after arrival, before the next different pose.";
		advancedfx::Warning("%s\n", g_DocumentStatus.c_str());
	}
	if (!IsOpen())
		FinishEdit();
	return ok;
}
void PreviewSelectAll()
{
	g_GraphChannels.clear();
	g_GraphSelectionRevision = ~0ull;
	CancelEditGesture();
	g_Hook_VClient_RenderView.m_CamPath.SelectAll();
}
bool PreviewAnchor()
{
	CancelEditGesture();
	for (bool locked : g_CurveLocked)
		if (locked)
		{
			g_DocumentStatus = "Unlock pose channels before anchoring the selection.";
			return false;
		}
	size_t index = 0;
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	for (auto it = path.GetBegin(); it != path.GetEnd(); ++it, ++index)
		if (it.GetValue().Selected)
		{
			char command[128];
			snprintf(command, sizeof(command), "mirv_campath edit anchor #%u current", (unsigned)index);
			Afx_ExecClientCmd(command);
			return true;
		}
	g_DocumentStatus = "Select an anchor key first (Ctrl+A anchors from the first key).";
	return false;
}
static void DrawSeekSettings()
{
	int mode = MirvCampathPreview_GetSeekMode();
	const char *items[] = {"Timescale", "Pause", "Continue (1x)"};
	if (ImGui::Combo("After seeking", &mode, items, 3))
	{
		MirvCampathPreview_SetSeekOptions(mode, MirvCampathPreview_GetSeekScale());
		ImGui::MarkIniSettingsDirty();
	}
	if (mode == 0)
	{
		double scale = MirvCampathPreview_GetSeekScale();
		if (ImGui::InputDouble("After-seek timescale", &scale, 0, 0, "%.3f") &&
			MirvCampathPreview_SetSeekOptions(mode, scale))
			ImGui::MarkIniSettingsDirty();
		TextSecondary("0 freezes models and particles after the seek completes.");
	}
}
static void SetKeySelection(const std::vector<int> &indices)
{
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	auto keys = path.CaptureState().Keys;
	g_GraphChannels.clear();
	g_GraphSelectionRevision = ~0ull;
	size_t index = 0;
	bool changed = false;
	for (auto &key : keys)
	{
		const bool selected = std::binary_search(indices.begin(), indices.end(), (int)index++);
		changed |= key.second.Selected != selected;
		key.second.Selected = selected;
	}
	if (changed)
		path.ReplaceKeys(keys);
}
static void DrawDocumentControls()
{
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	ImGui::TextUnformatted(paths.IsDirty() ? "Unsaved changes *" : "All changes saved");
	static char rename[129] = {};
	static unsigned long long lastId = 0;
	const auto state = paths.CaptureState();
	if (lastId != state.Paths[state.Active].Id || !ImGui::IsAnyItemActive())
	{
		lastId = state.Paths[state.Active].Id;
		snprintf(rename, sizeof(rename), "%s", paths.GetName(paths.GetActive()).c_str());
	}
	if (ImGui::InputText("Path name", rename, sizeof(rename), ImGuiInputTextFlags_EnterReturnsTrue))
		if (!paths.Rename(rename))
			g_DocumentStatus = "Use a nonempty, unique path name (up to 128 bytes).";
	bool muted = paths.IsMuted(paths.GetActive()), solo = paths.IsSolo(paths.GetActive()),
		 visible = paths.IsVisible(paths.GetActive());
	bool flagsChanged = ImGui::Checkbox("Disable playback", &muted);
	flagsChanged |= ImGui::Checkbox("Play only marked paths", &solo);
	flagsChanged |= ImGui::Checkbox("Visible in world", &visible);
	if (flagsChanged)
		paths.SetFlags(paths.GetActive(), muted, solo, visible);
	bool hold = g_Hook_VClient_RenderView.m_CamPath.GetHold();
	if (ImGui::Checkbox("Hold first / last pose outside path", &hold))
		g_Hook_VClient_RenderView.m_CamPath.SetHold(hold);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Classic mirv_campath hold: keep the endpoint pose before the first key and after "
						  "the last. Dim sequencer spans show this extension.");
	const auto winner = paths.GetPlaybackIndex(g_MirvTime.GetTime(), false);
	ImGui::Text("Playback: %s%s",
				winner < paths.GetCount() ? paths.GetName(winner).c_str() : "No eligible path",
				g_Hook_VClient_RenderView.m_CamPath.Enabled_get() ? "" : " (disabled)");
	DrawOverlayHint("Latest start wins overlaps. Duplicates start disabled. Marked paths exclude "
						"unmarked paths. Visibility only affects drawing.");
	if (!g_DocumentStatus.empty())
		ImGui::TextWrapped("%s", g_DocumentStatus.c_str());
	if (!g_RecoveryCandidates.empty())
	{
		ImGui::Separator();
		ImGui::Text("%u recovery backup(s) available", (unsigned)g_RecoveryCandidates.size());
		const ImGuiStyle &recoveryStyle = ImGui::GetStyle();
		const float recoveryButtonsWidth = ImGui::CalcTextSize("Recover latest backup").x +
			ImGui::CalcTextSize("Discard latest backup").x + 4.0f * recoveryStyle.FramePadding.x +
			recoveryStyle.ItemSpacing.x;
		const bool recoveryButtonsInline = ImGui::GetContentRegionAvail().x >= recoveryButtonsWidth;
		const ImVec2 recoveryButtonSize = recoveryButtonsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
		if (ImGui::Button("Recover latest backup", recoveryButtonSize))
		{
			const auto backup = g_RecoveryCandidates.front();
			UpdateRecovery(true);
			if (paths.LoadAll(backup.wstring().c_str(), true))
			{
				NewRecoverySession();
				g_DocumentStatus = "Recovered unsaved work. Save it with Save As or Save all.";
			}
			else
				g_DocumentStatus = "The recovery backup could not be read; current work was retained.";
		}
		if (recoveryButtonsInline) ImGui::SameLine();
		if (ImGui::Button("Discard latest backup", recoveryButtonSize))
		{
			std::error_code error;
			std::filesystem::remove(g_RecoveryCandidates.front(), error);
			ScanRecovery();
		}
	}
}
static void DrawKeyInspector()
{
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	auto keys = path.CaptureState().Keys;
	if (path.RotationInterpMethod_get() == CamPath::QI_CUSTOM && path.CanEval())
		for (auto &key : keys)
			if (key.second.Selected && !key.second.HasEuler)
				key.second.SetEulerAngles(path.EvalUnmodified(key.first).GetEulerAngles());
	std::vector<double> selected;
	for (const auto &key : keys)
		if (key.second.Selected)
			selected.push_back(key.first);
	ImGui::SeparatorText("Edit locks");
	const char *lockNames[] = {"X", "Y", "Z", "FOV", "Pitch", "Yaw", "Roll"};
	if (ImGui::BeginTable("##key_channel_locks", 4, ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::Checkbox("Lock key times", &g_LockKeyTimes);
		for (int ch = 0; ch < 3; ++ch)
		{
			ImGui::TableNextColumn();
			ImGui::PushID(ch);
			ImGui::Checkbox(lockNames[ch], &g_CurveLocked[ch]);
			ImGui::PopID();
		}
		ImGui::TableNextRow();
		for (int ch = 3; ch < 7; ++ch)
		{
			ImGui::TableNextColumn();
			ImGui::PushID(ch);
			ImGui::Checkbox(lockNames[ch], &g_CurveLocked[ch]);
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	TextSecondary("Checked channels are locked for editor pose edits.");
	if (selected.empty())
	{
		TextSecondary("Click a graph key or box select to inspect. Ctrl adds to selection.");
		return;
	}
	ImGui::Text("%u selected key(s) | edits apply as an offset to all selected keys",
				(unsigned)selected.size());
	auto first = keys.find(selected.front());
	double time = first->first;
	const double ipt = TickInterval();
	int tick = 0;
	const bool haveTick = GetDemoTickFromClientTime(g_MirvTime.GetTime(), time + path.GetOffset(), tick);
	double newTime = time;
	ImGui::SeparatorText("Timing");
	ImGui::BeginDisabled(g_LockKeyTimes);
	bool changed = ImGui::InputDouble("Arrival (path seconds)", &newTime, 0, 0, "%.6f",
									  ImGuiInputTextFlags_EnterReturnsTrue);
	if (haveTick &&
		ImGui::InputInt("Arrival (demo tick)", &tick, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue))
	{
		int oldTick = 0;
		GetDemoTickFromClientTime(g_MirvTime.GetTime(), time + path.GetOffset(), oldTick);
		newTime = time + (tick - (double)oldTick) * ipt;
		changed = true;
	}
	ImGui::EndDisabled();
	if (changed && std::isfinite(newTime))
	{
		std::vector<double> arrivals;
		for (const auto &key : keys) arrivals.push_back(key.first + (key.second.Selected ? newTime - time : 0));
		if (path.Retime(arrivals))
		{
			keys = path.CaptureState().Keys;
			first = keys.find(newTime);
			time = newTime;
		}
		else
			g_DocumentStatus = "Arrival conflicts with another key or hold release; edit rejected.";
	}
	const char *labels[] = {"X (units)", "Y (units)", "Z (units)", "FOV (degrees)",
							"Pitch (degrees)", "Yaw (degrees)", "Roll (degrees)"};
	ImGui::SeparatorText("Pose");
	auto drawPoseChannel = [&](int ch)
	{
		ImGui::PushID(ch);
		ImGui::BeginDisabled(g_CurveLocked[ch]);
		double value = CamPath::GetChannelValue(first->second, (CamPath::Channel)ch), newValue = value;
		if (ImGui::InputDouble(labels[ch], &newValue, 0, 0, "%.6f", ImGuiInputTextFlags_EnterReturnsTrue) &&
			std::isfinite(newValue))
		{
			for (auto &key : keys)
				if (key.second.Selected)
					CamPath::SetChannelValue(key.second, (CamPath::Channel)ch,
						CamPath::GetChannelValue(key.second, (CamPath::Channel)ch) + newValue - value);
			if (!path.ReplaceKeys(keys))
				g_DocumentStatus = "Pose edit conflicts with a neighbouring hold.";
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	};
	if (ImGui::BeginTable("##key_pose_values", 2, ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		TextSecondary("Position");
		for (int ch = 0; ch < 3; ++ch) drawPoseChannel(ch);
		ImGui::TableSetColumnIndex(1);
		TextSecondary("Lens and orientation");
		for (int ch = 3; ch < 7; ++ch) drawPoseChannel(ch);
		ImGui::EndTable();
	}

	ImGui::SeparatorText("Hold");
	ImGui::BeginDisabled(g_LockKeyTimes);
	double duration = first->second.HoldDuration;
	bool setHold =
		ImGui::InputDouble("Hold (seconds)", &duration, 0, 0, "%.6f", ImGuiInputTextFlags_EnterReturnsTrue);
	if (ImGui::Button("Capture hold release"))
	{
		duration = g_MirvTime.GetTime() - path.GetOffset() - time;
		setHold = true;
	}
	ImGui::SameLine();
	if (ImGui::Button("Clear hold"))
	{
		duration = 0;
		setHold = true;
	}
	if (setHold)
	{
		for (auto &key : keys)
			if (key.second.Selected)
				key.second.HoldDuration = duration;
		if (!path.ReplaceKeys(keys))
			g_DocumentStatus = "Hold must end after arrival and before the next different pose.";
	}
	ImGui::EndDisabled();
	if (ImGui::Button("Reset selected tangents to Auto"))
		for (int ch = 0; ch < 7; ++ch)
			if (!g_CurveLocked[ch] && g_CurveShow[ch] &&
				(g_CurveFocusChannel < 0 || g_CurveFocusChannel == ch))
			{
				path.SetTangentMode((CamPath::Channel)ch, true, true, CamPath::TM_AUTO);
				path.SetTangentWeight((CamPath::Channel)ch, true, true, 1, 1);
			}
	DrawOverlayHint("Drag graph keys to edit selected channels. Shift constrains the axis; Alt snaps time to ticks. On handles, Shift moves selected handles, Ctrl changes length only, and Alt breaks alignment. Esc cancels an edit.");
}
static void DrawSpeedProfile(CamPath &path)
{
	auto &document = g_Hook_VClient_RenderView.m_CamPaths;
	const auto owner = document.GetId(document.GetActive());
	if (g_SpeedDrag.Index >= 0 &&
		(g_SpeedDrag.PathId != owner || g_SpeedDrag.Revision != path.GetRevision() || g_LockKeyTimes ||
		 g_CancelGesture || IsMouseLook()))
	{
		ResetSpeedDrag();
		// An external edit must not be undone by Escape using the old drag snapshot.
		g_GestureStart.reset();
	}
	ImGui::BeginDisabled(g_LockKeyTimes);
	if (ImGui::Button("Constant speed"))
	{
		ResetSpeedDrag();
		if (!path.ApplySpeedProfile({}, path.GetDuration()))
			g_DocumentStatus = "This path cannot be retimed; existing data retained.";
	}
	ImGui::SameLine();
	if (ImGui::Button("Ease start / end"))
	{
		ResetSpeedDrag();
		if (!path.ApplySpeedProfile({{0, 0}, {0.25, 1}, {0.75, 1}, {1, 0}}, path.GetDuration()))
			g_DocumentStatus = "This path cannot be retimed; existing data retained.";
	}
	auto profile = path.GetSpeedProfile();
	if (profile.empty())
		profile = {{0, 1}, {1, 1}};
	const ImVec2 origin = ImGui::GetCursorScreenPos(),
				 size((std::max)(32.0f, ImGui::GetContentRegionAvail().x), 110);
	ImGui::InvisibleButton("##speed_profile", size);
	auto *draw = ImGui::GetWindowDrawList();
	auto &io = ImGui::GetIO();
	float maximum = 1;
	for (const auto &key : profile)
		maximum = (std::max)(maximum, (float)key.Speed * 1.15f);
	if (g_SpeedDrag.Index >= 0)
		maximum = g_SpeedDrag.Maximum;
	auto point = [&](const CamPath::SpeedKey &key)
	{
		return ImVec2(origin.x + 8 + (size.x - 16) * (float)key.Time,
					  origin.y + size.y - 8 - (size.y - 16) * (float)key.Speed / maximum);
	};
	draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
	draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(18, 22, 26, 255));
	const auto keyProgress = path.GetSpeedKeyProgress();
	size_t keyIndex = 0;
	float lastLabelRight = -FLT_MAX;
	int lastPixel = -1;
	for (auto key = path.GetBegin(); key != path.GetEnd(); ++key, ++keyIndex)
	{
		const float x = point({keyProgress[keyIndex], 0}).x;
		if ((int)x != lastPixel || key.GetValue().Selected)
			draw->AddLine(ImVec2(x, origin.y + 2), ImVec2(x, origin.y + size.y - 2),
						  key.GetValue().Selected ? IM_COL32(255, 210, 90, 180)
												  : IM_COL32(160, 180, 200, 100));
		lastPixel = (int)x;
		const auto label = std::to_string(keyIndex);
		const float width = ImGui::CalcTextSize(label.c_str()).x;
		const float left = std::clamp(x - width * .5f, origin.x + 2,
									  (std::max)(origin.x + 2, origin.x + size.x - width - 2));
		if (left > lastLabelRight + 4)
		{
			draw->AddText(ImVec2(left, origin.y + 2), IM_COL32(210, 220, 235, 255), label.c_str());
			lastLabelRight = left + width;
		}
		if (ImGui::IsItemHovered() && std::abs(io.MousePos.x - x) < 5)
		{
			int tick = 0;
			if (GetDemoTickFromClientTime(g_MirvTime.GetTime(), key.GetTime() + path.GetOffset(), tick))
				ImGui::SetTooltip("Key %u | tick %d | path %.3f s | moving time %.2f%%", (unsigned)keyIndex,
								  tick, key.GetTime(), keyProgress[keyIndex] * 100);
			else
				ImGui::SetTooltip("Key %u | path %.3f s | moving time %.2f%%", (unsigned)keyIndex,
								  key.GetTime(), keyProgress[keyIndex] * 100);
		}
	}
	ImVec2 last = point({0, path.GetProfileSpeed(0)});
	for (int i = 1; i <= 128; ++i)
	{
		ImVec2 next = point({i / 128.0, path.GetProfileSpeed(i / 128.0)});
		draw->AddLine(last, next, IM_COL32(90, 210, 240, 255), 2);
		last = next;
	}
	bool hitPoint = false;
	for (size_t i = 0; i < profile.size(); ++i)
	{
		const auto position = point(profile[i]);
		draw->AddCircleFilled(position, 5, IM_COL32(255, 210, 90, 255));
		if (ImGui::IsItemHovered() && std::abs(io.MousePos.x - position.x) < 8 &&
			std::abs(io.MousePos.y - position.y) < 8)
		{
			hitPoint = true;
			if (ImGui::IsMouseClicked(0) && !g_LockKeyTimes)
			{
				EnsureEditGesture();
				g_SpeedDrag.Index = (int)i;
				g_SpeedDrag.PathId = owner;
				g_SpeedDrag.Revision = path.GetRevision();
				g_SpeedDrag.Keys = profile;
				g_SpeedDrag.Duration = path.GetDuration();
				g_SpeedDrag.Maximum = maximum;
			}
			if (ImGui::IsMouseClicked(1) && !g_LockKeyTimes && i > 0 && i + 1 < profile.size())
			{
				ResetSpeedDrag();
				profile.erase(profile.begin() + i);
				if (!path.ApplySpeedProfile(profile, path.GetDuration()))
					g_DocumentStatus = "Speed edit rejected; existing data retained.";
				break;
			}
		}
	}
	draw->PopClipRect();
	if (g_SpeedDrag.Index >= 0 && ImGui::IsMouseDragging(0) && !g_LockKeyTimes && !g_CancelGesture)
	{
		auto candidate = g_SpeedDrag.Keys;
		auto &key = candidate[g_SpeedDrag.Index];
		const float mouseY = std::clamp(io.MousePos.y, origin.y + 8, origin.y + size.y - 8);
		key.Speed = std::clamp(double(origin.y + size.y - 8 - mouseY) / (size.y - 16) * g_SpeedDrag.Maximum,
							   0.0, 100.0);
		const size_t index = (size_t)g_SpeedDrag.Index;
		if (index > 0 && index + 1 < candidate.size())
		{
			const double margin =
				(std::min)(0.001, (candidate[index + 1].Time - candidate[index - 1].Time) * 0.25);
			key.Time = std::clamp(double(io.MousePos.x - origin.x - 8) / (size.x - 16),
								  candidate[index - 1].Time + margin, candidate[index + 1].Time - margin);
		}
		if (candidate != path.GetSpeedProfile())
		{
			if (!path.ApplySpeedProfile(candidate, g_SpeedDrag.Duration))
				g_DocumentStatus = "Speed profile needs nonzero area and a retimable path.";
			g_SpeedDrag.Revision = path.GetRevision();
		}
	}
	if (!ImGui::IsMouseDown(0))
		ResetSpeedDrag();
	if (!hitPoint && !g_LockKeyTimes && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0) &&
		profile.size() < 128)
	{
		const float y = std::clamp(io.MousePos.y, origin.y + 8, origin.y + size.y - 8);
		CamPath::SpeedKey key{
			std::clamp(double(io.MousePos.x - origin.x - 8) / (size.x - 16), 0.001, 0.999),
			std::clamp(double(origin.y + size.y - 8 - y) / (size.y - 16) * maximum, 0.0, 100.0)};
		auto at = std::lower_bound(profile.begin(), profile.end(), key.Time,
								   [](const CamPath::SpeedKey &a, double t) { return a.Time < t; });
		if (at != profile.end() && std::abs(at->Time - key.Time) > 0.001 &&
			(at == profile.begin() || key.Time - std::prev(at)->Time > 0.001))
		{
			profile.insert(at, key);
			if (!path.ApplySpeedProfile(profile, path.GetDuration()))
				g_DocumentStatus = "Speed edit rejected; existing data retained.";
		}
	}
	ImGui::EndDisabled();
	TextSecondary("Drag points to shape the path's relative travel speed.");
	DrawOverlayHint("Double-click to add a point; right-click an interior point to remove it. X is moving time (0-100%), Y is relative speed. Vertical lines mark camera keys; hover for their index/tick. Retiming moves arrivals and hold releases while retaining hold durations. Camera keys do not restart this ramp.");
	if (g_LockKeyTimes)
		TextSecondary("Unlock key times to edit the speed profile or retime this path.");
}
static bool DrawModifierEnvelope(CamPath::NoiseModifier &modifier, std::uint64_t sharedId = 0)
{
	if (!ImGui::TreeNode("Strength envelope"))
		return false;
	static int dragged = -1, ownerModifier = -1;
	static unsigned long long owner = 0;
 static bool ownerShared = false;
	const auto pathId = sharedId ? sharedId :
		g_Hook_VClient_RenderView.m_CamPaths.GetId(g_Hook_VClient_RenderView.m_CamPaths.GetActive());
 const bool canceled = sharedId ? ImGui::IsKeyPressed(ImGuiKey_Escape) : g_CancelGesture;
	if (ownerShared != bool(sharedId) || owner != pathId || canceled ||
  (!sharedId && (!g_GestureStart || ownerModifier != g_ModifierSelection)))
		dragged = -1;
	auto keys = modifier.Envelope;
	if (keys.empty())
		keys = {{0, 1}, {1, 1}};
	bool changed = false, reset = false;
	if (ImGui::Button("Reset envelope"))
	{
		modifier.Envelope.clear();
		keys = {{0, 1}, {1, 1}};
		dragged = -1;
		changed = true;
		reset = true;
	}
	const auto origin = ImGui::GetCursorScreenPos();
	const ImVec2 size((std::max)(32.0f, ImGui::GetContentRegionAvail().x), 90);
	ImGui::InvisibleButton("##modifier_envelope", size);
	auto &io = ImGui::GetIO();
	auto *draw = ImGui::GetWindowDrawList();
	auto point = [&](const CamPath::ModifierKey &key)
	{
		return ImVec2(origin.x + 8 + (size.x - 16) * (float)key.Time,
					  origin.y + size.y - 8 - (size.y - 16) * (float)key.Value);
	};
	draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
	draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(18, 22, 26, 255));
	for (size_t i = 1; i < keys.size(); ++i)
	{
		const auto a = point(keys[i - 1]), b = point(keys[i]);
		ImVec2 last = a;
		for (int sample = 1; sample <= 32; ++sample)
		{
			const double u = sample / 32.0, weight = u * u * u * (10 + u * (-15 + 6 * u));
			const ImVec2 next(a.x + (b.x - a.x) * (float)u, a.y + (b.y - a.y) * (float)weight);
			draw->AddLine(last, next, IM_COL32(160, 120, 240, 255), 2);
			last = next;
		}
	}
	bool hit = false;
	for (size_t i = 0; i < keys.size(); ++i)
	{
		const auto p = point(keys[i]);
		draw->AddCircleFilled(p, 4, IM_COL32(255, 210, 90, 255));
		if (ImGui::IsItemHovered() && std::abs(io.MousePos.x - p.x) < 8 && std::abs(io.MousePos.y - p.y) < 8)
		{
			hit = true;
			if (ImGui::IsMouseClicked(0))
			{
				if (!sharedId) EnsureEditGesture();
				dragged = (int)i;
				owner = pathId;
    ownerShared = bool(sharedId);
				ownerModifier = g_ModifierSelection;
			}
			if (ImGui::IsMouseClicked(1) && i && i + 1 < keys.size())
			{
				keys.erase(keys.begin() + i);
				changed = true;
				dragged = -1;
				break;
			}
		}
	}
	draw->PopClipRect();
	if (dragged >= 0 && ImGui::IsMouseDragging(0) && !canceled && (size_t)dragged < keys.size())
	{
		auto &key = keys[dragged];
		key.Value = std::clamp(double(origin.y + size.y - 8 - io.MousePos.y) / (size.y - 16), 0.0, 1.0);
		if (dragged && (size_t)dragged + 1 < keys.size())
		{
			const double margin = (std::min)(.001, (keys[dragged + 1].Time - keys[dragged - 1].Time) * .25);
			key.Time = std::clamp(double(io.MousePos.x - origin.x - 8) / (size.x - 16),
								  keys[dragged - 1].Time + margin, keys[dragged + 1].Time - margin);
		}
		changed = true;
	}
	if (!hit && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0) && keys.size() < 128)
	{
		CamPath::ModifierKey key{
			std::clamp(double(io.MousePos.x - origin.x - 8) / (size.x - 16), .001, .999),
			std::clamp(double(origin.y + size.y - 8 - io.MousePos.y) / (size.y - 16), 0.0, 1.0)};
		auto at = std::lower_bound(keys.begin(), keys.end(), key.Time,
								   [](const CamPath::ModifierKey &a, double t) { return a.Time < t; });
		if (at != keys.end() && at->Time - key.Time > .001 &&
			(at == keys.begin() || key.Time - std::prev(at)->Time > .001))
		{
			keys.insert(at, key);
			changed = true;
		}
	}
	if (!ImGui::IsMouseDown(0))
		dragged = -1;
	if (changed && !reset)
		modifier.Envelope = keys;
	TextSecondary(
		"X: normalized range time | Y: strength. Drag, double-click to add, right-click to remove.");
	ImGui::TreePop();
	return changed;
}

// UI selection only: authored values continue through CamPath::SetModifiers validation/history.
struct ModifierFieldSelection
{
	unsigned long long PathId = 0, Revision = 0;
	int Index = -1, Type = -1, Edited = -1;
	bool Selected[23] = {}, Dragging = false;
	float StartY = 0;
	ImGuiID Input = 0;
};
static ModifierFieldSelection g_ModifierFields;
static double &ModifierValue(CamPath::Modifier &modifier, int index)
{
	double *fields[] = {&modifier.Strength,		&modifier.FadeIn,		&modifier.FadeOut,
						&modifier.Frequency,	&modifier.Roughness,	&modifier.Phase,
						&modifier.Window,		&modifier.Damping,		&modifier.Amplitude[0],
						&modifier.Amplitude[1], &modifier.Amplitude[2], &modifier.Amplitude[3],
						&modifier.Amplitude[4], &modifier.Amplitude[5], &modifier.Amplitude[6], &modifier.Power,
		&modifier.Lower, &modifier.Upper, &modifier.Softness, &modifier.Rate, &modifier.Scale, &modifier.Offset, &modifier.Pivot};
	return *fields[index];
}
static ImU32 ModifierColor(size_t index, bool enabled = true)
{
	const ImU32 colors[] = {IM_COL32(150, 130, 240, 255), IM_COL32(80, 190, 220, 255),
							IM_COL32(220, 155, 80, 255),  IM_COL32(100, 195, 130, 255),
							IM_COL32(220, 120, 170, 255), IM_COL32(180, 190, 90, 255)};
	return enabled ? colors[index % 6] : IM_COL32(135, 135, 135, 255);
}
static bool ModifierField(int index, const char *label, double *value)
{
	auto &selection = g_ModifierFields;
	auto &io = ImGui::GetIO();
	const ImVec2 rectMin = ImGui::GetCursorScreenPos();
	const ImVec2 rectMax(rectMin.x + ImGui::CalcItemWidth(), rectMin.y + ImGui::GetFrameHeight());
	if (io.KeyShift && ImGui::IsMouseClicked(0) && ImGui::IsMouseHoveringRect(rectMin, rectMax))
	{
		std::fill(std::begin(selection.Selected), std::end(selection.Selected), false);
		selection.Dragging = true;
		selection.StartY = io.MousePos.y + ImGui::GetScrollY();
		ImGui::ClearActiveID();
	}
	if (!io.KeyShift || !ImGui::IsMouseDown(0))
		selection.Dragging = false;
	if (selection.Dragging)
	{
		const float end = io.MousePos.y + ImGui::GetScrollY();
		const float top = (std::min)(selection.StartY, end), bottom = (std::max)(selection.StartY, end);
		selection.Selected[index] =
			rectMin.y + ImGui::GetScrollY() <= bottom && rectMax.y + ImGui::GetScrollY() >= top;
	}
	ImGui::BeginDisabled(selection.Dragging);
	// Commit on Enter, so typing an intermediate value never rebuilds a modifier stack.
	const bool changed = ImGui::InputDouble(label, value, 0, 0, "%.4f", ImGuiInputTextFlags_EnterReturnsTrue);
	if (ImGui::IsItemActivated() && !selection.Selected[index])
	{
		std::fill(std::begin(selection.Selected), std::end(selection.Selected), false);
		selection.Selected[index] = true;
	}
	if (ImGui::IsItemActive())
		selection.Input = ImGui::GetActiveID();
	ImGui::EndDisabled();
	if (selection.Selected[index])
		ImGui::GetWindowDrawList()->AddRect(rectMin, rectMax, IM_COL32(255, 225, 90, 255), 2, 0, 2);
	if (changed)
		selection.Edited = index;
	return changed;
}
static void ApplyModifierFields(CamPath::Modifier &modifier)
{
	const auto &selection = g_ModifierFields;
	if (selection.Edited < 0 || !selection.Selected[selection.Edited])
		return;
	const double value = ModifierValue(modifier, selection.Edited);
	for (int index = 0; index < 23; ++index)
		if (selection.Selected[index])
			ModifierValue(modifier, index) = value;
}
static void DrawModifierControls(CamPath &path)
{
	if (!ImGui::IsMouseDown(0) || !ImGui::GetIO().KeyShift)
		g_ModifierFields.Dragging = false;
	if (!ImGui::CollapsingHeader("Range modifiers"))
		return;
	ImGui::BeginChild("Modifier controls", ImVec2(0, 300), true);
	if (ImGui::Button(g_ModifierRangeTool ? "Finish range tool" : "Draw modifier range"))
		g_ModifierRangeTool = !g_ModifierRangeTool;
	ImGui::SameLine();
	if (ImGui::Button("Range from selected keys"))
	{
		bool first = true;
		for (auto it = path.GetBegin(); it != path.GetEnd(); ++it)
			if (it.GetValue().Selected)
			{
				if (first)
				{
					g_ModifierBegin = it.GetTime();
					first = false;
				}
				g_ModifierEnd = it.GetTime() + it.GetValue().HoldDuration;
			}
		if (g_ModifierEnd <= g_ModifierBegin && path.GetSize())
			g_ModifierEnd = path.GetUpperBound();
	}
	ImGui::InputDouble("Range begin (path s)", &g_ModifierBegin, 0, 0, "%.3f");
	ImGui::InputDouble("Range end (path s)", &g_ModifierEnd, 0, 0, "%.3f");
	int beginTick = 0, endTick = 0;
	if (GetDemoTickFromClientTime(g_MirvTime.GetTime(), g_ModifierBegin + path.GetOffset(), beginTick) &&
		GetDemoTickFromClientTime(g_MirvTime.GetTime(), g_ModifierEnd + path.GetOffset(), endTick))
	{
		const int oldBegin = beginTick, oldEnd = endTick;
		if (ImGui::InputInt("Range begin tick", &beginTick))
			g_ModifierBegin += (beginTick - double(oldBegin)) * TickInterval();
		if (ImGui::InputInt("Range end tick", &endTick))
			g_ModifierEnd += (endTick - double(oldEnd)) * TickInterval();
	}

	auto modifiers = path.GetModifiers();
	static int newType = 0;
	const char *types[] = {"Noise",          "Oscillation",        "Smooth / stabilize",
	                       "Spring",         "Expo timing",        "Bounce timing",
	                       "Elastic timing", "Value limits",       "Slew / rate limit",
	                       "Stepped",        "Repeat / ping-pong", "Value remap"};
	ImGui::Combo("New modifier type", &newType, types, (int)CamPath::ModifierType::Count);
	static int preset = 0;
	const char *presets[] = {"Handheld",
	                         "Impact shake",
	                         "Expo in",
	                         "Expo out",
	                         "Expo in-out",
	                         "Bounce out (Z)",
	                         "Elastic out (FOV)",
	                         "Stabilize angles",
	                         "FOV punch",
	                         "FOV soft bounds (35..110)",
	                         "Pitch soft bounds (-85..85)",
	                         "Pan rate (45 deg/s)",
	                         "Stepped camera (12 Hz)",
	                         "Loop position twice",
	                         "Ping-pong position",
	                         "Half roll",
	                         "Widen FOV (+10)"};
	const char *presetIds[] = {
	    "handheld",    "impact",      "expo-in",       "expo-out",      "expo-in-out",
	    "bounce-out",  "elastic-out", "stabilize",     "fov-punch",     "fov-safe",
	    "pitch-safe",  "slow-pan",    "stepped-12fps", "loop-position", "ping-pong-position",
	    "reduce-roll", "widen-fov"};
	ImGui::Combo("Modifier preset", &preset, presets, (int)(sizeof(presets) / sizeof(presets[0])));
	const bool presetHovered = ImGui::IsItemHovered();
	const char *controlDescriptions[] = {
	    "Softly bounds FOV without changing camera position or angles.",
	    "Softly bounds pitch; yaw and roll remain unchanged. This is not an Euler repair tool.",
	    "Limits yaw to 45 degrees/s in the full-strength region. Fades relax the cap; pitch and roll are "
		"untouched.",
	    "Samples the complete camera pose at 12 Hz. Recording FPS remains unchanged.",
	    "Repeats the selected position movement twice. Matching endpoint positions are needed to avoid a "
		"jump; angles/FOV are untouched.",
	    "Moves forward and backward once through the position curve. Angles and FOV keep their original "
		"timing.",
	    "Halves roll around zero, blending at the range edges. Pitch and yaw are unchanged.",
	    "Adds 10 degrees of FOV, blending at the range edges. Geometry is unchanged."};
	const char *effectDescriptions[] = {"Small irregular position and angle movement.",
										"Manually timed shake with a decaying envelope.",
										"Accelerates movement through the range.",
										"Decelerates movement through the range.",
										"Eases movement at both ends.",
										"Adds bounce timing to vertical movement.",
										"Adds elastic timing to FOV.",
										"Smooths authored angular movement.",
										"Adds an oscillating FOV accent."};
	const char *presetDescription =
		preset >= 9 ? controlDescriptions[preset - 9] : effectDescriptions[preset];
	ImGui::TextWrapped("%s", presetDescription);
	if (presetHovered || ImGui::IsItemHovered())
		ImGui::SetTooltip("%s", presetDescription);
	if (ImGui::Button("Add preset to range"))
	{
		CamPath::Modifier m;
		if (CamPath::MakeModifierPreset(presetIds[preset], g_ModifierBegin, g_ModifierEnd, m))
		{
			modifiers.push_back(m);
			if (path.SetModifiers(modifiers))
				g_ModifierSelection = (int)modifiers.size() - 1;
			else
			{
				modifiers = path.GetModifiers();
				g_DocumentStatus = "Preset rejected: modifier stack limit reached.";
			}
		}
		else
			g_DocumentStatus = "Choose a finite range with begin before end.";
	}
	DrawOverlayHint("Presets add editable settings to the stack; existing modifiers are retained.");
	const std::string addLabel =
		std::string("Add ") + CamPath::ModifierTypeName((CamPath::ModifierType)newType) + " to range";
	if (ImGui::Button(addLabel.c_str()))
	{
		CamPath::NoiseModifier m;
		m.Type = (CamPath::ModifierType)newType;
		m.Begin = g_ModifierBegin;
		m.End = g_ModifierEnd;
		m.FadeIn = m.FadeOut = (std::max)(0.0, (m.End - m.Begin) * 0.15);
		if (m.Type == CamPath::ModifierType::Limits)
			m.FadeIn = m.FadeOut = 0;
		for (int ch = 0; ch < 7; ++ch)
			if (g_CurveShow[ch] && (g_CurveFocusChannel < 0 || g_CurveFocusChannel == ch))
				m.Amplitude[ch] = newType >= 7 ? 1 : newType >= 2 ? .75 : ch < 3 ? 3 : 1;
		modifiers.push_back(m);
		if (path.SetModifiers(modifiers))
			g_ModifierSelection = (int)modifiers.size() - 1;
		else
		{
			modifiers = path.GetModifiers();
			g_DocumentStatus =
				"Choose a finite range with begin before end (maximum 64 modifiers, eight active filters).";
		}
	}
	if (!modifiers.empty())
	{
		g_ModifierSelection = std::clamp(g_ModifierSelection, 0, (int)modifiers.size() - 1);
		ImGui::TextUnformatted("Modifier stack: top is applied first, bottom last (indices start at 0).");
		if (ImGui::BeginTable("##path_range_modifier_editor", 2,
							  ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
		{
			ImGui::TableSetupColumn("Stack", ImGuiTableColumnFlags_WidthFixed, 112.0f);
			ImGui::TableSetupColumn("Selected modifier", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			TextSecondary("Stack order");
			if (ImGui::BeginListBox("##modifier_stack", ImVec2(-FLT_MIN, 142.0f)))
			{
				for (size_t i = 0; i < modifiers.size(); ++i)
				{
					const auto label = std::to_string(i + 1) + ": " + CamPath::ModifierTypeName(modifiers[i].Type) +
								   (modifiers[i].Enabled ? "" : " (off)");
					ImGui::PushID(static_cast<int>(i));
					ImGui::PushStyleColor(ImGuiCol_Text, ModifierColor(i, modifiers[i].Enabled));
					if (ImGui::Selectable(label.c_str(), static_cast<int>(i) == g_ModifierSelection))
						g_ModifierSelection = static_cast<int>(i);
					ImGui::PopStyleColor();
					if (ImGui::IsItemHovered())
						ImGui::SetTooltip("%zu: %s%s", i + 1, CamPath::ModifierTypeName(modifiers[i].Type),
										  modifiers[i].Enabled ? "" : " (disabled)");
					ImGui::PopID();
				}
				ImGui::EndListBox();
			}
			TextSecondary("%zu / 64", modifiers.size());
			ImGui::TableSetColumnIndex(1);
			ImGui::BeginChild("##path_range_modifier_inspector", ImVec2(0, 0), false);
			auto &m = modifiers[g_ModifierSelection];
		int type = (int)m.Type;
		bool changed = ImGui::Combo("Modifier type", &type, types, (int)CamPath::ModifierType::Count);
		if (changed)
		{
			m.Type = (CamPath::ModifierType)type;
			if (CamPath::IsTimingModifier(m.Type))
				m.Frequency = (std::min)(m.Frequency, 16.0);
			if (type >= 2)
			{
				m.CameraSpace = false;
				for (auto &amplitude : m.Amplitude)
					amplitude = std::clamp(std::abs(amplitude), 0.0, 1.0);
			}
		}
		changed |= ImGui::Checkbox("Enabled##noise", &m.Enabled);
		ImGui::SameLine();
		ImGui::BeginDisabled(type >= 2);
		changed |= ImGui::Checkbox("Camera-space position", &m.CameraSpace);
		ImGui::EndDisabled();
		const auto pathId =
			g_Hook_VClient_RenderView.m_CamPaths.GetId(g_Hook_VClient_RenderView.m_CamPaths.GetActive());
		if (g_ModifierFields.PathId != pathId || g_ModifierFields.Index != g_ModifierSelection ||
			g_ModifierFields.Type != type)
		{
			if (g_ModifierFields.Input && ImGui::GetActiveID() == g_ModifierFields.Input)
				ImGui::ClearActiveID();
			g_ModifierFields = {};
			g_ModifierFields.PathId = pathId;
			g_ModifierFields.Index = g_ModifierSelection;
			g_ModifierFields.Type = type;
		}
		if (g_ModifierFields.Revision != path.GetRevision() && g_ModifierFields.Input &&
			ImGui::GetActiveID() == g_ModifierFields.Input)
			ImGui::ClearActiveID();
		g_ModifierFields.Revision = path.GetRevision();
		g_ModifierFields.Edited = -1;
		if (g_ModifierFields.Dragging && ImGui::IsMouseDown(0))
		{
			const auto *window = ImGui::GetCurrentWindow();
			const float direction = ImGui::GetIO().MousePos.y < window->InnerRect.Min.y + 12   ? -1.f
									: ImGui::GetIO().MousePos.y > window->InnerRect.Max.y - 12 ? 1.f
																							   : 0.f;
			ImGui::SetScrollY(ImGui::GetScrollY() + direction * ImGui::GetIO().DeltaTime * 240);
		}
		TextSecondary(
			"Shift+drag across fields to select. Type into a selected field; Enter sets them all.");
		changed |= ModifierField(0, "Modifier strength", &m.Strength);
		changed |= ImGui::InputDouble("Begin##noise", &m.Begin, 0, 0, "%.4f");
		changed |= ImGui::InputDouble("End##noise", &m.End, 0, 0, "%.4f");
		changed |= ModifierField(1, "Fade in (s)", &m.FadeIn);
		changed |= ModifierField(2, "Fade out (s)", &m.FadeOut);
		if (type == 0 || type == 1 || type == 3 || type == 5 || type == 6 || type == 9 || type == 10)
			changed |= ModifierField(3,
			                         (type == 5 || type == 6 || type == 10) ? "Cycles across range"
			                         : type == 9                            ? "Sample rate (Hz)"
			                                                                : "Frequency (Hz)",
			                         &m.Frequency);
		if (CamPath::IsTimingModifier(m.Type))
		{
			int direction = (int)m.Direction;
			const char *directions[] = {"In", "Out", "In-out"};
			if (ImGui::Combo("Easing direction", &direction, directions, 3))
			{
				m.Direction = (CamPath::EaseDirection)direction;
				changed = true;
			}
			if (type == 4)
				changed |= ModifierField(15, "Expo power", &m.Power);
			if (type >= 5)
				changed |= ModifierField(7, "Easing damping", &m.Damping);
			TextSecondary("Timing modifiers warp progress once across the selected range.");
			DrawOverlayHint("They do not restart at camera keys. Channel strengths are 0..1. Equal X/Y/Z strengths keep the spatial path inside the range. Elastic overshoot extends endpoint displacement. Timing effects need changing values; use noise or FOV punch on a stationary pose.");
		}
		if (type == 7)
		{
			changed |= ModifierField(16, "Lower bound", &m.Lower);
			changed |= ModifierField(17, "Upper bound", &m.Upper);
			changed |= ModifierField(18, "Soft limit width", &m.Softness);
		}
		if (type == 8)
		{
			changed |= ModifierField(19, "Maximum change per second", &m.Rate);
			TextSecondary("Rate caps apply per channel, not to total angular speed.");
			DrawOverlayHint("The rate is measured in units/s or degrees/s per channel. Full strength with no fade enforces the cap; blending relaxes it.");
		}
		if (type == 10)
			changed |= ImGui::Checkbox("Ping-pong", &m.PingPong);
		if (type == 11)
		{
			changed |= ModifierField(20, "Value scale", &m.Scale);
			changed |= ModifierField(21, "Value offset", &m.Offset);
			changed |= ModifierField(22, "Value pivot", &m.Pivot);
		}
		if (type >= 7)
			TextSecondary("Channel strength and fades blend limits, rate caps and repeat behavior.");
			DrawOverlayHint("Use channel strengths to choose the affected values. Limits and rate caps are strict only at full strength, away from fades and range edges. Repeat needs matching endpoint poses for a seamless loop.");
		if (type == 0)
		{
			int octaves = (int)m.Octaves;
			if (ImGui::SliderInt("Noise octaves", &octaves, 1, 8))
			{
				m.Octaves = (unsigned)octaves;
				changed = true;
			}
			changed |= ModifierField(4, "Noise roughness", &m.Roughness);
		}
		if (type == 1)
			changed |= ModifierField(5, "Phase (cycles)", &m.Phase);
		if (type == 2)
			changed |= ModifierField(6, "Smoothing window (s)", &m.Window);
		if (type == 3)
			changed |= ModifierField(7, "Spring damping", &m.Damping);
		if (type == 0)
		{
			int seed = (int)m.Seed;
			if (ImGui::InputInt("Seed", &seed) && seed >= 0)
			{
				m.Seed = (unsigned)seed;
				changed = true;
			}
		}
		const char *names[] = {"X amplitude (units)", "Y amplitude (units)",   "Z amplitude (units)",
							   "FOV amplitude (deg)", "Pitch amplitude (deg)", "Yaw amplitude (deg)",
							   "Roll amplitude (deg)"};
		const char *filterNames[] = {"X strength",     "Y strength",   "Z strength",   "FOV strength",
									 "Pitch strength", "Yaw strength", "Roll strength"};
		for (int ch = 0; ch < 7; ++ch)
			changed |= ModifierField(8 + ch, type >= 2 ? filterNames[ch] : names[ch], &m.Amplitude[ch]);
		ApplyModifierFields(m);
		changed |= DrawModifierEnvelope(m);
		if (ImGui::Button("Remove modifier"))
		{
			modifiers.erase(modifiers.begin() + g_ModifierSelection);
			g_ModifierFields = {};
			changed = true;
		}
		else
		{
			ImGui::SameLine();
			if (ImGui::Button("Move up") && g_ModifierSelection > 0)
			{
				std::swap(modifiers[g_ModifierSelection], modifiers[g_ModifierSelection - 1]);
				--g_ModifierSelection;
				changed = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Move down") && g_ModifierSelection + 1 < (int)modifiers.size())
			{
				std::swap(modifiers[g_ModifierSelection], modifiers[g_ModifierSelection + 1]);
				++g_ModifierSelection;
				changed = true;
			}
		}
		if (changed && !path.SetModifiers(modifiers))
			g_DocumentStatus = "Modifier edit rejected: check range, fade lengths, frequency and amplitude.";
		g_ModifierFields.Revision = path.GetRevision();
			ImGui::EndChild();
			ImGui::EndTable();
		}
}
	TextSecondary("The shaded range controls where modifiers affect the path.");
	DrawOverlayHint("Modifiers affect only their shaded range, including holds when covered. Smooth/spring channel strengths use 0..1. The dim graph is the authored curve; the bright graph includes modifiers. Seeds give identical results when scrubbing or recording. Oscillation phase is in cycles; spring damping 1 is critical damping.");
	ImGui::EndChild();
}

static void DrawSpeedControls()
{
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	if (!path.CanEval() || path.GetSize() < 2)
		return;
	if (ImGui::CollapsingHeader("Travel speed / distance timing"))
	{
		static float speed[192];
		static unsigned long long lastRevision = ~0ull;
		if (lastRevision != path.GetGeometryRevision())
		{
			lastRevision = path.GetGeometryRevision();
			for (int i = 0; i < 192; ++i)
				speed[i] = (float)path.GetSpeed(path.GetLowerBound() + path.GetDuration() * i / 191);
		}
		ImGui::PlotLines("Speed (units/s)", speed, 192, 0, nullptr, 0, FLT_MAX, ImVec2(0, 70));
		DrawSpeedProfile(path);
		bool enabled = path.GetDistanceTiming();
		if (ImGui::Checkbox("Distance timing", &enabled))
			path.SetDistanceTiming(enabled);
		bool poseTiming = path.GetDistanceTimingPose();
		if (ImGui::Checkbox("Apply distance timing to angles / FOV too", &poseTiming))
			path.SetDistanceTimingPose(poseTiming);
		TextSecondary("Position only keeps angle / FOV easing on its own time axis.");
		static double duration = 10;
		ImGui::InputDouble("Total duration (seconds)", &duration, 0, 0, "%.3f");
		ImGui::BeginDisabled(g_LockKeyTimes);
		if (ImGui::Button("Retime by distance"))
			if (!path.RetimeByDistance(duration))
				g_DocumentStatus = "Retime requires Custom/Linear channels, nonzero travel and enough "
								   "duration for all holds.";
		ImGui::EndDisabled();
		TextSecondary("Retime by distance preserves the spatial curve and accounts for holds.");
		DrawOverlayHint("Travel time is distributed by distance while stationary intervals and hold durations are preserved. Reset Auto or changing the path geometry may require retiming again.");
	}
}
static void DrawInterpolationSettings(CamPath &path)
{
	auto settings = path.GetAutoTangentSettings();
	int interp = path.PositionInterpMethod_get() == CamPath::DI_CUSTOM
					 ? (settings.Method == AutoTangentMethod::MinimumJerk ? 5 : (int)settings.Method)
				 : path.PositionInterpMethod_get() == CamPath::DI_LINEAR ? 4
																		 : 3;
	const char *modes[] = {"Spline (smooth start / stop)",
						   "Catmull-Rom (through keys)",
						   "Shape-preserving (Monotone)",
						   "Classic cubic (four keys)",
						   "Linear",
						   "Minimum jerk (global quintic)"};
	static bool resetTangents = false;
	ImGui::Checkbox("Recalculate Auto when changing profile", &resetTangents);
	if (ImGui::Combo("Interpolation", &interp, modes, 6))
	{
		if (interp < 3 || interp == 5)
		{
			settings.Method = interp == 5 ? AutoTangentMethod::MinimumJerk : (AutoTangentMethod)interp;
			path.SetAutoTangentSettings(settings);
		}
		path.PositionInterpMethod_set(interp < 3 || interp == 5 ? CamPath::DI_CUSTOM
									  : interp == 3				? CamPath::DI_DEFAULT
																: CamPath::DI_LINEAR);
		path.FovInterpMethod_set(interp < 3 || interp == 5 ? CamPath::DI_CUSTOM
								 : interp == 3			   ? CamPath::DI_DEFAULT
														   : CamPath::DI_LINEAR);
		if (resetTangents)
		{
			auto keys = path.CaptureState().Keys;
			for (auto &key : keys)
			{
				key.second.TxModeIn = key.second.TxModeOut = key.second.TyModeIn = key.second.TyModeOut =
					key.second.TzModeIn = key.second.TzModeOut = key.second.TfovModeIn =
						key.second.TfovModeOut = CamPath::TM_AUTO;
				key.second.AccelerationMask &= 0x70;
				key.second.TxWIn = key.second.TxWOut = key.second.TyWIn = key.second.TyWOut =
					key.second.TzWIn = key.second.TzWOut = key.second.TfovWIn = key.second.TfovWOut = 1;
			}
			if (path.RotationInterpMethod_get() == CamPath::QI_CUSTOM)
				for (auto &key : keys)
				{
					key.second.TRxModeIn = key.second.TRxModeOut = key.second.TRyModeIn =
						key.second.TRyModeOut = key.second.TRzModeIn = key.second.TRzModeOut =
							CamPath::TM_AUTO;
					key.second.TRxWIn = key.second.TRxWOut = key.second.TRyWIn = key.second.TRyWOut =
						key.second.TRzWIn = key.second.TRzWOut = 1;
					key.second.AccelerationMask = 0;
				}
			path.ReplaceKeys(keys);
		}
	}
	TextSecondary("Position: %s | FOV: %s",
						CamPath::DoubleInterp_ToString(path.PositionInterpMethod_get()),
						CamPath::DoubleInterp_ToString(path.FovInterpMethod_get()));
	int rotation = path.RotationInterpMethod_get() == CamPath::QI_CUSTOM	? 0
				   : path.RotationInterpMethod_get() == CamPath::QI_SLINEAR ? 2
																			: 1;
	const char *rotations[] = {"Editable Euler (uses Auto profile)", "Classic quaternion spline",
							   "Quaternion linear"};
	if (ImGui::Combo("Rotation", &rotation, rotations, 3))
		path.RotationInterpMethod_set(rotation == 0	  ? CamPath::QI_CUSTOM
									  : rotation == 1 ? CamPath::QI_SCUBIC
													  : CamPath::QI_SLINEAR);
	TextSecondary("Effective rotation: %s",
						CamPath::QuaternionInterp_ToString(path.RotationInterpMethod_get()));
	if (path.HasKeyHolds())
		ImGui::TextWrapped("Holds require editable endpoint derivatives: Classic channels use Custom while "
						   "holds exist. Linear stays linear.");
	if ((path.PositionInterpMethod_get() != CamPath::DI_CUSTOM &&
		 path.PositionInterpMethod_get() != CamPath::DI_LINEAR) ||
		(path.FovInterpMethod_get() != CamPath::DI_CUSTOM &&
		 path.FovInterpMethod_get() != CamPath::DI_LINEAR))
		if (ImGui::Button("Edit Classic position / FOV tangents"))
			if (!path.MakeScalarCurvesEditable())
				g_DocumentStatus = "Classic scalar conversion requires an evaluable path.";
	size_t manual = 0, total = 0;
	for (auto it = path.GetBegin(); it != path.GetEnd(); ++it)
	{
		const auto v = it.GetValue();
		total += 7;
		manual += bool(v.TxModeIn || v.TxModeOut) + bool(v.TyModeIn || v.TyModeOut) +
				  bool(v.TzModeIn || v.TzModeOut) + bool(v.TfovModeIn || v.TfovModeOut) +
				  bool(v.TRyModeIn || v.TRyModeOut) + bool(v.TRzModeIn || v.TRzModeOut) +
				  bool(v.TRxModeIn || v.TRxModeOut);
	}
	ImGui::Text("Automatic channels: %u | Manual channels: %u", (unsigned)(total - manual), (unsigned)manual);
	DrawOverlayHint("Authored / baked tangents survive profile changes unless reset to Auto.");
	ImGui::BeginDisabled(!manual);
	if (ImGui::Button("Reset whole path to Auto"))
	{
		auto before = path.CaptureState().Keys;
		path.SelectAll();
		for (int ch = 0; ch < 7; ++ch)
		{
			path.SetTangentMode((CamPath::Channel)ch, true, true, CamPath::TM_AUTO);
			path.SetTangentWeight((CamPath::Channel)ch, true, true, 1, 1);
		}
		auto keys = path.CaptureState().Keys;
		for (auto &key : keys)
			key.second.Selected = before.find(key.first)->second.Selected;
		path.ReplaceKeys(keys);
	}
	ImGui::EndDisabled();
	float tension = (float)(settings.Tension * 100);
	if (ImGui::SliderFloat("Tension", &tension, 0, 100, "%.0f%%", ImGuiSliderFlags_AlwaysClamp))
	{
		settings.Tension = tension / 100;
		path.SetAutoTangentSettings(settings);
	}
	if (settings.Method == AutoTangentMethod::MinimumJerk)
		TextSecondary("Minimum jerk smooths velocity and acceleration across the channel.");
		DrawOverlayHint("Linked slope edits remain smooth; broken or weighted handles use editable cubic interpolation on that channel.");
}

static bool ObservePlayer(int entity, int user)
{
 if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo()) return false;
 char cmd[192];
 if (g_VEngineClient->IsHLTV()) {
  MirvSpectate_ReleaseView();
  std::snprintf(cmd, sizeof(cmd), "spec_autodirector 0; spec_mode 4; spec_player \"#%d\"", user);
 } else std::snprintf(cmd, sizeof(cmd), "mirv_pov %d", entity);
 Afx_ExecClientCmd(cmd);
 return true;
}

static void DrawObserving()
{
	if (!ImGui::BeginTabItem("Observing"))
		return;
	ImGui::TextUnformatted("Click a player to spectate. Bone selection and camera attachment remain available below.");
	if (ImGui::Button("Detach"))
		Afx_ExecClientCmd("mirv_cam attach clear");
	ImGui::SameLine();
	if (ImGui::Button("Capture relative framing"))
		Afx_ExecClientCmd("mirv_cam capture; mirv_input end");
	static int bone = -1, selectedEntity = -1, selectedUser = 0;
	static std::string traceStatus;
	char selectedName[64] = {};
	int currentUser = 0;
	if (selectedUser &&
		(!Mirv_Tf2_GetPlayerInfo(selectedEntity, selectedName, sizeof(selectedName), &currentUser) ||
		 currentUser != selectedUser))
	{
		selectedEntity = -1;
		selectedUser = 0;
		bone = -1;
	}
	if (ImGui::Button("Trace entity"))
	{
		int index = -1;
		if (!Mirv_Tf2_TraceEntity(g_Hook_VClient_RenderView.LastCameraOrigin,
								g_Hook_VClient_RenderView.LastCameraAngles, index))
			traceStatus = "TF2 tracing interface is unavailable.";
		else if (index < 0)
			traceStatus = "No entity under the camera crosshair (world geometry blocks the trace).";
		else
		{
			selectedEntity = index;
			selectedUser = 0;
			int user = 0;
			if (Mirv_Tf2_GetPlayerInfo(index, selectedName, sizeof(selectedName), &user))
				selectedUser = user;
			bone = -1;
			traceStatus = "Selected entity " + std::to_string(index) + ".";
		}
	}
	ImGui::SameLine();
	DrawOverlayHint("Aim the camera first; trace selects the entity at the center of the view.");
	if (!traceStatus.empty())
		ImGui::TextWrapped("%s", traceStatus.c_str());
	static float offset[3] = {0, 0, 0};
	static ImGuiTextFilter filter;
	filter.Draw("Filter players");
	if (ImGui::BeginTable("tf2_players", 1,
						  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
						  ImVec2(500, 220)))
	{
		ImGui::TableSetupColumn("Player");
		ImGui::TableHeadersRow();
		for (int i = 1; i <= Mirv_Tf2_GetMaxPlayers(); ++i)
		{
			char name[64];
			int user = 0;
			if (!Mirv_Tf2_GetPlayerInfo(i, name, sizeof(name), &user) || !filter.PassFilter(name))
				continue;
			ImGui::PushID(i);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			char label[100];
			sprintf_s(label, "%d: %s", i, name);
			if (ImGui::Selectable(label, selectedEntity == i))
			{
				if (selectedEntity != i || selectedUser != user)
					bone = -1;
				selectedEntity = i;
				selectedUser = user;
				traceStatus = ObservePlayer(i, user) ? "Spectating " + std::string(name) + "." : "Selected " + std::string(name) + ".";
			}
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (selectedEntity > 0)
	{
		ImGui::Separator();
		const bool stv = g_VEngineClient && g_VEngineClient->IsPlayingDemo() && g_VEngineClient->IsHLTV();
  if (!stv && g_VEngineClient && g_VEngineClient->IsPlayingDemo()) {
   int view = MirvPovSpectate_ThirdPerson() ? 1 : 0;
   const char *views[] = {"First person", "Third person"};
   if (ImGui::Combo("POV view", &view, views, 2)) Afx_ExecClientCmd(view ? "mirv_pov mode third" : "mirv_pov mode first");
   if (ImGui::Button("Return to recorded POV")) Afx_ExecClientCmd("mirv_pov off");
   ImGui::TextWrapped("%s", MirvPovSpectate_Status());
  }
		ImGui::Separator();
		ImGui::Text("Selected entity: %d", selectedEntity);
		ImGui::InputFloat3("Forward / left / up", offset);
		MirvTf2BoneName_t names[MIRV_TF2_MAX_BONES] = {};
		const int count = Mirv_Tf2_GetBoneNames(selectedEntity, names);
		if (bone >= count)
			bone = -1;
		char preview[100];
		if (bone < 0)
			sprintf_s(preview, "Entity origin");
		else
			sprintf_s(preview, "%d: %s", bone, names[bone].name);
		if (ImGui::BeginCombo("Bone", preview))
		{
			if (ImGui::Selectable("Entity origin", bone < 0))
				bone = -1;
			for (int i = 0; i < count; ++i)
			{
				char label[100];
				sprintf_s(label, "%d: %s", i, names[i].name[0] ? names[i].name : "(unnamed)");
				if (ImGui::Selectable(label, bone == i))
					bone = i;
			}
			ImGui::EndCombo();
		}
		if (!count)
			TextSecondary("No model bones available for this entity.");
		const char *attachModes[] = {"bone", "entity", "aligned", "world"};
		int attachMode = std::clamp(MirvCam_GetAttachMode(), 0, 3);
		if (ImGui::BeginCombo("Attach orientation", attachModes[attachMode]))
		{
			for (int i = 0; i < 4; ++i)
				if (ImGui::Selectable(attachModes[i], attachMode == i))
				{
					char command[80];
					std::snprintf(command, sizeof(command), "mirv_cam attachMode %s", attachModes[i]);
					Afx_ExecClientCmd(command);
				}
			ImGui::EndCombo();
		}
		DrawOverlayHint("World keeps the camera heading and offset direction. Mode applies on attachment.");
		if (ImGui::Button("Attach selected"))
		{
			char cmd[256];
			sprintf_s(cmd, "mirv_input end; mirv_cam attach %d %d %.6f %.6f %.6f", selectedEntity, bone,
					  offset[0], offset[1], offset[2]);
			Afx_ExecClientCmd(cmd);
		}
	}
	ImGui::EndTabItem();
}
void Initialize()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	auto &io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	g_FontDefault = io.Fonts->AddFontDefault();
	io.FontDefault = g_FontDefault;
	char windows[MAX_PATH];
	if (GetWindowsDirectoryA(windows, MAX_PATH))
	{
		auto load = [&](const char *file) -> ImFont * {
			std::string path = std::string(windows) + "/Fonts/" + file;
			std::error_code error;
			return std::filesystem::exists(path, error) ? io.Fonts->AddFontFromFileTTF(path.c_str(), 16)
														: nullptr;
		};
		g_FontMono = load("consola.ttf");
		g_FontSans = load("segoeui.ttf");
		g_FontSilly = load("comic.ttf");
	}
	ImGuiSettingsHandler ini;
	ini.TypeName = "HLAEOverlayPaths";
	ini.TypeHash = ImHashStr(ini.TypeName);
	ini.ReadOpenFn = OverlayPaths_ReadOpen;
	ini.ReadLineFn = OverlayPaths_ReadLine;
	ini.WriteAllFn = OverlayPaths_WriteAll;
	ImGui::AddSettingsHandler(&ini);
	if (io.IniFilename)
		ImGui::LoadIniSettingsFromDisk(io.IniFilename);
	RestoreRecordingOutputDirectory();
	g_RecordingPreferencesRestorePending = true;
	g_OverlayPreferenceStamp = OverlayPreferenceStamp();
	g_OverlayPreferencesReady = true;
	io.FontGlobalScale = g_UiScale;
	ImFont *choices[] = {g_FontDefault, g_FontMono, g_FontSans, g_FontSilly};
	io.FontDefault = choices[g_FontChoice] ? choices[g_FontChoice] : g_FontDefault;
	// Capture the initial project baseline during GUI startup, before user edits
	// can be mistaken for a clean project on the first Studio draw.
	MirvCam_ProjectDirty();
}
static inline double S1_ClientTime()
{
	return g_MirvTime.GetTime();
}
struct OverlayFloatingWindowSizing
{
	ImVec2 Position;
	ImVec2 InitialSize;
	ImVec2 MinSize;
	ImVec2 MaxSize;
};

static OverlayFloatingWindowSizing CalculateOverlayFloatingWindowSizing(
	const ImVec2 &workPos, const ImVec2 &workSize,
	const ImVec2 &preferredPosition, const ImVec2 &preferredSize,
	const ImVec2 &preferredMinSize, const ImVec2 &margin)
{
	const float width = (std::max)(1.0f, workSize.x);
	const float height = (std::max)(1.0f, workSize.y);
	const ImVec2 availableSize(
		(std::max)(1.0f, width - 2.0f * margin.x),
		(std::max)(1.0f, height - 2.0f * margin.y));
	const ImVec2 initialSize(
		(std::max)(1.0f, (std::min)(preferredSize.x, availableSize.x)),
		(std::max)(1.0f, (std::min)(preferredSize.y, availableSize.y)));
	const ImVec2 minSize(
		(std::min)(preferredMinSize.x, initialSize.x),
		(std::min)(preferredMinSize.y, initialSize.y));
	const ImVec2 position(
		std::clamp(preferredPosition.x, workPos.x, workPos.x + width - initialSize.x),
		std::clamp(preferredPosition.y, workPos.y, workPos.y + height - initialSize.y));
	const ImVec2 maxSize(
		(std::max)(1.0f, workPos.x + width - position.x),
		(std::max)(1.0f, workPos.y + height - position.y));
	return {position, initialSize, minSize, maxSize};
}

static void DrawCurveEditor()
{
	if (!g_ShowCurveEditor)
		return;
	const ImGuiViewport *graphViewport = ImGui::GetMainViewport();
	const auto graphSizing = CalculateOverlayFloatingWindowSizing(
		graphViewport->WorkPos, graphViewport->WorkSize,
		ImVec2((std::max)(20.0f, graphViewport->WorkPos.x + graphViewport->WorkSize.x - 1040.0f),
			   graphViewport->WorkPos.y + 50.0f),
		ImVec2(1000.0f, 650.0f), ImVec2(480.0f, 320.0f), ImVec2(20.0f, 40.0f));
	ImGui::SetNextWindowPos(graphSizing.Position, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(graphSizing.InitialSize, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSizeConstraints(graphSizing.MinSize, graphSizing.MaxSize);
	if (g_FocusGraph)
	{
		ImGui::SetNextWindowFocus();
		g_FocusGraph = false;
	}
	if (ImGui::Begin("Campath Graph", &g_ShowCurveEditor, ImGuiWindowFlags_NoFocusOnAppearing))
	{

		ImGui::SeparatorText("Campath Graph");
		// Keep the independently scrolling controls in a side rail. Use child
		// windows rather than a table so switching dock tabs cannot leave a stale
		// table scope around the graph's interactive child window.
		const float graphAvailWidth = ImGui::GetContentRegionAvail().x;
		const float graphMaxControlsWidth =
			(std::max)(140.0f, (std::min)(320.0f, graphAvailWidth - 100.0f));
		const float graphControlsWidth =
			std::clamp(g_OverlayPaths.graphSideRailWidth, 140.0f, graphMaxControlsWidth);
		if (ImGui::BeginChild("##campath_graph_view_controls", ImVec2(graphControlsWidth, 0), false,
							  ImGuiWindowFlags_AlwaysVerticalScrollbar))
		{
			ImGui::TextUnformatted("Graph view");
			ImGui::Separator();
			ImGui::Checkbox("Normalized", &g_CurveNormalize);
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Normalize each channel against its visible range. Disable to use the focused channel's value scale.");
			ImGui::SeparatorText("Channels");
			const char *channelLabels[] = {"X##show", "Y##show", "Z##show", "FOV##show",
											   "Pitch##show", "Yaw##show", "Roll##show"};
			for (int ch = 0; ch < 7; ++ch)
			{
				if (ch % 2 != 0)
					ImGui::SameLine();
				ImGui::Checkbox(channelLabels[ch], &g_CurveShow[ch]);
				if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
				{
					g_CurveFocusChannel = (g_CurveFocusChannel == ch ? -1 : ch);
					if (g_CurveFocusChannel == ch)
						g_CurveShow[ch] = true;
				}
				if (!g_CurveShow[ch] && g_CurveFocusChannel == ch)
					g_CurveFocusChannel = -1;
			}
			ImGui::TextWrapped("Right-click a channel to focus. Wheel zooms time; Ctrl+wheel zooms values; middle-drag pans.");
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Shift+drag handles moves selected channel handles. Ctrl changes length only; Alt breaks handle alignment. Esc cancels an edit.");
			if (ImGui::Button("Fit graph", ImVec2(-1, 0)))
			{
				g_CurveTimeZoom = 1.0;
				g_CurveTimeCenter = 0.5;
				g_CurveValueScale = 1.0f;
				g_CurveValueOffset = 0.0f;
			}
			if (ImGui::Button("Frame selected", ImVec2(-1, 0)))
			{
				auto &path = g_Hook_VClient_RenderView.m_CamPath;
				double a = 0, b = 0;
				bool found = false;
				for (auto key = path.GetBegin(); key != path.GetEnd(); ++key)
					if (key.GetValue().Selected)
					{
						if (!found)
						{
							a = key.GetTime();
							found = true;
						}
						b = key.GetTime() + key.GetValue().HoldDuration;
					}
				if (found && path.GetDuration() > 0)
				{
					const double span = (std::max)(path.GetDuration() * 0.02, b - a) * 1.3;
					g_CurveTimeZoom = std::clamp(path.GetDuration() / span, 1.0, 10000.0);
					g_CurveTimeCenter = ((a + b) * 0.5 - path.GetLowerBound()) / path.GetDuration();
					g_CurveValueScale = 1;
					g_CurveValueOffset = 0;
					g_FrameSelectedValues = true;
				}
			}
			if (ImGui::Button("Delete selected keys", ImVec2(-1, 0)))
				g_Hook_VClient_RenderView.m_CamPath.DeleteSelected();

			DrawOverlayHint("Time axis: demo tick / path seconds. Circles: Auto. Squares: Manual / baked.");
			ImGui::Separator();
			ImGui::TextWrapped("Keyframe properties are edited in HLAE Inspector > Path.");
		}
		ImGui::EndChild();

		// A draggable splitter preserves the adjustable side-rail layout without
		// keeping a table open around the graph canvas and its child window.
		ImGui::SameLine(0.0f, 4.0f);
		const float splitterHeight = ImGui::GetContentRegionAvail().y;
		ImGui::InvisibleButton("##campath_graph_splitter", ImVec2(4.0f, splitterHeight));
		const bool splitterHovered = ImGui::IsItemHovered();
		const bool splitterActive = ImGui::IsItemActive();
		if (splitterHovered || splitterActive)
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		const ImVec2 splitterMin = ImGui::GetItemRectMin();
		const ImVec2 splitterMax = ImGui::GetItemRectMax();
		const ImU32 splitterColor = ImGui::GetColorU32(
			splitterActive ? ImGuiCol_SeparatorActive
						  : splitterHovered ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator);
		ImGui::GetWindowDrawList()->AddRectFilled(
			ImVec2((splitterMin.x + splitterMax.x) * 0.5f - 1.0f, splitterMin.y),
			ImVec2((splitterMin.x + splitterMax.x) * 0.5f + 1.0f, splitterMax.y), splitterColor);
		if (splitterHovered)
			ImGui::SetTooltip("Drag to resize the graph view rail.");
		static bool graphSplitterWasActive = false;
		static bool graphSplitterChanged = false;
		if (splitterActive)
		{
			const float nextWidth = std::clamp(g_OverlayPaths.graphSideRailWidth + ImGui::GetIO().MouseDelta.x,
											   140.0f, graphMaxControlsWidth);
			graphSplitterChanged = graphSplitterChanged || std::abs(nextWidth - g_OverlayPaths.graphSideRailWidth) > 0.01f;
			g_OverlayPaths.graphSideRailWidth = nextWidth;
			graphSplitterWasActive = true;
		}
		else if (graphSplitterWasActive)
		{
			graphSplitterWasActive = false;
			if (graphSplitterChanged)
			{
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
			}
			graphSplitterChanged = false;
		}
		ImGui::SameLine(0.0f, 4.0f);

		SyncGraphSelection(g_Hook_VClient_RenderView.m_CamPath);
		// Keep cache fresh (standalone)
		if (!g_CurveCache.valid || g_CurveCache.times.size() != g_Hook_VClient_RenderView.m_CamPath.GetSize())
			CurveCache_Rebuild();

		if (!g_CurveCache.times.empty() && g_Hook_VClient_RenderView.m_CamPath.CanEval() &&
			g_Hook_VClient_RenderView.m_CamPath.GetDuration() > 0)
		{
			ImVec2 canvasSize((std::max)(80.0f, ImGui::GetContentRegionAvail().x),
							  (std::max)(180.0f, ImGui::GetContentRegionAvail().y -
													 2 * ImGui::GetFrameHeightWithSpacing()));
			ImGui::BeginChild("##campath_curve2", canvasSize, true,
							  ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar);
			ImDrawList *dl = ImGui::GetWindowDrawList();
			ImVec2 p0 = ImGui::GetCursorScreenPos();
			// Use the child's content area, not its outer size (which includes padding).
			canvasSize = ImGui::GetContentRegionAvail();
			ImVec2 p1 = ImVec2(p0.x + canvasSize.x, p0.y + canvasSize.y);
			auto &io = ImGui::GetIO();
			const float plotWidth = (std::max)(1.0f, canvasSize.x - 2 * g_CurvePadding);
			const float plotHeight = (std::max)(1.0f, canvasSize.y - 2 * g_CurvePadding);
			const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p0, p1);
			if (hovered && !ImGui::IsAnyItemActive() && io.MouseWheel != 0.0f)
			{
				ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, ImGui::GetID("##graph_navigation"));
				if (io.KeyCtrl)
				{
					const float y = (p1.y - g_CurvePadding - io.MousePos.y) / plotHeight - 0.5f;
					const float oldScale = g_CurveValueScale;
					g_CurveValueScale = std::clamp(oldScale * std::pow(1.2f, io.MouseWheel), 0.02f, 100.0f);
					g_CurveValueOffset += y * (1.0f / oldScale - 1.0f / g_CurveValueScale);
				}
				else
				{
					const double x = (io.MousePos.x - p0.x - g_CurvePadding) / plotWidth - 0.5;
					const double oldZoom = g_CurveTimeZoom;
					g_CurveTimeZoom = std::clamp(oldZoom * std::pow(1.2, io.MouseWheel), 1.0, 10000.0);
					g_CurveTimeCenter += x * (1.0 / oldZoom - 1.0 / g_CurveTimeZoom);
				}
			}
			static bool panning = false;
			if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
				panning = true;
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle))
				panning = false;
			if (panning)
			{
				g_CurveTimeCenter -= io.MouseDelta.x / (plotWidth * g_CurveTimeZoom);
				g_CurveValueOffset += io.MouseDelta.y / (plotHeight * g_CurveValueScale);
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
			}
			g_CurveTimeCenter =
				std::clamp(g_CurveTimeCenter, 0.5 / g_CurveTimeZoom, 1.0 - 0.5 / g_CurveTimeZoom);
			dl->PushClipRect(p0, p1, true);

			// Background + border
			dl->AddRectFilled(p0, p1, IM_COL32(18, 22, 26, 255));
			dl->AddRect(p0, p1, IM_COL32(60, 70, 80, 255));

			// Screen-space helpers
			auto toX = [&](double t)
			{
				double firstTime = (g_CurveKeyDrag || !g_TangentDrag.Handles.empty())
									   ? g_DragFirst
									   : g_CurveCache.times.front();
				double duration = ((g_CurveKeyDrag || !g_TangentDrag.Handles.empty())
									   ? g_DragLast
									   : g_Hook_VClient_RenderView.m_CamPath.GetUpperBound()) -
								  firstTime;
				double tMin = firstTime + duration * (g_CurveTimeCenter - 0.5 / g_CurveTimeZoom);
				double tMax = tMin + duration / g_CurveTimeZoom;
				double u = (t - tMin) / (tMax - tMin + 1e-12);
				return p0.x + (float)u * (canvasSize.x - 2 * g_CurvePadding) + g_CurvePadding;
			};
			auto fromX = [&](float px) -> double
			{
				double firstTime = (g_CurveKeyDrag || !g_TangentDrag.Handles.empty())
									   ? g_DragFirst
									   : g_CurveCache.times.front();
				double duration = ((g_CurveKeyDrag || !g_TangentDrag.Handles.empty())
									   ? g_DragLast
									   : g_Hook_VClient_RenderView.m_CamPath.GetUpperBound()) -
								  firstTime;
				double tMin = firstTime + duration * (g_CurveTimeCenter - 0.5 / g_CurveTimeZoom);
				double tMax = tMin + duration / g_CurveTimeZoom;
				double u = (px - (p0.x + g_CurvePadding)) / (canvasSize.x - 2 * g_CurvePadding);
				if (u < 0.0)
					u = 0.0;
				if (u > 1.0)
					u = 1.0;
				return tMin + u * (tMax - tMin + 1e-12);
			};

			static bool rangeDragging = false;
			static double rangeStart = 0;
			if (g_ModifierRangeTool && hovered && ImGui::IsMouseClicked(0))
			{
				rangeDragging = true;
				rangeStart = fromX(io.MousePos.x);
			}
			if (rangeDragging && !g_CancelGesture)
			{
				const double end = fromX(io.MousePos.x);
				g_ModifierBegin = (std::min)(rangeStart, end);
				g_ModifierEnd = (std::max)(rangeStart, end);
			}
			if (!ImGui::IsMouseDown(0) || g_CancelGesture)
				rangeDragging = false;
			if (g_ModifierRangeTool)
			{
				dl->AddRectFilled(ImVec2(toX(g_ModifierBegin), p0.y), ImVec2(toX(g_ModifierEnd), p1.y),
								  IM_COL32(120, 150, 220, 35));
			}
			// Keep the range strip bounded. Selecting a stack row reveals its group of lanes.
			const int laneCount = std::clamp((int)(canvasSize.y / 4 / 15), 1, 4);
			const size_t firstModifier = (std::max)(0, g_ModifierSelection) / laneCount * laneCount;
			const auto &graphModifiers = g_Hook_VClient_RenderView.m_CamPath.GetModifiers();
			const size_t lastModifier = (std::min)(graphModifiers.size(), firstModifier + laneCount);
			for (size_t i = firstModifier; i < lastModifier; ++i)
			{
				// Only copy fields used by the range handles; no per-frame envelope allocations.
				const auto &source = graphModifiers[i];
				const double begin = source.Begin, end = source.End, fadeIn = source.FadeIn,
							 fadeOut = source.FadeOut;
				const auto color = ModifierColor(i, source.Enabled);
				const float x0 = toX(begin), x1 = toX(end);
				const float y = p0.y + 4 + (float)(i - firstModifier) * 15;
				auto clipX = [&](double time) { return std::clamp(toX(time), p0.x, p1.x); };
				if (x1 < p0.x || x0 > p1.x)
					continue;
				dl->AddRectFilled(ImVec2(clipX(begin), y), ImVec2(clipX(end), y + 12),
								  (color & 0x00ffffff) | 0x70000000);
				dl->AddLine(ImVec2(clipX(begin), y + 12), ImVec2(clipX(begin + fadeIn), y),
							IM_COL32(230, 210, 255, 220), 1);
				dl->AddLine(ImVec2(clipX(end - fadeOut), y), ImVec2(clipX(end), y + 12),
							IM_COL32(230, 210, 255, 220), 1);
				if (!g_ModifierRangeTool && hovered && ImGui::IsMouseClicked(0) &&
					ImGui::IsMouseHoveringRect(ImVec2(clipX(begin), y), ImVec2(clipX(end), y + 12)))
					g_ModifierSelection = (int)i;
				if ((int)i == g_ModifierSelection)
					dl->AddRect(ImVec2((std::max)(p0.x, x0), y), ImVec2((std::min)(p1.x, x1), y + 12),
								IM_COL32(255, 225, 90, 255));
				const auto caption = std::to_string(i) + ": " + CamPath::ModifierTypeName(source.Type);
				dl->AddText(ImVec2((std::max)(p0.x + 3, x0 + 5), y - 1), color, caption.c_str());
				if (g_ModifierRangeTool)
					continue;
				const double handles[] = {begin, end, begin + fadeIn, end - fadeOut};
				for (int edge = 0; edge < 4; ++edge)
				{
					const float x = toX(handles[edge]);
					const auto edgeId = "##modifier_edge_" + std::to_string(i) + "_" + std::to_string(edge);
					ImGui::PushID((int)i);
					ImGui::PushID(edge);
					const bool active = ImGui::GetActiveID() == ImGui::GetID(edgeId.c_str());
					if (!active && (x < p0.x - 4 || x > p1.x + 4))
					{
						ImGui::PopID();
						ImGui::PopID();
						continue;
					}
					dl->AddLine(ImVec2(x, y), ImVec2(x, y + 12), IM_COL32(230, 210, 255, 255), 2);
					ImGui::SetCursorScreenPos(ImVec2(std::clamp(x, p0.x, p1.x) - 4, y));
					ImGui::InvisibleButton(edgeId.c_str(), ImVec2(8, 12));
					if (ImGui::IsItemActivated())
						EnsureEditGesture();
					if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0) && !g_CancelGesture)
					{
						auto modifiers = g_Hook_VClient_RenderView.m_CamPath.GetModifiers();
						auto &edit = modifiers[i];
						const double t = fromX(io.MousePos.x);
						if (edge == 0)
							edit.Begin = (std::min)(t, edit.End - 1e-5);
						if (edge == 1)
							edit.End = (std::max)(t, edit.Begin + 1e-5);
						if (edge == 2)
							edit.FadeIn = std::clamp(t - edit.Begin, 0.0, edit.End - edit.Begin);
						if (edge == 3)
							edit.FadeOut = std::clamp(edit.End - t, 0.0, edit.End - edit.Begin);
						edit.FadeIn = (std::min)(edit.FadeIn, edit.End - edit.Begin);
						edit.FadeOut = (std::min)(edit.FadeOut, edit.End - edit.Begin);
						g_Hook_VClient_RenderView.m_CamPath.SetModifiers(modifiers);
						g_ModifierSelection = (int)i;
					}
					ImGui::PopID();
					ImGui::PopID();
				}
			}
			// Grid
			for (int i = 0; i <= 10; ++i)
			{
				float x = p0.x + i * (canvasSize.x - 2 * g_CurvePadding) / 10.0f + g_CurvePadding;
				dl->AddLine(ImVec2(x, p0.y + g_CurvePadding), ImVec2(x, p1.y - g_CurvePadding),
							IM_COL32(40, 48, 56, 255));
			}
			for (int i = 0; i <= 6; ++i)
			{
				float y = p0.y + i * (canvasSize.y - 2 * g_CurvePadding) / 6.0f + g_CurvePadding;
				dl->AddLine(ImVec2(p0.x + g_CurvePadding, y), ImVec2(p1.x - g_CurvePadding, y),
							IM_COL32(40, 48, 56, 255));
			}

			// Which channels to draw this frame
			bool drawMask[7] = {false, false, false, false, false, false, false};
			for (int c = 0; c < 7; ++c)
				drawMask[c] = g_CurveShow[c];

			// Determine anchor channel for non-normalized mapping when multiple channels are shown.
			int firstVisible = -1;
			for (int c = 0; c < 7; ++c)
			{
				if (g_CurveShow[c])
				{
					firstVisible = c;
					break;
				}
			}
			int anchorCh = (g_CurveFocusChannel >= 0 ? g_CurveFocusChannel : firstVisible);
			if (anchorCh < 0)
				anchorCh = 0; // fallback if none visible

			// Per-channel colors
			auto chColor = [&](int ch) -> ImU32
			{
				switch (ch)
				{
				case 0:
					return IM_COL32(236, 86, 86, 255); // X
				case 1:
					return IM_COL32(93, 201, 103, 255); // Y
				case 2:
					return IM_COL32(65, 156, 255, 255); // Z
				case 3:
					return IM_COL32(255, 200, 80, 255); // FOV
				case 4:
					return IM_COL32(200, 120, 255, 255); // Pitch
				case 5:
					return IM_COL32(120, 200, 255, 255); // Yaw
				case 6:
					return IM_COL32(255, 120, 200, 255); // Roll
				default:
					return IM_COL32(255, 255, 255, 255);
				}
			};
			auto chHandleColor = [&](int ch) -> ImU32
			{ return ImGui::GetColorU32(ImGuiCol_PlotLinesHovered); };

			auto &curvePath = g_Hook_VClient_RenderView.m_CamPath;
			if (!curvePath.GetModifiers().empty())
				g_CurveRangeSamples.Update(curvePath, curvePath.GetLowerBound(), curvePath.GetUpperBound(),
										   256);
			double vCenter[7] = {0, 0, 0, 0, 0, 0, 0}, vHalf[7] = {1, 1, 1, 1, 1, 1, 1};
			for (int ch = 0; ch < 7; ++ch)
			{
				if (!drawMask[ch])
					continue;
				bool first = true;
				double vMin = 0.0, vMax = 0.0;
				double prev = 0.0;
				bool havePrev = false;
				for (size_t i = 0; i < g_CurveCache.values.size(); ++i)
				{
					const CamPathValue &v = g_CurveCache.values[i];
					double val;
					if (ch <= 3)
					{
						val = (ch == 0 ? v.X : ch == 1 ? v.Y : ch == 2 ? v.Z : v.Fov);
					}
					else
					{
						QEulerAngles e = v.GetEulerAngles();
						val = (ch == 4 ? e.Pitch : ch == 5 ? e.Yaw : e.Roll);
						if (havePrev && !v.HasEuler)
						{
							val = UnwrapAngleNear(val, prev);
						}
						prev = val;
						havePrev = true;
					}

					if (first)
					{
						vMin = vMax = val;
						first = false;
					}
					else
					{
						vMin = (std::min)(vMin, val);
						vMax = (std::max)(vMax, val);
					}
				}
				if (!curvePath.GetModifiers().empty())
					for (const auto &sample : g_CurveRangeSamples.Values)
					{
						const double value = CamPath::GetChannelValue(sample, (CamPath::Channel)ch);
						vMin = (std::min)(vMin, value);
						vMax = (std::max)(vMax, value);
					}
				if (first)
				{
					vMin = 0;
					vMax = 1;
				}
				if (vMax - vMin < 1e-6)
					vMax = vMin + 1.0;
				vCenter[ch] = 0.5 * (vMin + vMax);
				vHalf[ch] = 0.5 * (vMax - vMin);
			}

			if (g_FrameSelectedValues)
			{
				double lo = 1e300, hi = -1e300;
				for (const auto &v : g_CurveCache.values)
					if (v.Selected)
						for (int ch = 0; ch < 7; ++ch)
							if (drawMask[ch] && (g_CurveFocusChannel < 0 || g_CurveFocusChannel == ch))
							{
								const int axis = g_CurveNormalize ? ch : anchorCh;
								const double n =
									(CamPath::GetChannelValue(v, (CamPath::Channel)ch) - vCenter[axis]) /
									vHalf[axis];
								lo = (std::min)(lo, n);
								hi = (std::max)(hi, n);
							}
				if (lo <= hi)
				{
					g_CurveValueOffset = (float)((lo + hi) / 4);
					g_CurveValueScale = (float)std::clamp(1.6 / (std::max)(0.04, hi - lo), 0.02, 100.0);
				}
				g_FrameSelectedValues = false;
			}

			if (g_CurveKeyDrag || !g_TangentDrag.Handles.empty())
				for (int ch = 0; ch < 7; ++ch)
				{
					vCenter[ch] = g_DragCenters[ch];
					vHalf[ch] = g_DragHalves[ch];
				}

			// Map value -> screen Y for a specific channel
			auto toY_ch = [&](int ch, double v) -> float
			{
				if (g_CurveNormalize)
				{
					double norm = (v - vCenter[ch]) / (vHalf[ch] > 1e-12 ? vHalf[ch] : 1e-12); // [-1..1]
					// Leave values unclamped; the canvas clips curves instead of flattening them.
					double yNorm = ((norm * 0.5 - g_CurveValueOffset) * (double)g_CurveValueScale + 0.5);
					return p1.y - (float)yNorm * (canvasSize.y - 2.0f * g_CurvePadding) - g_CurvePadding;
				}
				else
				{
					// Fall back to single-channel mapping using anchor channel's scale/center.
					// Anchor = focused channel if any, else first visible.
					int ach = anchorCh;
					double norm = (v - vCenter[ach]) / (vHalf[ach] > 1e-12 ? vHalf[ach] : 1e-12);
					double yNorm = ((norm * 0.5 - g_CurveValueOffset) * (double)g_CurveValueScale + 0.5);
					return p1.y - (float)yNorm * (canvasSize.y - 2.0f * g_CurvePadding) - g_CurvePadding;
				}
			};

			const char *channelNames[] = {"X", "Y", "Z", "FOV", "Pitch", "Yaw", "Roll"};
			auto fromYValue = [&](int ch, float y)
			{
				const int axis = g_CurveNormalize ? ch : anchorCh;
				const double n =
					((p1.y - g_CurvePadding - y) / plotHeight - 0.5) / g_CurveValueScale + g_CurveValueOffset;
				return vCenter[axis] + 2 * n * vHalf[axis];
			};
			for (int line = 0; line <= 4; ++line)
			{
				const float x = p0.x + g_CurvePadding + plotWidth * line / 4;
				const double time = fromX(x);
				int tick = 0;
				char label[96];
				if (GetDemoTickFromClientTime(g_MirvTime.GetTime(),
											  time + g_Hook_VClient_RenderView.m_CamPath.GetOffset(), tick))
					snprintf(label, sizeof(label), "%d / %.2fs", tick, time);
				else
					snprintf(label, sizeof(label), "%.3fs", time);
				dl->AddText(ImVec2(x - 20, p1.y - 13), IM_COL32(190, 200, 210, 255), label);
				const float y = p1.y - g_CurvePadding - plotHeight * line / 4;
				snprintf(label, sizeof(label), "%.2f", fromYValue(anchorCh, y));
				dl->AddText(ImVec2(p0.x + 2, y), IM_COL32(190, 200, 210, 255), label);
			}
			if (hovered)
			{
				dl->AddLine(ImVec2(io.MousePos.x, p0.y), ImVec2(io.MousePos.x, p1.y),
							IM_COL32(180, 190, 200, 100));
				const double time = fromX(io.MousePos.x);
				ImGui::BeginTooltip();
				ImGui::Text("Path %.6f s | %s axis: %.6f %s", time, channelNames[anchorCh],
							fromYValue(anchorCh, io.MousePos.y), anchorCh < 3 ? "units" : "degrees");
				if (g_Hook_VClient_RenderView.m_CamPath.CanEval())
				{
					auto value = g_Hook_VClient_RenderView.m_CamPath.Eval(time);
					for (int ch = 0; ch < 7; ++ch)
						if (drawMask[ch])
							ImGui::Text("%s curve: %.6f", channelNames[ch],
										CamPath::GetChannelValue(value, (CamPath::Channel)ch));
				}
				ImGui::EndTooltip();
			}

			const bool sampleAll =
				curvePath.GetDistanceTiming() || !curvePath.GetModifiers().empty() ||
				curvePath.GetAutoTangentSettings().Method == AutoTangentMethod::MinimumJerk;
			bool sampled[7];
			for (int ch = 0; ch < 7; ++ch)
				sampled[ch] =
					sampleAll || (ch < 3	? curvePath.PositionInterpMethod_get() != CamPath::DI_CUSTOM
								  : ch == 3 ? curvePath.FovInterpMethod_get() != CamPath::DI_CUSTOM
											: curvePath.RotationInterpMethod_get() != CamPath::QI_CUSTOM);
			bool needSamples = false;
			for (int ch = 0; ch < 7; ++ch)
				needSamples |= drawMask[ch] && sampled[ch];
			if (needSamples)
			{
				g_CurveViewSamples.Update(curvePath, fromX(p0.x + g_CurvePadding),
										  fromX(p1.x - g_CurvePadding),
										  std::clamp((int)plotWidth, 256, 2048));
				for (int ch = 0; ch < 7; ++ch)
					if (drawMask[ch] && sampled[ch])
					{
						double previous = 0, previousBase = 0;
						ImVec2 last, lastBase;
						for (size_t i = 0; i < g_CurveViewSamples.Times.size(); ++i)
						{
							const auto &pose = g_CurveViewSamples.Values[i];
							double value = CamPath::GetChannelValue(pose, (CamPath::Channel)ch);
							if (i && ch >= 4 && !pose.HasEuler)
								value = UnwrapAngleNear(value, previous);
							const ImVec2 point(toX(g_CurveViewSamples.Times[i]), toY_ch(ch, value));
							if (i)
								dl->AddLine(last, point, chColor(ch), 2);
							last = point;
							previous = value;
							if (!g_CurveViewSamples.Base.empty())
							{
								const auto &base = g_CurveViewSamples.Base[i];
								double b = CamPath::GetChannelValue(base, (CamPath::Channel)ch);
								if (i && ch >= 4 && !base.HasEuler)
									b = UnwrapAngleNear(b, previousBase);
								const ImVec2 pointBase(point.x, toY_ch(ch, b));
								if (i)
									dl->AddLine(lastBase, pointBase, (chColor(ch) & 0x00ffffff) | 0x50000000,
												1);
								lastBase = pointBase;
								previousBase = b;
							}
						}
					}
			}

			// Draw segments
			// Keep per-channel running continuity for Euler channels so adjacent segments align
			// visually
			auto unwrapNear = UnwrapAngleNear;
			bool prevValid[7] = {false, false, false, false, false, false, false};
			double prevYEnd[7] = {0, 0, 0, 0, 0, 0, 0};
			for (size_t i = 0; i + 1 < g_CurveCache.times.size(); ++i)
			{
				double t0 = g_CurveCache.times[i] + g_CurveCache.values[i].HoldDuration;
				double t1 = g_CurveCache.times[i + 1];
				const CamPathValue &cv0 = g_CurveCache.values[i];
				const CamPathValue &cv1 = g_CurveCache.values[i + 1];
				double h = (t1 - t0);
				if (h <= 0 || toX(t1) < p0.x || toX(g_CurveCache.times[i]) > p1.x)
					continue;

				// Per-channel draw
				for (int ch = 0; ch < 7; ++ch)
				{
					if (!drawMask[ch])
						continue;

					double y0, y1;
					if (ch <= 3)
					{
						y0 = (ch == 0 ? cv0.X : ch == 1 ? cv0.Y : ch == 2 ? cv0.Z : cv0.Fov);
						y1 = (ch == 0 ? cv1.X : ch == 1 ? cv1.Y : ch == 2 ? cv1.Z : cv1.Fov);
					}
					else
					{
						QEulerAngles e0 = cv0.GetEulerAngles();
						QEulerAngles e1 = cv1.GetEulerAngles();
						double y0raw = (ch == 4 ? e0.Pitch : ch == 5 ? e0.Yaw : e0.Roll);
						double y1raw = (ch == 4 ? e1.Pitch : ch == 5 ? e1.Yaw : e1.Roll);
						// Ensure continuity across segments relative to previous segment end
						if (prevValid[ch] && !cv0.HasEuler)
						{
							y0 = unwrapNear(y0raw, prevYEnd[ch]);
						}
						else
						{
							y0 = y0raw;
						}
						y1 = cv1.HasEuler ? y1raw : unwrapNear(y1raw, y0);
					}

					// Which interpolation is active for this channel?
					bool isCustom =
						(ch == 3)
							? (g_Hook_VClient_RenderView.m_CamPath.FovInterpMethod_get() ==
							   CamPath::DI_CUSTOM)
							: (ch <= 2 ? (g_Hook_VClient_RenderView.m_CamPath.PositionInterpMethod_get() ==
										  CamPath::DI_CUSTOM)
									   : (g_Hook_VClient_RenderView.m_CamPath.RotationInterpMethod_get() ==
										  CamPath::QI_CUSTOM));

					const bool showHandles =
						isCustom && !g_CurveLocked[ch] && !g_ModifierRangeTool &&
						!(curvePath.GetDistanceTiming() && (ch < 3 || curvePath.GetDistanceTimingPose())) &&
						(g_CurveFocusChannel < 0 || g_CurveFocusChannel == ch);
					if (sampled[ch] && !showHandles)
						continue;
					double mOut = 0, mIn = 0, wOut = 1, wIn = 1;
					if (isCustom)
					{
						auto &path = g_Hook_VClient_RenderView.m_CamPath;
						path.GetTangent((CamPath::Channel)ch, i, true, mOut, wOut);
						path.GetTangent((CamPath::Channel)ch, i + 1, false, mIn, wIn);
					}

					Afx::Math::ResolveHermiteWeights(wOut, wIn);
					// Control points for channel ch
					ImVec2 P0(toX(t0), toY_ch(ch, y0));
					ImVec2 P3(toX(t1), toY_ch(ch, y1));
					ImVec2 P1(toX(t0 + wOut * (h / 3.0)), toY_ch(ch, y0 + wOut * (h / 3.0) * mOut));
					ImVec2 P2(toX(t1 - wIn * (h / 3.0)), toY_ch(ch, y1 - wIn * (h / 3.0) * mIn));

					// Curve
					ImU32 c = chColor(ch);
					if (!sampled[ch])
						dl->AddBezierCubic(P0, P1, P2, P3, c, 2.0f);
					if (cv0.HoldDuration > 0)
						dl->AddLine(ImVec2(toX(g_CurveCache.times[i]), P0.y), P0, c, 3);

					// Remember continuity for next segment (Euler channels)
					if (ch >= 4)
					{
						prevValid[ch] = true;
						prevYEnd[ch] = y1;
					}

					// Handles + hit: show handles on all visible by default, or only focused channel
					// if focus is set
					if (showHandles)
					{
						float r = 4.0f;
						dl->AddCircleFilled(P0, r, IM_COL32(220, 220, 220, 255));
						dl->AddCircleFilled(P3, r, IM_COL32(220, 220, 220, 255));
						dl->AddLine(P0, P1, IM_COL32(180, 128, 64, 200));
						dl->AddLine(P3, P2, IM_COL32(180, 128, 64, 200));
						dl->AddCircleFilled(P1, r,
											GraphChannelSelected(g_CurveCache.times[i], ch)
												? IM_COL32(255, 225, 90, 255)
												: chHandleColor(ch));
						dl->AddCircleFilled(P2, r,
											GraphChannelSelected(g_CurveCache.times[i + 1], ch)
												? IM_COL32(255, 225, 90, 255)
												: chHandleColor(ch));

						for (int side = 0; side < 2; ++side)
						{
							const bool outgoing = side == 0;
							const ImVec2 handle = outgoing ? P1 : P2;
							ImGui::SetCursorScreenPos(ImVec2(handle.x - 6, handle.y - 6));
							char id[48];
							snprintf(id, sizeof(id), outgoing ? "##h1b_%zu_ch%d" : "##h2b_%zu_ch%d", i, ch);
							ImGui::InvisibleButton(id, ImVec2(12, 12));
							if (ImGui::IsItemHovered())
								ImGui::SetTooltip("Drag: slope | Shift+drag: move selected channel handles "
												  "| Ctrl: length only | Alt: unlink");
							if (ImGui::IsItemActivated())
							{
								EnsureEditGesture();
								auto &drag = g_TangentDrag;
								drag = {};
								const size_t clicked = outgoing ? i : i + 1;
								drag.Outgoing = outgoing;
								drag.Group =
									io.KeyShift && GraphChannelSelected(g_CurveCache.times[clicked], ch);
								drag.MoveHandle = io.KeyShift;
								drag.LengthOnly = io.KeyCtrl;
								drag.Linked = !io.KeyAlt;
								drag.EditWeight = (drag.MoveHandle || drag.LengthOnly) &&
												  curvePath.GetAutoTangentSettings().Method !=
													  AutoTangentMethod::MinimumJerk;
								drag.Mouse = drag.LastMouse = io.MousePos;
								drag.SecondsPerPixel =
									curvePath.GetDuration() / (g_CurveTimeZoom * plotWidth);
								if (!drag.Group)
								{
									g_GraphChannels.clear();
									g_GraphChannels[g_CurveCache.times[clicked]] = 1u << ch;
									PublishGraphSelection(curvePath);
								}
								for (size_t index = 0; index < g_CurveCache.times.size(); ++index)
									for (int component = 0; component < 7; ++component)
									{
										const bool selected =
											drag.Group
												? GraphChannelSelected(g_CurveCache.times[index], component)
												: index == clicked && component == ch;
										const bool custom =
											component < 3
												? curvePath.PositionInterpMethod_get() == CamPath::DI_CUSTOM
											: component == 3
												? curvePath.FovInterpMethod_get() == CamPath::DI_CUSTOM
												: curvePath.RotationInterpMethod_get() == CamPath::QI_CUSTOM;
										if (!selected || !drawMask[component] || g_CurveLocked[component] ||
											!custom ||
											(g_CurveFocusChannel >= 0 && g_CurveFocusChannel != component) ||
											(curvePath.GetDistanceTiming() &&
											 (component < 3 || curvePath.GetDistanceTimingPose())))
											continue;
										if (outgoing ? index + 1 == g_CurveCache.times.size() : index == 0)
											continue;
										const size_t interval = outgoing ? index : index - 1;
										const double duration = g_CurveCache.times[interval + 1] -
																g_CurveCache.times[interval] -
																g_CurveCache.values[interval].HoldDuration;
										double slope, weight, otherSlope, otherWeight;
										const auto channel = (CamPath::Channel)component;
										if (duration <= 0 ||
											!curvePath.GetTangent(channel, index, outgoing, slope, weight) ||
											!curvePath.GetTangent(channel, outgoing ? index + 1 : index - 1,
																  !outgoing, otherSlope, otherWeight))
											continue;
										Afx::Math::ResolveHermiteWeights(weight, otherWeight);
										const double scale = 2 *
															 vHalf[g_CurveNormalize ? component : anchorCh] /
															 (g_CurveValueScale * plotHeight);
										drag.Handles.push_back(
											{index, channel, duration, slope, weight, scale});
									}
								g_DragFirst = curvePath.GetLowerBound();
								g_DragLast = curvePath.GetUpperBound();
								for (int c = 0; c < 7; ++c)
								{
									g_DragCenters[c] = vCenter[c];
									g_DragHalves[c] = vHalf[c];
								}
							}
						}
					} // active-channel handles
				} // channels
			} // segments

			if (!g_TangentDrag.Handles.empty() && ImGui::IsMouseDragging(0) && !g_CancelGesture &&
				(io.MousePos.x != g_TangentDrag.LastMouse.x || io.MousePos.y != g_TangentDrag.LastMouse.y))
			{
				g_TangentDrag.LastMouse = io.MousePos;
				const auto &drag = g_TangentDrag;
				const double dt = (io.MousePos.x - drag.Mouse.x) * drag.SecondsPerPixel;
				std::vector<CamPath::TangentEdit> edits;
				for (const auto &handle : drag.Handles)
				{
					const double dv = -(io.MousePos.y - drag.Mouse.y) * handle.ValuePerPixel;
					const double direction = drag.Outgoing ? 1.0 : -1.0;
					const double offset = direction * handle.Weight * handle.Duration / 3;
					const double weight =
						drag.EditWeight
							? std::clamp((offset + dt) * direction * 3 / handle.Duration, .01, 5.0)
							: handle.Weight;
					const double slope =
						drag.LengthOnly ? handle.Slope
										: (offset * handle.Slope + dv) /
											  (direction * (std::max)(1e-6, weight) * handle.Duration / 3);
					edits.push_back({handle.Index, handle.Component, drag.Outgoing, slope, weight});
				}
				if (!(drag.LengthOnly && (!drag.EditWeight || dt == 0)) &&
					!curvePath.EditTangents(edits, drag.Linked, drag.EditWeight, !drag.Group))
					g_DocumentStatus = "Handle edit rejected; original keyframes retained.";
			}

			for (size_t index = 0; index < g_CurveCache.times.size(); ++index)
				if (g_CurveCache.values[index].HoldDuration > 0)
				{
					const double begin = g_CurveCache.times[index],
								 release = begin + g_CurveCache.values[index].HoldDuration;
					auto &path = g_Hook_VClient_RenderView.m_CamPath;
					const auto pose = path.EvalUnmodified(begin);
					for (int ch = 0; ch < 7; ++ch)
						if (drawMask[ch])
						{
							const float y = toY_ch(ch, CamPath::GetChannelValue(pose, (CamPath::Channel)ch));
							dl->AddLine(ImVec2(toX(begin), y), ImVec2(toX(release), y),
										(chColor(ch) & 0x00ffffff) | 0x60000000, 1);
							ImVec2 last(toX(begin), toY_ch(ch, CamPath::GetChannelValue(
																   path.Eval(begin), (CamPath::Channel)ch)));
							for (int sample = 1; sample <= 96; ++sample)
							{
								const double t = begin + (release - begin) * sample / 96;
								ImVec2 next(toX(t), toY_ch(ch, CamPath::GetChannelValue(
																   path.Eval(t), (CamPath::Channel)ch)));
								dl->AddLine(last, next, chColor(ch), 2);
								last = next;
							}
						}

					dl->AddLine(ImVec2(toX(release), p0.y + g_CurvePadding),
								ImVec2(toX(release), p1.y - g_CurvePadding), IM_COL32(255, 190, 70, 190), 1);
					int tick = 0;
					char caption[96];
					if (GetDemoTickFromClientTime(g_MirvTime.GetTime(),
												  release + g_Hook_VClient_RenderView.m_CamPath.GetOffset(),
												  tick))
						snprintf(caption, sizeof(caption), "Release %d / %.3fs", tick, release);
					else
						snprintf(caption, sizeof(caption), "Release %.3fs", release);
					dl->AddText(ImVec2(toX(release) + 3, p0.y + 3), IM_COL32(255, 190, 70, 255), caption);
				}

			// One hit target per key/channel. Drag from a frozen transform so changing the
			// first/last key or the value range cannot move the coordinate system under the mouse.
			bool &keyDrag = g_CurveKeyDrag;
			static bool boxDrag = false;
			static CamPath::State dragStart;
			static ImVec2 dragMouse, boxStart;
			static double secondsPerPixel, valuePerPixel[7];
			static std::map<double, unsigned int> dragChannels;
			struct ChannelPoint
			{
				size_t Index;
				int Channel;
				ImVec2 Position;
			};
			std::vector<ChannelPoint> points;
			for (size_t index = 0; index < g_CurveCache.times.size(); ++index)
				for (int ch = 0; ch < 7; ++ch)
					if (drawMask[ch] && (g_CurveFocusChannel < 0 || g_CurveFocusChannel == ch))
					{
						const float keyX = toX(g_CurveCache.times[index]);
						if (!keyDrag && (keyX < p0.x - 6 || keyX > p1.x + 6))
							continue;
						const auto &v = g_CurveCache.values[index];
						double component = CamPath::GetChannelValue(v, (CamPath::Channel)ch);
						if (ch >= 4 && g_Hook_VClient_RenderView.m_CamPath.RotationInterpMethod_get() ==
										   CamPath::QI_CUSTOM)
							component = CamPath::GetChannelValue(
								g_Hook_VClient_RenderView.m_CamPath.EvalUnmodified(g_CurveCache.times[index]),
								(CamPath::Channel)ch);
						ImVec2 point(keyX, toY_ch(ch, component));
						if (!keyDrag && (point.y < p0.y - 6 || point.y > p1.y + 6))
							continue;
						points.push_back({index, ch, point});
						const unsigned char inModes[] = {v.TxModeIn,  v.TyModeIn,  v.TzModeIn, v.TfovModeIn,
														 v.TRyModeIn, v.TRzModeIn, v.TRxModeIn};
						const unsigned char outModes[] = {v.TxModeOut,	 v.TyModeOut,  v.TzModeOut,
														  v.TfovModeOut, v.TRyModeOut, v.TRzModeOut,
														  v.TRxModeOut};
						const bool automatic =
							inModes[ch] == CamPath::TM_AUTO && outModes[ch] == CamPath::TM_AUTO;
						const bool channelSelected = GraphChannelSelected(g_CurveCache.times[index], ch);
						const ImU32 color = channelSelected ? IM_COL32(255, 225, 90, 255) : chColor(ch);
						if (automatic)
							dl->AddCircleFilled(point, channelSelected ? 5.5f : 4, color);
						else
							dl->AddRectFilled(ImVec2(point.x - 4, point.y - 4),
											  ImVec2(point.x + 4, point.y + 4), color);
						ImGui::SetCursorScreenPos(ImVec2(point.x - 6, point.y - 6));
						char id[64];
						snprintf(id, sizeof(id), "##curve_key_%zu_ch%d", index, ch);
						ImGui::InvisibleButton(id, ImVec2(12, 12));
						if (ImGui::IsItemHovered())
							ImGui::SetTooltip("Key %u / %s: %.6f\n%s tangents (circle: Auto, square: Manual)",
											  (unsigned)index, channelNames[ch], component,
											  automatic ? "Automatic" : "Authored / baked");
						if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
						{
							g_CurveCtxKeyIndex = (int)index;
							g_CurveCtxChannel = ch;
							g_CurveCtxRevision = g_Hook_VClient_RenderView.m_CamPath.GetGeometryRevision();
							ImGui::OpenPopup("campath_curve_kf_ctx");
						}
						if (!g_ModifierRangeTool && ImGui::IsItemClicked())
						{
							EnsureEditGesture();
							auto &path = g_Hook_VClient_RenderView.m_CamPath;
							if (!io.KeyCtrl && !channelSelected)
								g_GraphChannels.clear();
							auto &mask = g_GraphChannels[g_CurveCache.times[index]];
							if (io.KeyCtrl)
								mask ^= 1u << ch;
							else
								mask |= 1u << ch;
							if (!mask)
								g_GraphChannels.erase(g_CurveCache.times[index]);
							PublishGraphSelection(path);
							BeginEdit();
							dragStart = path.CaptureState();
							dragChannels = g_GraphChannels;
							for (auto &key : dragStart.Keys)
								if (key.second.Selected && (dragChannels[key.first] & 0x70) &&
									path.RotationInterpMethod_get() == CamPath::QI_CUSTOM)
									key.second.SetEulerAngles(
										path.EvalUnmodified(key.first).GetEulerAngles());
							dragMouse = io.MousePos;
							secondsPerPixel = (g_Hook_VClient_RenderView.m_CamPath.GetUpperBound() -
											   g_CurveCache.times.front()) /
											  (g_CurveTimeZoom * plotWidth);
							for (int c = 0; c < 7; ++c)
								valuePerPixel[c] = 2 * vHalf[g_CurveNormalize ? c : anchorCh] /
												   (g_CurveValueScale * plotHeight);
							g_DragFirst = g_CurveCache.times.front();
							g_DragLast = g_Hook_VClient_RenderView.m_CamPath.GetUpperBound();
							for (int c = 0; c < 7; ++c)
							{
								g_DragCenters[c] = vCenter[c];
								g_DragHalves[c] = vHalf[c];
							}
							keyDrag = true;
						}
					}
			if (!g_CancelGesture && keyDrag && ImGui::IsMouseDragging(0))
			{
				double dt = (io.MousePos.x - dragMouse.x) * secondsPerPixel;
				double pixels = -(io.MousePos.y - dragMouse.y);
				if (g_LockKeyTimes)
					dt = 0;

				if (io.KeyShift)
				{
					if (std::abs(io.MousePos.x - dragMouse.x) > std::abs(io.MousePos.y - dragMouse.y))
						pixels = 0;
					else
						dt = 0;
				}
				if (io.KeyAlt && TickInterval() > 0)
					dt = std::round(dt / TickInterval()) * TickInterval();
				CInterpolationMap<CamPathValue> keys;
				bool unique = true;
				unsigned int visibleMask = 0;
				for (int c = 0; c < 7; ++c)
					if (drawMask[c] && (g_CurveFocusChannel < 0 || g_CurveFocusChannel == c))
						visibleMask |= 1u << c;
				CamPath retimed;
				retimed.RestoreState(dragStart);
				std::vector<double> arrivals;
				for (const auto &key : dragStart.Keys)
				{
					const auto mask = dragChannels.count(key.first) ? dragChannels.at(key.first) & visibleMask : 0;
					arrivals.push_back(key.first + (mask ? dt : 0));
				}
				unique = retimed.Retime(arrivals);
				const auto shaped = retimed.CaptureState().Keys;
				for (auto key : dragStart.Keys)
				{
					const auto mask =
						dragChannels.count(key.first) ? dragChannels.at(key.first) & visibleMask : 0;
					if (unique) key.second = shaped.at(key.first + (mask ? dt : 0));
					if (pixels != 0)
						for (int c = 0; c < 7; ++c)
							if ((mask & (1u << c)) && !g_CurveLocked[c])
								CamPath::SetChannelValue(
									key.second, (CamPath::Channel)c,
									CamPath::GetChannelValue(key.second, (CamPath::Channel)c) +
										pixels * valuePerPixel[c]);
					unique &= keys.emplace(key.first + (mask ? dt : 0), key.second).second;
				}
				if (!unique || !retimed.ReplaceKeys(keys))
					g_DocumentStatus = "Keys cannot share an arrival time or cross a hold release.";
				else
				{
					auto &path = g_Hook_VClient_RenderView.m_CamPath;
					if (path.PositionInterpMethod_get() != retimed.PositionInterpMethod_get() ||
						path.FovInterpMethod_get() != retimed.FovInterpMethod_get())
						path.RestoreState(retimed.CaptureState());
					else
						path.ReplaceKeys(keys);
					g_GraphChannels.clear();
					for (const auto &entry : dragChannels)
						g_GraphChannels[entry.first + ((entry.second & visibleMask) ? dt : 0)] |=
							entry.second;
					g_GraphSelectionRevision = g_Hook_VClient_RenderView.m_CamPath.GetRevision();
				}
			}
			if (!ImGui::IsMouseDown(0))
				keyDrag = false;
			if (!g_ModifierRangeTool && hovered && ImGui::IsMouseClicked(0) && !ImGui::IsAnyItemActive() &&
				!keyDrag)
			{
				boxDrag = true;
				boxStart = io.MousePos;
				ImGui::SetActiveID(ImGui::GetID("##curve_box_select"), ImGui::GetCurrentWindow());
				ImGui::FocusWindow(ImGui::GetCurrentWindow());
			}
			if (g_CancelGesture)
				boxDrag = false;
			if (boxDrag)
			{
				ImGui::KeepAliveID(ImGui::GetID("##curve_box_select"));
				ImVec2 lo((std::min)(boxStart.x, io.MousePos.x), (std::min)(boxStart.y, io.MousePos.y));
				ImVec2 hi((std::max)(boxStart.x, io.MousePos.x), (std::max)(boxStart.y, io.MousePos.y));
				dl->AddRectFilled(lo, hi, IM_COL32(100, 170, 230, 40));
				dl->AddRect(lo, hi, IM_COL32(100, 170, 230, 220));
				if (!ImGui::IsMouseDown(0))
				{
					auto &path = g_Hook_VClient_RenderView.m_CamPath;
					if (!io.KeyCtrl)
						g_GraphChannels.clear();
					for (const auto &pt : points)
						if (pt.Position.x >= lo.x && pt.Position.x <= hi.x && pt.Position.y >= lo.y &&
							pt.Position.y <= hi.y)
							g_GraphChannels[g_CurveCache.times[pt.Index]] |= 1u << pt.Channel;
					PublishGraphSelection(path);
					ImGui::ClearActiveID();
					boxDrag = false;
				}
			}

			// Draw the curve-editor popup ONCE per frame (outside loops)
			dl->PopClipRect();
			if (ImGui::BeginPopup("campath_curve_kf_ctx"))
			{
				const bool contextValid =
					g_CurveCtxKeyIndex >= 0 && (size_t)g_CurveCtxKeyIndex < g_CurveCache.values.size() &&
					g_CurveCtxChannel >= 0 &&
					g_CurveCtxRevision == g_Hook_VClient_RenderView.m_CamPath.GetGeometryRevision();
				if (!contextValid)
					ImGui::CloseCurrentPopup();
				if (contextValid)
				{
					auto mapChToEnum = [&](int chX) -> CamPath::Channel
					{
						return (chX == 0   ? CamPath::CH_X
								: chX == 1 ? CamPath::CH_Y
								: chX == 2 ? CamPath::CH_Z
								: chX == 3 ? CamPath::CH_FOV
										   : (chX == 4	 ? CamPath::CH_RPITCH
											  : chX == 5 ? CamPath::CH_RYAW
														 : CamPath::CH_RROLL));
					};

					auto ApplyMode = [&](bool setIn, bool setOut, unsigned char mode)
					{
						bool prevDraw = g_CampathDrawer.Draw_get();
						g_CampathDrawer.Draw_set(false);
						if (!g_CurveCache.values[g_CurveCtxKeyIndex].Selected)
						{
							g_Hook_VClient_RenderView.m_CamPath.SelectNone();
							g_Hook_VClient_RenderView.m_CamPath.SelectAdd((size_t)g_CurveCtxKeyIndex,
																		  (size_t)g_CurveCtxKeyIndex);
						}
						g_Hook_VClient_RenderView.m_CamPath.SetTangentMode(mapChToEnum(g_CurveCtxChannel),
																		   setIn, setOut, mode);
						g_CampathDrawer.Draw_set(prevDraw);
						g_SequencerNeedsRefresh = true;
					};

					const auto &contextPath = g_Hook_VClient_RenderView.m_CamPath;
					bool contextCustom = g_CurveCtxChannel < 3
											 ? contextPath.PositionInterpMethod_get() == CamPath::DI_CUSTOM
										 : g_CurveCtxChannel == 3
											 ? contextPath.FovInterpMethod_get() == CamPath::DI_CUSTOM
											 : contextPath.RotationInterpMethod_get() == CamPath::QI_CUSTOM;
					if (!contextCustom)
						TextSecondary("Choose Custom interpolation to edit tangents.");
					if (ImGui::BeginMenu("Tangent mode", contextCustom && !g_CurveLocked[g_CurveCtxChannel]))
					{
						if (ImGui::BeginMenu("OUT"))
						{
							if (ImGui::MenuItem("Auto"))
								ApplyMode(false, true, CamPath::TM_AUTO);
							if (ImGui::MenuItem("Flat"))
								ApplyMode(false, true, CamPath::TM_FLAT);
							if (ImGui::MenuItem("Linear"))
								ApplyMode(false, true, CamPath::TM_LINEAR);
							if (ImGui::MenuItem("Free"))
								ApplyMode(false, true, CamPath::TM_FREE);
							ImGui::EndMenu();
						}
						if (ImGui::BeginMenu("IN"))
						{
							if (ImGui::MenuItem("Auto"))
								ApplyMode(true, false, CamPath::TM_AUTO);
							if (ImGui::MenuItem("Flat"))
								ApplyMode(true, false, CamPath::TM_FLAT);
							if (ImGui::MenuItem("Linear"))
								ApplyMode(true, false, CamPath::TM_LINEAR);
							if (ImGui::MenuItem("Free"))
								ApplyMode(true, false, CamPath::TM_FREE);
							ImGui::EndMenu();
						}
						if (ImGui::BeginMenu("BOTH"))
						{
							if (ImGui::MenuItem("Auto"))
								ApplyMode(true, true, CamPath::TM_AUTO);
							if (ImGui::MenuItem("Flat"))
								ApplyMode(true, true, CamPath::TM_FLAT);
							if (ImGui::MenuItem("Linear"))
								ApplyMode(true, true, CamPath::TM_LINEAR);
							if (ImGui::MenuItem("Free"))
								ApplyMode(true, true, CamPath::TM_FREE);
							ImGui::EndMenu();
						}
						ImGui::EndMenu();
					}

					ImGui::Separator();
					ImGui::MenuItem("Close");
				}
				ImGui::EndPopup();
			}
			if (!ImGui::IsPopupOpen("campath_curve_kf_ctx"))
			{
				g_CurveCtxKeyIndex = -1;
				g_CurveCtxChannel = -1;
			}

			ImGui::EndChild();
		}
		else
		{
			TextSecondary("Add evaluable keys, or a held pose. Classic Cubic needs four keys.");
		}
	}
	ImGui::End();
}

static void DrawSharedCameraInspectorContents();
static void DrawSharedCameraModifierInspectorContents();
static bool OverlayButtonRowFits(const char *const *labels, std::size_t count);
static void DrawSharedCommandInspectorContents();
struct CameraClipEditorDraft
{
	std::uint64_t Loaded = ~std::uint64_t(0); int Tick = 0;
	double Blend = 0, TransitionOffset = 0;
	int BlendCurve = 0, RotationCurve = 0, FovCurve = 0;
	bool FreezeOutgoing = true, CurvedPath = false, Campath = true;
	std::array<double, 3> HandleOut{{0, 0, 0}}, HandleIn{{0, 0, 0}};
	std::uint64_t Target = ~std::uint64_t(0); bool TargetInitialized = false;
	advancedfx::CameraClip LoadedValue;
	std::uint64_t Gesture = 0; int LoadedTick = 0;
	double MusicalDraftDemo = -1.; std::string Status;
};
static CameraClipEditorDraft &GetCameraClipEditorDraft()
{ static CameraClipEditorDraft value; return value; }

static void DrawSharedCameraClipInspectorContents();
static void DrawSharedSequenceAdjustmentInspectorContents();
static std::string CameraClipSourceName(bool campath, std::uint64_t target);
static void DrawTransitionTrajectoryGraph(std::array<double, 3> &handleOut,
                                          std::array<double, 3> &handleIn);
static int FreeModifierTrack(const advancedfx::SequenceModifierClip &clip,
                              const std::vector<advancedfx::SequenceModifierClip> &clips);
static void SelectSequenceModifier(const advancedfx::SequenceModifierClip &clip);

static void DrawCurrentDemoEventsPanel(int playhead);

static void SetEditorInspectorContext(int context)
{
	context = std::clamp(context, 0, 6);
	const bool contextChanged = g_OverlayPaths.editorInspectorContext != context;
	const bool visibilityChanged = !g_ShowEditorInspector;
	g_OverlayPaths.editorInspectorContext = context;
	g_ShowEditorInspector = true;
	if (contextChanged || visibilityChanged)
	{
		ImGui::MarkIniSettingsDirty();
		SaveOverlayPreferences();
	}
	g_EditorInspectorContextPending = true;
}

static void DrawEditorInspectorWindow()
{
	// Timeline events open directly in Inspector so the full event browser can
	// stay out of the primary workspace tabs.
	if (GetSequencerTimeline().FocusEvents)
		SetEditorInspectorContext(6);
	if (!g_ShowEditorInspector)
		return;

	const ImGuiViewport *inspectorViewport = ImGui::GetMainViewport();
	const ImVec2 inspectorPreferredSize(430.0f, 760.0f);
	const auto inspectorInitial = CalculateOverlayFloatingWindowSizing(
		inspectorViewport->WorkPos, inspectorViewport->WorkSize,
		ImVec2(inspectorViewport->WorkPos.x + 20.0f, inspectorViewport->WorkPos.y + 30.0f), inspectorPreferredSize,
		ImVec2(300.0f, 320.0f), ImVec2(20.0f, 20.0f));
	ImVec2 inspectorPosition = inspectorInitial.Position;
	if (!g_Docking)
	{
		// Keep the floating Inspector beside Studio when the work area permits.
		if (auto *studio = ImGui::FindWindowByName("HLAE Studio"))
		{
			const ImVec2 workPos = inspectorViewport->WorkPos;
			const ImVec2 workEnd = ImVec2(workPos.x + inspectorViewport->WorkSize.x, workPos.y + inspectorViewport->WorkSize.y);
			const float right = studio->Pos.x + studio->Size.x + 12.0f;
			const float left = studio->Pos.x - inspectorInitial.InitialSize.x - 12.0f;
			if (right + inspectorInitial.InitialSize.x <= workEnd.x)
				inspectorPosition = ImVec2(right, studio->Pos.y);
			else if (left >= workPos.x)
				inspectorPosition = ImVec2(left, studio->Pos.y);
			else
				inspectorPosition = ImVec2(workEnd.x - inspectorInitial.InitialSize.x,
											   std::clamp(studio->Pos.y, workPos.y,
													 workEnd.y - inspectorInitial.InitialSize.y));
		}
	}
	const auto inspectorSizing = CalculateOverlayFloatingWindowSizing(
		inspectorViewport->WorkPos, inspectorViewport->WorkSize, inspectorPosition,
		inspectorPreferredSize, ImVec2(300.0f, 320.0f), ImVec2(20.0f, 20.0f));
	if (!g_Docking)
		ImGui::SetNextWindowPos(inspectorSizing.Position, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(inspectorSizing.InitialSize, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSizeConstraints(inspectorSizing.MinSize, inspectorSizing.MaxSize);
	if (ImGui::Begin("HLAE Inspector", &g_ShowEditorInspector,
		ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoFocusOnAppearing))
	{
		if (ImGui::BeginChild("##inspector_workspace_scroll", ImVec2(0, 0), false,
			ImGuiWindowFlags_AlwaysVerticalScrollbar))
		{
		auto &path = g_Hook_VClient_RenderView.m_CamPath;
		std::vector<double> selectedKeys;
		for (auto key = path.GetBegin(); key != path.GetEnd(); ++key)
			if (key.GetValue().Selected)
				selectedKeys.push_back(key.GetTime());
		// A selection-driven context change is explicit and can occur while the
		// Inspector is hidden. Preserve it for this first visible frame instead
		// of allowing stale selection snapshots to immediately replace it.
		const bool preservePendingContext = g_EditorInspectorContextPending;
		static std::vector<double> previousKeySelection;
		if (selectedKeys != previousKeySelection)
		{
			previousKeySelection = selectedKeys;
			if (!preservePendingContext)
				SetEditorInspectorContext(0);
		}
		auto &sequencerState = GetSequencerTimeline();
		static unsigned long long previousCommand = 0;
		if (sequencerState.SelectedCommand != previousCommand)
		{
			previousCommand = sequencerState.SelectedCommand;
			if (!preservePendingContext && previousCommand)
				{
					SetEditorInspectorContext(2);
					g_FocusCommandMarkersResources = true;
				}
		}
		static std::uint64_t previousCameraClip = ~std::uint64_t(0);
		if (g_SelectedCameraClip != previousCameraClip)
		{
			previousCameraClip = g_SelectedCameraClip;
			if (!preservePendingContext && previousCameraClip != ~std::uint64_t(0))
				SetEditorInspectorContext(3);
		}
		static std::uint64_t previousAdjustment = ~std::uint64_t(0);
		if (g_SelectedSequenceModifier != previousAdjustment)
		{
			previousAdjustment = g_SelectedSequenceModifier;
			if (!preservePendingContext && previousAdjustment != ~std::uint64_t(0))
				SetEditorInspectorContext(4);
		}

		ImGui::TextUnformatted("Inspector");
		ImGui::Separator();
		if (BeginSubTabBar("##editor_inspector_context"))
		{
			auto beginContextTab = [](const char *label, int context)
			{
				const bool restore = g_EditorInspectorContextPending &&
					g_OverlayPaths.editorInspectorContext == context;
				const bool active = ImGui::BeginTabItem(label, nullptr,
					restore ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
				// While a programmatic context is pending, the previously active tab
				// may still report active for this frame. It must not replace the
				// requested context or consume the pending selection.
				if (active && (!g_EditorInspectorContextPending || restore))
				{
					if (g_OverlayPaths.editorInspectorContext != context)
					{
						g_OverlayPaths.editorInspectorContext = context;
						ImGui::MarkIniSettingsDirty();
						SaveOverlayPreferences();
					}
					g_EditorInspectorContextPending = false;
				}
				return active;
			};
			if (beginContextTab("Path", 0))
			{
				if (!selectedKeys.empty())
				{
					ImGui::TextUnformatted("Keyframe");
					DrawKeyInspector();
				}
				else
				{
					ImGui::TextUnformatted("Path");
					DrawInterpolationSettings(path);
					DrawSpeedControls();
					DrawModifierControls(path);
				}
				ImGui::EndTabItem();
			}
			if (beginContextTab("Camera", 1))
			{
				DrawSharedCameraInspectorContents();
				ImGui::EndTabItem();
			}
			if (beginContextTab("Command", 2))
			{
				DrawSharedCommandInspectorContents();
				ImGui::EndTabItem();
			}
			if (beginContextTab("Clip", 3))
			{
				DrawSharedCameraClipInspectorContents();
				ImGui::EndTabItem();
			}
			if (beginContextTab("Adjustment", 4))
			{
				DrawSharedSequenceAdjustmentInspectorContents();
				ImGui::EndTabItem();
			}
			if (beginContextTab("Effect", 5))
			{
				DrawSharedCameraModifierInspectorContents();
				ImGui::EndTabItem();
			}
			if (beginContextTab("Events", 6))
			{
				int currentDemoPlayhead = static_cast<int>(g_SequencerFrame);
				const auto cachedTimeline = GetSceneCacheTimelineSnapshot();
				if (cachedTimeline.Preview)
					currentDemoPlayhead = static_cast<int>(std::llround(cachedTimeline.Cursor / SceneTickInterval()));
				else
				{
					int actualTick = 0;
					if (GetCurrentDemoTick(actualTick)) currentDemoPlayhead = actualTick;
				}
				DrawCurrentDemoEventsPanel(currentDemoPlayhead);
				ImGui::EndTabItem();
			}
			EndSubTabBar();
		}
		ImGui::TextWrapped("%s", g_DocumentStatus.c_str());
		}
		ImGui::EndChild();
	}
	ImGui::End();
}
// Demo events and command-marker details share the existing sequencer renderer.


static void CancelCommandMarkerDrag()
{
	g_CommandMarkerTrack.Cancel();
}


void NotifyDemoPlaybackFile(const char *file)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	if (file && *file)
	{
		CancelCommandMarkerDrag();
		if (g_WorkTransport != WorkTransport::Idle)
			StopWorkTransport(false, "Range cleared: new demo.");
		g_WorkIn = g_WorkOut = -1;
		g_WorkLoop = false;
		g_WorkStatus.clear();
		SceneClearHistory();
		if (g_SceneRangeEnabled)
			g_SceneRecord = false;
		g_SceneRangeEnabled = false;
		g_ScenePreview = false;
		if (g_ScenePlayerFilter)
			g_ScenePlayerModels = false;
		g_ScenePlayerFilter = false;
		g_ScenePlayers.clear();
		g_ScenePoseStatus = "New demo: record scene history to capture the enabled categories.";
		GetSequencerTimeline().RequestedDemo = file;
		GetSequencerTimeline().PlaybackFile.clear();
	}
}

static void DrawSequencerDemoEventsTrack(int visibleStart, int visibleEnd)
{
	auto &state = GetSequencerTimeline();
	FilterTimelineEvents();
	DemoEventTimelineContext context{
		state.SelectedTick, state.FocusEvents, state.ContextTick, state.ContextEvent, state.MarkerContext};
	DrawDemoEventTimelineTrack(state.Index, state.Filtered, context, visibleStart, visibleEnd);
}

static void DrawSequencerExtraTracks(int visibleStart, int visibleEnd)
{
	auto &state = GetSequencerTimeline();
	ImGui::FrameIndexType mouseTick = 0;
	const bool haveMouseTick = ImGui::GetNeoSequencerMouseFrame(
		&mouseTick, ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
	if (SequencerTrackVisible(4, !g_CommandSystem.GetTickMarkers().empty()))
	{
		CommandMarkerTimelineContext commandContext{
			state.SelectedCommand, state.ContextTick, state.ContextEvent, state.MarkerContext, state.FocusCommands};
		g_CommandMarkerTrack.Draw(g_CommandSystem, commandContext, visibleStart, visibleEnd, mouseTick, haveMouseTick);
	}

}
static void DrawSequencerSeekContext(bool keyframeContextOpened)
{
	auto &state = GetSequencerTimeline();
	ImGui::FrameIndexType tick;
	if (!keyframeContextOpened && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
	    ImGui::GetNeoSequencerMouseFrame(&tick))
	{
		if (!state.MarkerContext)
		{
			state.ContextTick = tick;
			state.ContextEvent = false;
		}
		ImGui::OpenPopup("sequencer_seek_context");
		ImGui::NeoCancelSelection();
	}
	if (ImGui::BeginPopup("sequencer_seek_context"))
	{
		ImGui::Text("Tick %d", state.ContextTick);
		ImGui::BeginDisabled(!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() ||
		                     (state.ContextEvent && !TimelineMatchesDemo(MakeDemoLibraryOverlayContext())));
		if (ImGui::MenuItem("Go to"))
		{
			if (SceneCachePreviewActive()) ScenePreviewTick(state.ContextTick);
			else Afx_GotoDemoTick(state.ContextTick);
		}
		if (ImGui::MenuItem("Go to with lead-in"))
		{
			if (SceneCachePreviewActive()) ScenePreviewTick(EventSeekTick(state.ContextTick));
			else Afx_GotoDemoTick(EventSeekTick(state.ContextTick));
		}
		ImGui::EndDisabled();
		ImGui::SetNextItemWidth(140);
		ImGui::InputInt("Lead-in (ticks)", &state.EventLeadTicks);
		state.EventLeadTicks = (std::max)(0, state.EventLeadTicks);
		ImGui::EndPopup();
	}
}
static void OpenDemoPicker()
{
	if (!g_DemoDialogInit)
	{
		g_DemoOpenDialog.SetTitle("Open demo");
		g_DemoOpenDialog.SetTypeFilters({".dem"});
		g_DemoDialogInit = true;
	}
	if (!g_OverlayPaths.demoDir.empty())
		g_DemoOpenDialog.SetDirectory(g_OverlayPaths.demoDir);
	g_DemoOpenDialog.Open();
}
static void DrawDemoPicker()
{
	g_DemoOpenDialog.Display();
	if (!g_DemoOpenDialog.HasSelected())
		return;
	const auto file = g_DemoOpenDialog.GetSelected();
	const auto path = file.string();
	if (path.find_first_of("\"\r\n") == std::string::npos)
	{
		Afx_ExecClientCmd(("playdemo \"" + path + "\"").c_str());
		NotifyDemoPlaybackFile(path.c_str());
		g_OverlayPaths.demoDir = file.parent_path().string();
		ImGui::MarkIniSettingsDirty();
	}
	g_DemoOpenDialog.ClearSelected();
}
struct RepairEditor
{
	int Entity = -1, Tick = 0, First = 0, Last = 0, Channels = 2;
	bool Smooth = true, Follow = true;
	PlayerRepairTimelineTrack TimelineTrack;
	int PendingEntity = -1, PendingUser = 0;
	std::string Status;
} g_RepairEditor;
static void UpdatePlayerRepairReports()
{
	g_RepairEditor.TimelineTrack.UpdateReports(MirvFix_PlayerRepairModel());
}
static void DrawPlayerRepairTrack(int visibleStart, int visibleEnd)
{
	auto &ui = g_RepairEditor;
	ui.TimelineTrack.Draw(MirvFix_PlayerRepairModel(), visibleStart, visibleEnd,
		ui.First, ui.Last, ui.Tick, ui.Follow);
}
static ImGui::FileBrowser g_RepairDemoDialog(ImGuiFileBrowserFlags_CloseOnEsc |
                                             ImGuiFileBrowserFlags_EditPathString);
static void OpenRepairDemoPicker(int entity = -1, int user = 0)
{
	auto &ui = g_RepairEditor;
	ui.PendingEntity = entity;
	ui.PendingUser = user;
	g_RepairDemoDialog.SetTitle("Choose the demo currently playing");
	g_RepairDemoDialog.SetTypeFilters({".dem"});
	if (!g_OverlayPaths.demoDir.empty())
		g_RepairDemoDialog.SetDirectory(g_OverlayPaths.demoDir);
	else if (g_VEngineClient)
	{
		auto directory = g_VEngineClient->GetGameDirectory();
		if (directory && *directory)
			g_RepairDemoDialog.SetDirectory(directory);
	}
	g_RepairDemoDialog.Open();
	ui.Status =
	    "Select the .dem currently playing. Playback will not restart; event indexing is not required.";
}
static void CompleteRepairDemoSelection(const std::filesystem::path &file)
{
	auto &ui = g_RepairEditor;
	if (ui.PendingEntity >= 0)
	{
		char name[64];
		int user = 0;
		if (!Mirv_Tf2_GetPlayerInfo(ui.PendingEntity, name, sizeof(name), &user) || user != ui.PendingUser)
		{
			ui.Status = "The selected player changed while choosing the demo. Choose the player again and "
			            "start collection.";
			ui.PendingEntity = -1;
			return;
		}
	}
	if (MirvFix_PlayerRepairBindPlayingDemo(file.string().c_str()))
	{
		g_OverlayPaths.demoDir = file.parent_path().string();
		ImGui::MarkIniSettingsDirty();
		ui.Status.clear();
		if (ui.PendingEntity >= 0)
			MirvFix_PlayerRepairBegin(ui.PendingEntity);
	}
	else
		ui.Status =
		    "The demo could not be identified. Check the message above and choose the playing file again.";
	ui.PendingEntity = -1;
	ui.PendingUser = 0;
}
// Comparison uses the marked interval, not a stale inspector tick. The native seek
// helper snapshots its after-seek options, so other sequencer seeks keep their settings.
static const advancedfx::PlayerRepair::Range *PlayerRepairComparisonRange()
{
	const auto &ranges = MirvFix_PlayerRepairModel().GetEdits().Ranges;
	const advancedfx::PlayerRepair::Range *first = nullptr;
	for (const auto &range : ranges)
	{
		if (g_RepairEditor.First == range.First && g_RepairEditor.Last == range.Last)
			return &range;
		if (!first || range.First < first->First)
			first = &range;
	}
	return first;
}
static void ComparePlayerRepair(bool repaired)
{
	auto &ui = g_RepairEditor;
	auto range = PlayerRepairComparisonRange();
	if (!range)
	{
		ui.Status = "Mark bad samples before comparing a repair.";
		return;
	}
	ui.First = range->First;
	ui.Last = range->Last;
	if (!MirvFix_PlayerRepairEnable(repaired))
	{
		ui.Status.clear(); // The native status explains the blocked repair.
		return;
	}
	int previousMode = MirvCampathPreview_GetSeekMode();
	double previousScale = MirvCampathPreview_GetSeekScale();
	MirvCampathPreview_SetSeekOptions(2, previousScale);
	bool seeking = MirvCampathPreview_SeekTick((std::max)(0, ui.First - 66));
	MirvCampathPreview_SetSeekOptions(previousMode, previousScale);
	if (!seeking && repaired)
		MirvFix_PlayerRepairEnable(false);
	ui.Status = seeking ? "Comparison will play at normal speed after seeking. Watch the sampled player."
	                    : "Comparison seek could not start. Load the matching demo and try again.";
}
static void DrawPlayerAngleDiagnostic(int playhead)
{
	if (!ImGui::CollapsingHeader("Investigate angle snapping"))
		return;
	static int first = 0, last = 0;
	static std::string status;
	static ImGui::FileBrowser saveDialog(ImGuiFileBrowserFlags_CloseOnEsc |
	                                     ImGuiFileBrowserFlags_EditPathString |
	                                     ImGuiFileBrowserFlags_EnterNewFilename);
	TextSecondary("Capture an original-playback sample around the glitch.");
	DrawOverlayHint("Recording the diagnostic disables player repair, rewinds to the beginning and plays automatically. No existing samples or marks are removed.");
	ImGui::BeginDisabled(MirvFix_PlayerAngleTraceActive());
	if (ImGui::Button("Use current tick +/- 66"))
	{
		first = (std::max)(0, playhead - 66);
		last = playhead <= INT_MAX - 66 ? playhead + 66 : INT_MAX;
	}
	ImGui::SetNextItemWidth(120);
	ImGui::InputInt("Diagnostic first tick", &first);
	ImGui::SetNextItemWidth(120);
	ImGui::InputInt("Diagnostic last tick", &last);
	if (ImGui::Button("Record original angle diagnostic"))
	{
		if (!MirvFix_PlayerRepairHasDemo() && TimelineMatchesDemo(MakeDemoLibraryOverlayContext()))
			MirvFix_PlayerRepairBindPlayingDemo(GetSequencerTimeline().Index.File.string().c_str());
		if (MirvFix_PlayerAngleTraceBegin(g_RepairEditor.Entity, first, last))
		{
			int mode = MirvCampathPreview_GetSeekMode();
			double scale = MirvCampathPreview_GetSeekScale();
			MirvCampathPreview_SetSeekOptions(2, scale);
			bool seeking = MirvCampathPreview_SeekTick(0);
			MirvCampathPreview_SetSeekOptions(mode, scale);
			if (!seeking)
				MirvFix_PlayerAngleTraceEnd();
			status = seeking ? "Wait for playback to pass the diagnostic end tick, then save CSV."
			                 : "Could not start the diagnostic seek.";
		}
		else
			status.clear();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Stop angle diagnostic"))
		MirvFix_PlayerAngleTraceEnd();
	ImGui::TextWrapped("%s", MirvFix_PlayerAngleTraceStatus());
	ImGui::Text("%zu diagnostic rows", MirvFix_PlayerAngleTraceRows());
	ImGui::BeginDisabled(MirvFix_PlayerAngleTraceActive() || !MirvFix_PlayerAngleTraceRows());
	if (ImGui::Button("Save angle diagnostic CSV..."))
	{
		saveDialog.SetTitle("Save angle diagnostic to a new file");
		saveDialog.SetTypeFilters({".csv"});
		saveDialog.SetInputName("player-angles.csv");
		saveDialog.Open();
	}
	ImGui::EndDisabled();
	saveDialog.Display();
	if (saveDialog.HasSelected())
	{
		status = MirvFix_PlayerAngleTraceSave(saveDialog.GetSelected().wstring().c_str())
		             ? "Angle diagnostic CSV saved."
		             : "Save failed. Stop capture and choose a new writable filename.";
		saveDialog.ClearSelected();
	}
	if (!status.empty())
		ImGui::TextWrapped("%s", status.c_str());
	TextSecondary("Diagnostic samples include receive angles, animation, movement and bone state.");
	DrawOverlayHint("The trace records receive angles, live poses, sequences/cycles, animation layers, movement/timing, model metadata and natural bone matrices. Coverage counts and status codes identify unavailable or dropped data. Pose slots are normalized, not degrees. No additional bone evaluation is requested.");
}

static void DrawPlayerRepairEditor(int playhead)
{
	if (!ImGui::BeginTabItem("Player repair"))
		return;
	auto &model = MirvFix_PlayerRepairModel();
	auto &ui = g_RepairEditor;
	static ImGui::FileBrowser loadDialog(ImGuiFileBrowserFlags_CloseOnEsc |
	                                     ImGuiFileBrowserFlags_EditPathString);
	static ImGui::FileBrowser saveDialog(
	    ImGuiFileBrowserFlags_CloseOnEsc | ImGuiFileBrowserFlags_EditPathString |
	    ImGuiFileBrowserFlags_EnterNewFilename | ImGuiFileBrowserFlags_CreateNewDir);
	DrawOverlayHint("Experimental player repair changes position and eye angles during playback. It does not rewrite the demo or repair animation/bone poses.");
	ImGui::Separator();
		if (BeginSubTabBar("##player_repair_steps"))
	{
		if (ImGui::BeginTabItem("Collect"))
		{
ImGui::TextUnformatted("1. Record the player's movement");
	DrawOverlayHint("Choose a player, start collection, and play through the glitch with good movement before and after it. Starting a new collection replaces previous samples and marks.");
	char previewName[64];
	int previewUser = 0;
	bool havePreview = Mirv_Tf2_GetPlayerInfo(ui.Entity, previewName, sizeof(previewName), &previewUser);
	if (ImGui::BeginCombo("Repair player", havePreview ? previewName : "Choose player"))
	{
		for (int entity = 1; entity <= Mirv_Tf2_GetMaxPlayers(); ++entity)
		{
			char name[64];
			int user = 0;
			if (!Mirv_Tf2_GetPlayerInfo(entity, name, sizeof(name), &user) || user <= 0)
				continue;
			std::string label = std::to_string(entity) + ": " + name;
			if (ImGui::Selectable(label.c_str(), entity == ui.Entity))
				ui.Entity = entity;
		}
		ImGui::EndCombo();
	}
	char chosen[64];
	int user = 0;
	bool validPlayer = Mirv_Tf2_GetPlayerInfo(ui.Entity, chosen, sizeof(chosen), &user) && user > 0;
	if (validPlayer)
		ImGui::Text("Selected player: %s (user %d)", chosen, user);
	else
		ImGui::TextWrapped("Choose a recorded player from Repair player before starting collection.");
	ImGui::BeginDisabled(!validPlayer);
	if (ImGui::Button("Start new player collection"))
	{
		if (!MirvFix_PlayerRepairHasDemo() && TimelineMatchesDemo(MakeDemoLibraryOverlayContext()))
			MirvFix_PlayerRepairBindPlayingDemo(GetSequencerTimeline().Index.File.string().c_str());
		if (MirvFix_PlayerRepairHasDemo())
		{
			ui.Status.clear();
			MirvFix_PlayerRepairBegin(ui.Entity);
		}
		else
			OpenRepairDemoPicker(ui.Entity, user);
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!MirvFix_PlayerRepairCollecting());
	if (ImGui::Button("Stop player collection"))
		MirvFix_PlayerRepairEnd();
	ImGui::EndDisabled();

	if (ImGui::Button("Choose playing demo file..."))
		OpenRepairDemoPicker();
	g_RepairDemoDialog.Display();
	if (g_RepairDemoDialog.HasSelected())
	{
		CompleteRepairDemoSelection(g_RepairDemoDialog.GetSelected());
		g_RepairDemoDialog.ClearSelected();
	}
	else if (!g_RepairDemoDialog.IsOpened() && ui.PendingEntity >= 0)
	{
		ui.PendingEntity = -1;
		ui.PendingUser = 0;
		ui.Status = "Collection was not started; no playing demo file was selected.";
	}
	ImGui::TextWrapped("%s", MirvFix_PlayerRepairStatus());
	if (!model.Demo.empty())
		ImGui::TextWrapped(
		    "Sample demo: %s",
		    std::filesystem::path(model.Demo.substr(0, model.Demo.find('|'))).filename().string().c_str());
	ImGui::Text("%zu recorded samples | %zu marked repairs%s", model.Samples().size(),
	            model.GetEdits().Ranges.size(), MirvFix_PlayerRepairCollecting() ? " | collecting" : "");
	if (ImGui::Button("Load player repair"))
	{
		loadDialog.SetTitle("Load player repair");
		loadDialog.SetTypeFilters({".xml"});
		loadDialog.Open();
	}
	ImGui::SameLine();
	if (ImGui::Button("Save player repair"))
	{
		saveDialog.SetTitle("Save player repair");
		saveDialog.SetTypeFilters({".xml"});
		saveDialog.SetInputName("player.repair.xml");
		saveDialog.Open();
	}
	loadDialog.Display();
	saveDialog.Display();
	if (loadDialog.HasSelected())
	{
		MirvFix_PlayerRepairEnable(false);
		MirvFix_PlayerRepairEnd();
		bool loaded = model.Load(loadDialog.GetSelected().wstring().c_str());
		ui.Status = loaded ? "Repair loaded. Choose Compare repaired to test it."
		                   : "Invalid repair file; previous data retained.";
		if (loaded && !model.GetEdits().Ranges.empty())
		{
			ui.First = model.GetEdits().Ranges.front().First;
			ui.Last = model.GetEdits().Ranges.front().Last;
		}
		loadDialog.ClearSelected();
	}
	if (saveDialog.HasSelected())
	{
		ui.Status = model.Save(saveDialog.GetSelected().wstring().c_str())
		                ? "Repair and original samples saved."
		                : "Could not save repair.";
		saveDialog.ClearSelected();
	}
				ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Mark & inspect"))
		{
			ImGui::Separator();
			ImGui::TextUnformatted("2. Mark the bad samples");
			DrawOverlayHint("Use the Player repair timeline row to mark a bad interval, or inspect individual samples here. Keep separate repairs small so good movement stays untouched.");
			if (ImGui::BeginTable("##player_repair_inspector_layout", 2,
								  ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
								  ImGuiTableFlags_SizingStretchSame))
			{
				ImGui::TableSetupColumn("Sample inspector", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableSetupColumn("Repair range", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableNextRow();

				// Left: inspect the original sample and its proposed replacement.
				ImGui::TableSetColumnIndex(0);
				ImGui::SeparatorText("Sample inspector");
				ImGui::Checkbox("Follow demo tick in samples", &ui.Follow);
				if (ui.Follow)
					ui.Tick = playhead;
				ImGui::SetNextItemWidth(120);
				ImGui::InputInt("Inspect sample tick", &ui.Tick);
				ui.Tick = (std::max)(0, ui.Tick);
				auto selected = model.Samples().lower_bound(ui.Tick);
				if (selected == model.Samples().end() && !model.Samples().empty())
					selected = std::prev(model.Samples().end());
				if (ImGui::Button("Previous sample"))
				{
					if (selected != model.Samples().begin())
					{
						--selected;
						ui.Tick = selected->first;
						ui.Follow = false;
					}
				}
				ImGui::SameLine();
				if (ImGui::Button("Next sample"))
				{
					if (selected != model.Samples().end())
					{
						auto next = std::next(selected);
						if (next != model.Samples().end())
						{
							selected = next;
							ui.Tick = selected->first;
							ui.Follow = false;
						}
					}
				}
				if (selected != model.Samples().end())
				{
					ImGui::Text("Sample tick %d | position %.3f %.3f %.3f | pitch/yaw %.3f %.3f",
								selected->first, selected->second.Value[0], selected->second.Value[1],
								selected->second.Value[2], selected->second.Value[3], selected->second.Value[4]);
					auto repaired = selected->second.Value;
					std::string reason;
					unsigned mask = model.Evaluate(selected->first, repaired, &reason);
					if (mask)
						ImGui::Text("Replacement: position %.3f %.3f %.3f | pitch/yaw %.3f %.3f",
									repaired[0], repaired[1], repaired[2], repaired[3], repaired[4]);
					if (!reason.empty())
						ImGui::TextWrapped("%s", reason.c_str());
					if (ImGui::Button("Use sample as repair range"))
					{
						ui.First = ui.Last = selected->first;
						ui.Follow = false;
						ui.Tick = selected->first;
					}
				}
				else
					TextSecondary("No recorded samples. Collect movement before marking repairs.");

				// Right: configure an exclusion/reconstruction range.
				ImGui::TableSetColumnIndex(1);
				ImGui::SeparatorText("Repair range");
				ImGui::BeginDisabled(MirvFix_PlayerRepairCollecting());
				ImGui::SetNextItemWidth(120);
				ImGui::InputInt("Exclude first tick", &ui.First);
				ImGui::SameLine();
				if (ImGui::Button("Start at playhead"))
					ui.First = playhead;
				ImGui::SetNextItemWidth(120);
				ImGui::InputInt("Exclude last tick", &ui.Last);
				ImGui::SameLine();
				if (ImGui::Button("End at playhead"))
					ui.Last = playhead;
				const char *channels[] = {"Position", "Eye angles", "Position + eye angles"};
				ImGui::Combo("Repair channels", &ui.Channels, channels, 3);
				ImGui::Checkbox("Smooth bounded reconstruction", &ui.Smooth);
				if (ImGui::Button("Exclude marked player samples"))
				{
					advancedfx::PlayerRepair::Range range;
					range.First = ui.First;
					range.Last = ui.Last;
					range.Mask = ui.Channels == 0 ? 7 : ui.Channels == 1 ? 24 : 31;
					range.Smooth = ui.Smooth;
					auto first = model.Samples().lower_bound(range.First);
					ui.Status = first != model.Samples().end() && first->first <= range.Last &&
									model.Exclude(range)
									? "Marked for repair. Check Ready/Blocked below, then Compare repaired."
									: "No recorded sample in range, overlapping channels, or invalid tick range.";
				}
				if (ImGui::Button("Undo player repair"))
					model.Undo(false);
				ImGui::SameLine();
				if (ImGui::Button("Redo player repair"))
					model.Undo(true);
				ImGui::EndDisabled();

				UpdatePlayerRepairReports();
				ImGui::TableNextRow();

				// Marked ranges scroll independently of sample details and range controls.
				ImGui::TableSetColumnIndex(0);
				ImGui::SeparatorText("Marked repairs");
				if (!model.GetEdits().Ranges.empty())
					DrawOverlayHint("Amber timeline spans are blocked or partly blocked; hover a span for anchor details.");
				if (ImGui::BeginChild("##player_repair_marked_ranges", ImVec2(0, 190), true))
				{
					if (model.GetEdits().Ranges.empty())
						TextSecondary("No repair ranges marked yet.");
					for (size_t i = 0; i < model.GetEdits().Ranges.size(); ++i)
					{
						const auto &range = model.GetEdits().Ranges[i];
						ImGui::PushID(int(i));
						ImGui::Text("%zu: ticks %d..%d | %s | %s", i, range.First, range.Last,
									range.Mask == 7 ? "position" : range.Mask == 24 ? "eye angles" : "both",
									range.Smooth ? "smooth" : "linear");
						ImGui::TextWrapped("%s", ui.TimelineTrack.RangeReports()[i].c_str());
						ImGui::BeginDisabled(MirvFix_PlayerRepairCollecting());
						if (ImGui::SmallButton("Use for comparison"))
						{
							ui.First = range.First;
							ui.Last = range.Last;
						}
						ImGui::SameLine();
						if (ImGui::SmallButton("Remove exclusion"))
						{
							model.RemoveRange(i);
							ImGui::EndDisabled();
							ImGui::PopID();
							break;
						}
						ImGui::EndDisabled();
						ImGui::PopID();
					}
				}
				ImGui::EndChild();

				// Protected discontinuities prevent interpolation across real jumps.
				ImGui::TableSetColumnIndex(1);
				ImGui::SeparatorText("Discontinuities");
				if (ImGui::CollapsingHeader("Advanced repair boundaries"))
				{
					DrawOverlayHint("A discontinuity protects an intentional teleport or jump. It blocks repair across that tick; it does not mark a bad sample.");
					ImGui::BeginDisabled(MirvFix_PlayerRepairCollecting());
					ImGui::SetNextItemWidth(120);
					ImGui::InputInt("Maximum bridge (ticks)", &model.MaxBridgeTicks);
					model.MaxBridgeTicks = (std::clamp)(model.MaxBridgeTicks, 1, 100000);
					ImGui::Text("Boundary tick: %d (Inspect sample tick above)", ui.Tick);
					if (ImGui::Button("Toggle discontinuity at sample"))
						model.ToggleCut(ui.Tick);
					for (int cut : model.GetEdits().Cuts)
					{
						ImGui::PushID(cut);
						ImGui::Text("Protected discontinuity at tick %d", cut);
						ImGui::SameLine();
						if (ImGui::SmallButton("Remove boundary"))
						{
							model.ToggleCut(cut);
							ImGui::PopID();
							break;
						}
						ImGui::PopID();
					}
					ImGui::EndDisabled();
				}
				ImGui::EndTable();
			}
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Compare"))
		{
			ImGui::SeparatorText("Compare playback");
ImGui::TextUnformatted("3. Compare during playback");
	if (auto range = PlayerRepairComparisonRange())
		ImGui::Text("Comparison: ticks %d..%d (starts 66 ticks earlier)", range->First, range->Last);
	DrawOverlayHint("Comparison seeks before the marked range and plays automatically. Use the same view of the sampled player for both versions.");
	bool enabled = MirvFix_PlayerRepairEnabled();
	if (ImGui::Checkbox("Apply marked player repairs", &enabled))
		MirvFix_PlayerRepairEnable(enabled);
	ImGui::Text("Repair: %s | %llu substituted updates | %llu actually changed",
	            MirvFix_PlayerRepairEnabled() ? "ON" : "OFF", MirvFix_PlayerRepairWrites(),
	            MirvFix_PlayerRepairChanged());
	if (MirvFix_PlayerRepairEnabled() && !MirvFix_PlayerRepairWrites())
		ImGui::TextWrapped(
		    "No repair updates received yet. Replay the marked interval with the sampled player present.");
	if (MirvFix_PlayerRepairEnabled() && MirvFix_PlayerRepairWrites() && !MirvFix_PlayerRepairChanged())
		ImGui::TextWrapped("Replacements so far equal the original values. No numeric repair effect yet.");
	if (ImGui::Button("Compare original from before range"))
		ComparePlayerRepair(false);
	ImGui::SameLine();
	if (ImGui::Button("Compare repaired from before range"))
		ComparePlayerRepair(true);
	DrawOverlayHint("Changing marks or switching repair ON/OFF does not rebuild past movement. Compare again after each edit. Changed updates confirm numeric substitution, not the quality of the rendered result.");
			ImGui::EndTabItem();
		}
		EndSubTabBar();
	}
	if (!ui.Status.empty())
		ImGui::TextWrapped("%s", ui.Status.c_str());
	DrawPlayerAngleDiagnostic(playhead);
	ImGui::EndTabItem();
}
static bool SceneCategoryCheckbox(const char *label, bool &value, int category, const char *hint)
{
	const auto rgb = advancedfx::SceneCache::CategoryColor(category);
	ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(rgb[0] / 255.f, rgb[1] / 255.f, rgb[2] / 255.f, 1));
	const bool changed = ImGui::Checkbox(label, &value);
	ImGui::PopStyleColor();
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("%s", hint);
	return changed;
}

static constexpr const char *SceneCategoryNames[] = {"Players",   "Projectiles", "Weapons",
                                                     "Cosmetics", "Other",       "Ragdolls",
                                                     "Gibs",      "Buildings",   "Props / objectives"};
static void SceneCategoryFilters(std::array<bool, advancedfx::SceneCache::CategoryCount> &values,
                                 const char *hint)
{
	if (ImGui::BeginTable("Category filters", 3, ImGuiTableFlags_SizingStretchSame))
	{
		for (int i = 0; i < advancedfx::SceneCache::CategoryCount; ++i)
		{
			ImGui::TableNextColumn();
			SceneCategoryCheckbox(SceneCategoryNames[i], values[i], i, hint);
		}
		ImGui::EndTable();
	}
}
static void DrawSceneCacheMenu(int playhead)
{
	std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
	ImGui::Text("%s | %zu frames | %.2f MiB", g_SceneRecord ? "Recording / armed" : "Stopped",
	            g_SceneCache.Count(), g_SceneCache.Bytes() / 1048576.0);
	if (g_SceneCache.Count() > 1)
		TextSecondary("Retained: %.2f seconds (gaps may exist)",
		                    g_SceneCache.Frames().back().DemoTime - g_SceneCache.Frames().front().DemoTime);
	if (BeginSubTabBar("##scene_cache_sections"))
	{
	if (ImGui::BeginTabItem("Capture setup"))
	{

		TextSecondary("Choose categories; checked colors match the preview.");
		if (ImGui::BeginTable("Scene capture categories", 2, ImGuiTableFlags_SizingStretchSame))
		{
			bool players = g_ScenePlayerModels;
			ImGui::TableNextColumn();
			if (SceneCategoryCheckbox("Player models", players, 0,
			                          "Full player bodies; defaults to all players. Off retains lightweight "
			                          "player bounds. Optional filtering also scopes held gear."))
				g_ScenePlayerModels = players;
			ImGui::TableNextColumn();
			SceneCategoryCheckbox("Projectiles", g_SceneProjectiles, 1,
			                      "Visible projectile models; no particle trails.");
			ImGui::TableNextColumn();
			SceneCategoryCheckbox(
			    "Weapons", g_SceneWeapons, 2,
			    "Held and dropped weapons. Loose items capture independently of player filtering.");
			ImGui::TableNextColumn();
			SceneCategoryCheckbox(
			    "Cosmetics", g_SceneCosmetics, 3,
			    "Worn and dropped cosmetics. Corpse-attached items require their host to be captured.");
			ImGui::TableNextColumn();
			SceneCategoryCheckbox("Ragdolls", g_SceneRagdolls, 5,
			                      "All visible ragdoll models; independent of player filtering.");
			ImGui::TableNextColumn();
			SceneCategoryCheckbox("Gibs", g_SceneGibs, 6,
			                      "Recognized model-based gibs; independent of player filtering.");
			ImGui::TableNextColumn();
			SceneCategoryCheckbox("Buildings", g_SceneBuildings, 7,
			                      "Sentries, dispensers, teleporters and sappers.");
			ImGui::TableNextColumn();
			SceneCategoryCheckbox("Props / objectives", g_SceneProps, 8,
			                      "Doors, payloads, intelligence and props, including brush surface meshes.");
			ImGui::EndTable();
		}
		if ((g_ScenePlayerModels || g_SceneWeapons || g_SceneCosmetics) &&
		    ImGui::TreeNode("Player filter (optional)"))
		{
			ImGui::Checkbox("Only selected players", &g_ScenePlayerFilter);
			ImGui::TextWrapped("Applies to player bodies and held gear. Other categories are independent. "
			                   "Selection belongs to the current demo.");
			if (g_ScenePlayerFilter)
			{
				static ImGuiTextFilter search;
				search.Draw("Find player");
				std::map<int, ScenePlayerSelection> shown;
				for (int index = 1; index <= Mirv_Tf2_GetMaxPlayers(); ++index)
				{
					int user;
					ScenePlayerSelection player;
					if (SceneResolvePlayer(index, user, player) && search.PassFilter(player.Name.c_str()))
						shown.emplace(user, std::move(player));
				}
				if (ImGui::Button("Select shown"))
					for (const auto &entry : shown)
						g_ScenePlayers[entry.first] = entry.second;
				ImGui::SameLine();
				if (ImGui::Button("Clear selection"))
					g_ScenePlayers.clear();
				ImGui::SameLine();
				if (ImGui::Button("Invert shown"))
					for (const auto &entry : shown)
						if (g_ScenePlayers.count(entry.first))
							g_ScenePlayers.erase(entry.first);
						else
							g_ScenePlayers.emplace(entry);
				if (ImGui::BeginChild("Scene player list", ImVec2(0, 150), true))
				{
					for (const auto &entry : shown)
					{
						ImGui::PushID(entry.first);
						bool selected = g_ScenePlayers.count(entry.first) != 0;
						std::string label =
						    entry.second.Name + " (" + std::to_string(entry.second.Index) + ")";
						if (ImGui::Checkbox(label.c_str(), &selected))
							if (selected)
								g_ScenePlayers[entry.first] = entry.second;
							else
								g_ScenePlayers.erase(entry.first);
						ImGui::PopID();
					}
				}
				ImGui::EndChild();
				ImGui::Text("%zu selected", g_ScenePlayers.size());
				if (g_ScenePlayers.empty())
					TextSecondary(
					    "No player bodies or held gear will be captured until you select players.");
			}
			ImGui::TreePop();
		}
		ImGui::Checkbox("Capture tick range", &g_SceneRangeEnabled);
		if (g_SceneRangeEnabled)
		{
			ImGui::InputInt("Capture start tick", &g_SceneRangeFirst);
			ImGui::SameLine();
			if (ImGui::Button("Start at playhead"))
				g_SceneRangeFirst = playhead;
			ImGui::InputInt("Capture end tick", &g_SceneRangeLast);
			ImGui::SameLine();
			if (ImGui::Button("End at playhead"))
				g_SceneRangeLast = playhead;
			const bool validRange = g_SceneRangeFirst >= 0 && g_SceneRangeLast >= g_SceneRangeFirst;

			if (!validRange)
				TextSecondary("Start must be nonnegative; end must be at or after start.");
			TextSecondary("Play forward from before the selected range to capture it.");
			DrawOverlayHint("Capture starts at the first observed tick in the range and stops automatically at or past its end. This does not seek or start the demo.");
		}
		const bool validRange =
		    !g_SceneRangeEnabled || (g_SceneRangeFirst >= 0 && g_SceneRangeLast >= g_SceneRangeFirst);
		ImGui::BeginDisabled(!g_SceneRecord && !validRange);
		if (ImGui::Button(g_SceneRecord ? "Stop recording" : "Start recording"))
			g_SceneRecord = !g_SceneRecord;
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Clear history"))
			SceneClearHistory();
		DrawOverlayHint("Play the actual demo forward to capture. Settings affect future frames.");
	
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem("Preview"))
	{

		DrawOverlayHint("Scrub cached history with the playhead or Right Ctrl + arrows / Home / End.");
		if (ImGui::Checkbox("Smooth cached animation", &g_SceneSmoothAnimation))
			SceneCacheFrame(false);
		bool models = g_SceneDrawModels.load();
		if (ImGui::Checkbox("Draw cached models", &models))
		{
			g_SceneDrawModels.store(models);
			++g_SceneDrawEpoch;
			SceneModelStatus(models ? "Cached model drawing enabled." : "Cached model drawing disabled.");
		}

		ImGui::Checkbox("Draw cached bounds", &g_SceneDrawing.Bounds);
		if (g_SceneDrawing.Bounds && ImGui::TreeNode("Bounding box filters"))
		{
			ImGui::PushID("Cached bounds filters");
			if (ImGui::Button("All categories"))
				g_SceneDrawing.BoundCategories.fill(true);
			ImGui::SameLine();
			if (ImGui::Button("No categories"))
				g_SceneDrawing.BoundCategories.fill(false);
			SceneCategoryFilters(g_SceneDrawing.BoundCategories, "Show bounds for this category.");
			ImGui::Checkbox("Only entities without cached meshes", &g_SceneDrawing.BoundsMissingOnly);
			ImGui::Checkbox("Only selected cached entities", &g_SceneDrawing.BoundsSelectedOnly);
			if (g_SceneDrawing.BoundsSelectedOnly)
			{
				static ImGuiTextFilter search;
				search.Draw("Find cached entity");
				if (ImGui::Button("Clear entity selection"))
					g_SceneDrawing.BoundEntities.clear();
				if (auto view = SceneCacheView())
				{
					if (ImGui::BeginChild("Bounds entity list", ImVec2(0, 180), true))
						for (const auto &entity : view->Entities)
						{
							if (!g_SceneDrawing.BoundCategories[entity.Category] ||
							    (g_SceneDrawing.BoundsMissingOnly && entity.ModelPose))
								continue;
							const std::string id = std::to_string(entity.Identity);
							std::string label = std::string(SceneCategoryNames[entity.Category]) +
							                    (entity.Category == 0 ? " | user " : " | entity ") +
							                    std::to_string(entity.Category == 0 ? entity.Identity
							                                                        : entity.Identity & 4095);
							if (entity.ModelPose)
								label += " | " + entity.ModelPose->ModelInfo->Name;
							if (!search.PassFilter(label.c_str()))
								continue;
							ImGui::PushID(id.c_str());
							bool selected = g_SceneDrawing.BoundEntities.count(entity.Identity) != 0;
							if (ImGui::Checkbox(label.c_str(), &selected))
								if (selected)
									g_SceneDrawing.BoundEntities.insert(entity.Identity);
								else
									g_SceneDrawing.BoundEntities.erase(entity.Identity);
							if (ImGui::IsItemHovered())
							{
								const auto corners = advancedfx::SceneCache::BoundsCorners(entity);
								ImGui::SetTooltip("Stable identity: %s\nBounds center: %.1f %.1f %.1f",
								                  id.c_str(), (corners[0][0] + corners[7][0]) * .5,
								                  (corners[0][1] + corners[7][1]) * .5,
								                  (corners[0][2] + corners[7][2]) * .5);
							}
							ImGui::PopID();
						}
					ImGui::EndChild();
				}
				else
					TextSecondary("Enable cached preview to list entities at the cursor.");
				ImGui::Text("%zu selected", g_SceneDrawing.BoundEntities.size());
				TextSecondary("Entity selections are tied to this cache session.");
				DrawOverlayHint("Selections clear with cache history. Bounds do not restore enabled next session while this individual entity filter is in use.");
			}
			ImGui::PopID();
			ImGui::TreePop();
		}

		ImGui::Checkbox("Movement trails", &g_SceneDrawing.Trails);
		if (g_SceneDrawing.Trails)
		{
			double seconds = g_SceneDrawing.TrailSeconds;
			if (ImGui::InputDouble("Trail duration (seconds)", &seconds, 0, 0, "%.2f") &&
			    std::isfinite(seconds) && seconds >= .05 && seconds <= 30)
				g_SceneDrawing.TrailSeconds = seconds;
			if (ImGui::TreeNode("Trail categories"))
			{
				ImGui::PushID("Scene trail categories");
				if (ImGui::Button("All"))
					g_SceneDrawing.TrailCategories.fill(true);
				ImGui::SameLine();
				if (ImGui::Button("None"))
					g_SceneDrawing.TrailCategories.fill(false);
				SceneCategoryFilters(g_SceneDrawing.TrailCategories,
				                     "Draw retained movement for this category.");
				ImGui::PopID();
				ImGui::TreePop();
			}
			TextSecondary("Trails show recent retained movement before the cached cursor.");
			DrawOverlayHint("Trails fade with age. Missing samples, teleports and identity changes break the trail.");
		}
		TextSecondary("Visual preview only; live models remain visible.");
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("Brush wireframes require readable BSP geometry. Bounds are independent of "
			                  "Show path.\nParticles, audio and simulation are not cached.");

		if (g_ScenePreview && !SceneCacheView())
			TextSecondary("No recorded coverage at this playhead.");
	
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem("Memory"))
	{

		int budget = int(SceneCacheBudgetBytes() / 1048576);
		if (ImGui::InputInt("Scene budget MiB", &budget))
		{
			budget = std::clamp(budget, 1, 1024);
			SetSceneCacheBudgetBytes(size_t(budget) * 1048576);
			SceneCacheFrame(false);
		}
		ImGui::TextWrapped(
		    "Oldest frames are evicted at the budget. More categories and longer captures need more memory.");
		const double observedSpan = g_SceneCaptureLastTime - g_SceneCaptureFirstTime;
		if (g_SceneCaptureFrames > 1 && observedSpan > 0)
		{
			const double growth = g_SceneCache.AllocatedBytes() / (observedSpan + SceneTickInterval());
			if (growth > 0)
			{
				ImGui::Text("Observed growth: %.2f MiB/s | budget fits roughly %.1f seconds",
				            growth / 1048576.0, SceneCacheBudgetBytes() / growth);
				if (g_SceneRangeEnabled && g_SceneRangeFirst >= 0 && g_SceneRangeLast >= g_SceneRangeFirst)
					ImGui::Text("Range payload estimate: %.2f MiB",
					            (double(g_SceneRangeLast) - g_SceneRangeFirst + 1) * SceneTickInterval() *
					                growth / 1048576.0);
				DrawOverlayHint("Estimate from observed capture; scene activity changes memory needs.");
			}
		}
		else
			TextSecondary("Record a short sample to estimate memory for longer captures.");
	
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem("Diagnostics"))
	{

		ImGui::Text("Pose captures: %llu | Unavailable: %llu", g_ScenePoseCaptured, g_ScenePoseFailures);
		ImGui::Text("Capture ms: last %.3f | mean %.3f | peak %.3f (%llu frames)", g_SceneCaptureMs,
		            g_SceneCaptureFrames ? g_SceneCaptureTotalMs / g_SceneCaptureFrames : 0,
		            g_SceneCapturePeakMs, g_SceneCaptureFrames);
		if (auto view = SceneCacheView())
			ImGui::Text("Recorded tracking cameras at cursor: %zu", view->Cameras.size());
		ImGui::TextWrapped("Tracking cameras must exist before recording. Camera setting edits invalidate "
						   "their old samples; renaming cameras and editing clips do not.");
		ImGui::Text("Unique retained poses: %zu | Unchanged poses reused: %zu", g_SceneCache.PoseCount(),
		            g_SceneCache.ReusedPoses());
		unsigned pending = 0, peak = 0;
		Mirv_Tf2_SceneRenderStatus(pending, peak);
		ImGui::Text("Pending cached draws: %u (peak %u)", pending, peak);
		if (!SceneCanDrawModels())
			TextSecondary("Cached model drawing suspended during focus/device recovery.");
		if (ImGui::TreeNode("Animation diagnostics"))
		{
			ImGui::Text("Cached tick %.3f", g_SceneCursor / SceneTickInterval());
			if (auto view = SceneCacheView())
			{
				for (const auto &entity : view->Entities)
					ImGui::TextWrapped("%s", SceneAnimationSummary(entity).c_str());
			}
			else
				TextSecondary("Enable cached preview at a recorded interval.");
			ImGui::TreePop();
		}
		ImGui::TextWrapped("%s", g_ScenePoseStatus.c_str());
		if (g_ScenePreview)
			if (auto status = std::atomic_load(&g_SceneModelStatus))
				ImGui::TextWrapped("%s", status->c_str());
	
		ImGui::EndTabItem();
	}
		EndSubTabBar();
	}
	TextSecondary("Console: mirv_cache help");
}

static int g_CinematicFileAction = 0;
static bool g_RequestClearProjectContentsPopup = false;
static std::string g_CinematicFileStatus;
static bool g_ShowProjectImportNotification = false;
static std::string g_ProjectImportSummary;
static std::string g_CinematicBakeSource;
static int g_CinematicBakeBegin = 0, g_CinematicBakeEnd = 100;
static double g_CinematicBakeStep = 1.0 / 66;
// Bake ranges follow recorded tick/client pairs; a paused or shifted client clock need not have a constant
// offset.
static bool CinematicClock(double value, bool clientToDemo, double &mapped, bool useCache = true)
{
	if (!std::isfinite(value))
		return false;
	if (useCache)
	{
		// SceneCacheFrame mutates this deque under the same mutex. Keep the cache
		// interpolation read inside that lock, but release it before querying the
		// Source/demo clock fallback below.
		std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
		const auto &frames = g_SceneCache.Frames();
		if (!frames.empty())
		{
			const advancedfx::SceneCache::Frame *nearest = &frames.front();
			auto x = [&](const auto &f) { return clientToDemo ? f.ClientTime : f.DemoTime; };
			auto y = [&](const auto &f) { return clientToDemo ? f.DemoTime : f.ClientTime; };
			for (size_t i = 0; i < frames.size(); ++i)
			{
				const auto &a = frames[i];
				if (std::abs(x(a) - value) < 1e-9)
				{
					mapped = y(a);
					return true;
				}
				if (std::abs(x(a) - value) < std::abs(x(*nearest) - value))
					nearest = &a;
				if (i + 1 < frames.size())
				{
					const auto &b = frames[i + 1];
					if (x(a) < value && value < x(b))
					{
						mapped = y(a) + (value - x(a)) / (x(b) - x(a)) * (y(b) - y(a));
						return std::isfinite(mapped);
					}
				}
			}
			mapped = y(*nearest) + value - x(*nearest);
			return std::isfinite(mapped);
		}
	}
	double demo = 0;
	if (!GetCurrentDemoTime(demo))
		return false;
	const double now = g_MirvTime.GetTime();
	mapped = clientToDemo ? value - now + demo : value + now - demo;
	return std::isfinite(mapped);
}
static void DrawCinematicFiles()
{
	static ImGui::FileBrowser dialog(ImGuiFileBrowserFlags_CloseOnEsc | ImGuiFileBrowserFlags_EditPathString |
									 ImGuiFileBrowserFlags_EnterNewFilename |
									 ImGuiFileBrowserFlags_CreateNewDir);
	static int action = 0;
	static std::string source;
	static double begin = 0, end = 0, step = 0;
	if (g_CinematicFileAction)
	{
		action = g_CinematicFileAction;
		g_CinematicFileAction = 0;
		dialog.SetTitle(action == 1							  ? "Save camera project"
						: action == 2						  ? "Open camera project"
						: g_CinematicBakeSource == "sequence" ? "Bake camera sequence"
															  : "Bake selected camera");
		dialog.SetTypeFilters({action == 3 ? ".xml" : ".hlae"});
		dialog.SetInputName(
			action == 3 ? (g_CinematicBakeSource == "sequence" ? "baked-sequence.xml" : "baked-camera.xml")
						: "camera-project.hlae");
		if (action == 3)
		{
			double demo = 0;
			bool mapped = GetCurrentDemoTime(demo);
			double now = EditingClientTime(g_MirvTime.GetTime());
			const auto scene = GetSceneCacheTimelineSnapshot();
			if (scene.Preview)
			{
				demo = scene.Cursor;
				mapped = scene.HasFrames;
			}
			const double interval = SceneTickInterval();
			if (!mapped || interval <= 0 || g_CinematicBakeBegin < 0 || g_CinematicBakeBegin >= g_CinematicBakeEnd)
			{
				g_DocumentStatus = "Choose a valid demo tick range before baking.";
				action = 0;
				return;
			}
			if (!CinematicClock(g_CinematicBakeBegin * interval, false, begin) ||
				!CinematicClock(g_CinematicBakeEnd * interval, false, end))
			{
				g_DocumentStatus = "Bake tick/client mapping unavailable.";
				action = 0;
				return;
			}
			step = g_CinematicBakeStep;
			source = g_CinematicBakeSource;
		}
		dialog.Open();
	}
	dialog.Display();
	if (dialog.HasSelected())
	{
		auto file = dialog.GetSelected().wstring();
		bool ok = action == 1	? MirvCam_SaveProject(file.c_str())
				  : action == 2 ? MirvCam_LoadProject(file.c_str())
								: MirvCam_Bake(file.c_str(), source.c_str(), begin, end, step);
		g_DocumentStatus = ok ? (action == 2 ? "Camera project loaded; playback and commands are disabled."
											 : "Camera project saved.")
							  : "Camera project operation failed; check the file, range, source and cached "
								"coverage. Custom aim calculations cannot be saved.";
		if (action == 3)
			g_DocumentStatus = MirvCam_BakeStatus();
		if (ok && action == 2)
		{
			const auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
			g_ProjectImportSummary =
				std::to_string(MirvCam_Cameras().size()) + " cameras, " +
				std::to_string(paths.GetUserPathCount()) + " campaths, " +
				std::to_string(MirvCam_Modifiers().size()) + " effects, " +
				std::to_string(MirvCam_Clips().size()) + " camera clips, " +
				std::to_string(MirvCam_SequenceModifiers().size()) + " sequence adjustments and " +
				std::to_string(g_CommandSystem.GetTickMarkers().size()) + " command markers.";
			g_ShowProjectImportNotification = true;
		}
		g_CinematicFileStatus = g_DocumentStatus;
		dialog.ClearSelected();
	}
}
static void DrawCinematicFileButtons()
{
	if (ImGui::Button("Save camera project..."))
		g_CinematicFileAction = 1;
	ImGui::SameLine();
	if (ImGui::Button("Open camera project..."))
		g_CinematicFileAction = 2;
	if (!g_CinematicFileStatus.empty())
		ImGui::TextWrapped("%s", g_CinematicFileStatus.c_str());
}
static void RequestOpenCampath(bool all)
{
	g_ShowProjectWindow = true;
	g_FocusCampathFiles = true;
	g_OpenAll = all;
	s_campathOpenDialog.SetTitle(all ? "Open collection" : "Open path");
	s_campathOpenDialog.Open();
}
static void RequestSaveCampath(bool all, bool saveAs)
{
	g_ShowProjectWindow = true;
	g_FocusCampathFiles = true;
	g_SaveAll = all;
	g_ExportClassic = false;
	const auto &file = all
		? g_Hook_VClient_RenderView.m_CamPaths.GetCollectionFileName()
		: g_Hook_VClient_RenderView.m_CamPaths.GetFileName();
	if (!saveAs && !file.empty())
	{
		SaveDocument(file.c_str(), all);
		return;
	}
	s_campathSaveDialog.SetTitle(all ? "Save collection" : (saveAs ? "Save path as" : "Save path"));
	s_campathSaveDialog.Open();
}
static void RequestExportClassicCampath()
{
	g_ShowProjectWindow = true;
	g_FocusCampathFiles = true;
	g_SaveAll = false;
	g_ExportClassic = true;
	s_campathSaveDialog.SetInputName("campath-classic.xml");
	s_campathSaveDialog.SetTitle("Export classic sampled path");
	s_campathSaveDialog.Open();
}
static void DrawCinematicBakeControls(const std::string &source)
{
	const bool sequence = source == "sequence";
	if (g_FocusCinematicBakePanel == source)
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
		g_FocusCinematicBakePanel.clear();
	}
	if (!ImGui::CollapsingHeader(sequence ? "Export sequence as classic campath"
										  : "Export selected camera as classic campath"))
		return;
	// Each source keeps its own range, including when both export panels are open.
	struct BakeSettings
	{
		int Begin = 0, End = 100;
		double Step = 1.0 / 66;
		bool Initialized = false, CustomRange = false;
		double SourceBegin = 0, SourceEnd = 0;
	};
	static std::map<std::string, BakeSettings> settings;
	auto &values = settings[source];
	ImGui::PushID(source.c_str());
	const auto clips = MirvCam_Clips();
	double sourceBegin = 0, sourceEnd = 0;
	if (sequence && !clips.empty())
	{
		sourceBegin = (std::min)(clips.front().Time, clips.size() > 1
			? clips[1].TransitionStart() : clips.front().Time);
		sourceEnd = (std::max)(clips.back().Time, clips.back().TransitionStart() + clips.back().Blend);
		if (clips.back().Campath)
		{
			auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
			for (size_t i = 0; i < paths.GetCount(); ++i)
				if (paths.GetId(i) == clips.back().Target)
					if (auto path = paths.GetPath(i))
						if (path->GetSize())
							sourceEnd = (std::max)(sourceEnd, path->GetOffset() + path->GetUpperBound());
		}
  for (const auto &m : MirvCam_SequenceModifiers())
  {sourceBegin = (std::min)(sourceBegin, m.Begin); sourceEnd = (std::max)(sourceEnd, m.End);}
	}
	auto range = [&]
	{
		double demo = 0;
		bool mapped = GetCurrentDemoTime(demo);
		double now = EditingClientTime(g_MirvTime.GetTime());
		const auto scene = GetSceneCacheTimelineSnapshot();
		if (scene.Preview)
		{
			demo = scene.Cursor;
			mapped = scene.HasFrames;
		}
		const double interval = SceneTickInterval();
		if (!mapped || interval <= 0)
			return;
		double first = now, last = now + 1;
		if (sequence && !clips.empty())
		{
			first = sourceBegin;
			last = (std::max)(sourceEnd, first + interval);
		}
		else if (scene.HasFrames)
		{
			first = scene.FirstClientTime;
			last = scene.LastClientTime;
		}
		double firstDemo = 0, lastDemo = 0;
		if (!CinematicClock(first, true, firstDemo) || !CinematicClock(last, true, lastDemo))
			return;
		values.Begin = (std::max)(0, int(std::floor(firstDemo / interval)));
		values.End = (std::max)(values.Begin + 1, int(std::ceil(lastDemo / interval)));
		values.Step = interval;
		values.SourceBegin = sourceBegin;
		values.SourceEnd = sourceEnd;
	};
	if (!values.Initialized)
	{
		values.Initialized = true;
		range();
	}
	else if (sequence && !values.CustomRange &&
			 (values.SourceBegin != sourceBegin || values.SourceEnd != sourceEnd))
	{
		const double step = values.Step;
		range();
		values.Step = step;
	}
	if (ImGui::Button(sequence ? "Use sequence range" : "Use cached range"))
	{
		values.CustomRange = false;
		range();
	}
	ImGui::TextWrapped("%s", sequence
								 ? "Source: whole camera sequence, including transitions."
								 : "Source: selected camera only, without sequence clips or transitions.");
	values.CustomRange |= ImGui::InputInt("Bake start tick", &values.Begin);
	values.CustomRange |= ImGui::InputInt("Bake end tick", &values.End);
	ImGui::InputDouble("Bake step (seconds)", &values.Step, 0, 0, "%.6f");
	TextSecondary("Tracking bake quality depends on recorded camera samples.");
	DrawOverlayHint("When camera samples are available they preserve observed tracking; otherwise cached targeting is unsmoothed. Hard cuts use one-microsecond transitions. Export does not include commands or procedural bindings.");
	if (ImGui::Button(sequence ? "Bake sequence..." : "Bake selected camera..."))
	{
		g_CinematicBakeBegin = values.Begin;
		g_CinematicBakeEnd = values.End;
		g_CinematicBakeStep = values.Step;
		g_CinematicBakeSource = source;
		g_CinematicFileAction = 3;
	}
	ImGui::PopID();
}
static void DrawCommandFiles()
{
	auto &state = GetSequencerTimeline();
	static ImGui::FileBrowser loadDialog(ImGuiFileBrowserFlags_CloseOnEsc |
	                                     ImGuiFileBrowserFlags_EditPathString);
	static ImGui::FileBrowser saveDialog(
	    ImGuiFileBrowserFlags_CloseOnEsc | ImGuiFileBrowserFlags_EditPathString |
	    ImGuiFileBrowserFlags_EnterNewFilename | ImGuiFileBrowserFlags_CreateNewDir);
		if (ImGui::Button("Load command track"))
		{
			loadDialog.SetTitle("Load command track");
			loadDialog.SetTypeFilters({".xml"});
			loadDialog.Open();
		}
		ImGui::SameLine();
		if (ImGui::Button("Save command track"))
		{
			saveDialog.SetTitle("Save command track");
			saveDialog.SetTypeFilters({".xml"});
			if (!state.Index.File.empty())
			{
				saveDialog.SetDirectory(state.Index.File.parent_path());
				saveDialog.SetInputName(state.Index.File.stem().u8string() + ".commands.xml");
			}
			else if (!state.CommandsFile.empty())
				saveDialog.SetInputName(state.CommandsFile.filename().u8string());
			saveDialog.Open();
		}
		loadDialog.Display();
		saveDialog.Display();
		if (loadDialog.HasSelected())
		{
			auto file = loadDialog.GetSelected();
			bool ok = g_CommandSystem.LoadTickMarkers(file.wstring().c_str());
			state.Status = ok ? "Command track loaded; execution is disabled."
			                  : "Could not load command track; execution is disabled.";
			if (ok)
			{
				state.CommandsFile = file;
				state.SelectedCommand = 0;
				CancelCommandMarkerDrag();
			}
			loadDialog.ClearSelected();
		}
		if (saveDialog.HasSelected())
		{
			auto file = saveDialog.GetSelected();
			bool ok = g_CommandSystem.SaveTickMarkers(file.wstring().c_str());
			state.Status = ok ? "Command track saved." : "Could not save command track.";
			if (ok)
				state.CommandsFile = file;
			saveDialog.ClearSelected();
		}
}
static void DrawCameraClipsPanel();
static void DrawCameraModifierLibrary(bool showHeader);
static void DrawSequenceModifierPanel(bool mapping, double demo, double interval, bool showHeader);
// The Demo Library panel remains in this translation unit for now because it
// shares private overlay state and Sequencer actions. Its persistence, search,
// bookmarks, and collection UI are isolated here as a first decomposition step.

// Demo Library implementation is compiled in CameraOverlayDemoLibrary.cpp.

static void DrawCurrentDemoEventsPanel(int playhead)
{
	ApplyDemoLibraryOverlaySettings(MakeDemoLibraryOverlayContext());
	auto &state = GetSequencerTimeline();
	static ImGui::FileBrowser indexDialog(ImGuiFileBrowserFlags_CloseOnEsc |
										  ImGuiFileBrowserFlags_EditPathString);

		state.FocusEvents = false;
		if (ImGui::Button("Index demo events"))
		{
			indexDialog.SetTitle("Index demo events");
			indexDialog.SetTypeFilters({".dem"});
			if (!g_OverlayPaths.demoDir.empty())
				indexDialog.SetDirectory(g_OverlayPaths.demoDir);
			indexDialog.Open();
		}
		if (state.Worker.valid())
		{
			ImGui::SameLine();
			if (ImGui::Button("Cancel indexing"))
			{
				state.Pending.clear();
				state.Cancel->store(true);
			}
			ImGui::ProgressBar(state.Progress->load());
		}
		indexDialog.Display();
		if (indexDialog.HasSelected())
		{
			StartTimelineIndex(indexDialog.GetSelected());
			indexDialog.ClearSelected();
		}
		if (!state.Index.File.empty())
			ImGui::TextWrapped("Demo: %s", state.Index.File.u8string().c_str());
		else
			TextSecondary("No demo indexed. Open a demo or choose Index demo events.");
		if (!state.Index.Error.empty())
			ImGui::TextWrapped("Index failed: %s", state.Index.Error.c_str());
		else if (state.Index.EntityStateParsed)
		{
			TextSecondary("Network state: %u classes, %u entity changes, %u players tracked; %u derived events (%u merged, %u dropped).",
				state.Index.EntityServerClassCount, state.Index.EntityChangeCount, state.Index.EntityPlayerCount,
				state.Index.EntityDerivedEventCount, state.Index.EntityDerivedEventMerged,
				state.Index.EntityDerivedEventDropped);
			TextSecondary("Temporary-entity and sound decoding disabled; %u state-reader warnings.",
				state.Index.EntitySubdecodeErrors);
			if (state.Index.EntityUnmappedPropertyChanges > 0)
			{
				const std::string unmappedPropertiesLabel = "Uninterpreted network properties (" +
					std::to_string(state.Index.EntityUnmappedPropertyChanges) + " changes)";
				if (ImGui::TreeNode(unmappedPropertiesLabel.c_str()))
				{
					for (const auto &property : state.Index.EntityUnmappedProperties)
						TextSecondary("%s: %u", property.Name.c_str(), property.ChangeCount);
					ImGui::TreePop();
				}
			}
		}
		else if (state.Index.EntityStateError == advancedfx::DemoTimeline::NetworkReconstructionDisabledMessage)
			TextSecondary("Network reconstruction is disabled by the indexing profile; this index contains native game events only.");
		else if (!state.Index.EntityStateError.empty())
			ImGui::TextWrapped("Network entity state unavailable: %s", state.Index.EntityStateError.c_str());
		ImGui::Checkbox("Automatically index opened demos", &state.AutoIndex);
		ImGui::SetNextItemWidth(140);
		ImGui::InputInt("Event lead-in (ticks)", &state.EventLeadTicks);
		state.EventLeadTicks = (std::max)(0, state.EventLeadTicks);
		if (!state.Status.empty())
			ImGui::TextWrapped("%s", state.Status.c_str());
        std::filesystem::path bookmarkFile = state.Index.File;
        bool bookmarkPlaybackActive = TimelineMatchesDemo(MakeDemoLibraryOverlayContext());
        if (g_VEngineClient && g_VEngineClient->IsPlayingDemo() && !state.PlaybackFile.empty())
        {
            bookmarkFile = state.PlaybackFile;
            bookmarkPlaybackActive = true;
        }
        if (!bookmarkFile.empty())
        {
            int bookmarkPlayhead = 0;
            if (bookmarkPlaybackActive) GetCurrentDemoTick(bookmarkPlayhead);
            DrawDemoBookmarkEditor(MakeDemoLibraryOverlayContext(), bookmarkFile, "Demo bookmarks", bookmarkPlayhead,
                                   bookmarkPlaybackActive, false);
        }
		const char *labels[] = {"Status effects", "Rounds", "Objectives", "Players", "Buildings",
		                        "Combat", "Deaths", "Support", "Movement", "Special", "Other / unclassified"};

		if (ImGui::BeginTable("##current_demo_event_categories", 2, ImGuiTableFlags_SizingStretchProp))
		{
			for (int i = 0; i < advancedfx::DemoTimeline::CategoryCount; ++i)
			{
				ImGui::TableNextColumn();
				state.FilterDirty |= ImGui::Checkbox(labels[i], &state.Categories[i]);
			}
			ImGui::EndTable();
		}
		state.FilterDirty |= ImGui::Checkbox("Recorder deaths only", &state.RecorderOnly);
		state.FilterDirty |= DemoLibraryEventAutocomplete("Find event / player / weapon", state.Search,
		    sizeof(state.Search), state.Index.EventTypes, "events_tab_event_suggestions");
		state.FilterDirty |= DemoLibraryStringAutocomplete("Status effect", state.EventCondition,
		    sizeof(state.EventCondition), state.Index.ConditionValues, "events_tab_condition_suggestions");
		if (DrawDemoLibraryPersistentTreeNode(MakeDemoLibraryOverlayContext(), "Death, player and moment filters",
		        g_OverlayPaths.demoLibrary.EventsTabAdvancedFiltersOpen))
		{
			state.FilterDirty |= ImGui::Combo("Attacker class", &state.EventAttackerClass,
				g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
			state.FilterDirty |= ImGui::Combo("Victim class", &state.EventVictimClass,
				g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
			state.FilterDirty |= ImGui::Combo("Assister class", &state.EventAssisterClass,
				g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
			state.FilterDirty |= ImGui::Combo("Attacker team", &state.EventAttackerTeam,
				g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));
			state.FilterDirty |= ImGui::Combo("Victim team", &state.EventVictimTeam,
				g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));
			state.FilterDirty |= ImGui::Combo("Assister team", &state.EventAssisterTeam,
				g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));
			state.FilterDirty |= ImGui::Combo("Damage source", &state.EventDeathCause,
				g_DemoDeathCauseLabels, IM_ARRAYSIZE(g_DemoDeathCauseLabels));
			state.FilterDirty |= ImGui::Combo("Critical status", &state.EventDeathCritical,
				g_DemoDeathCriticalLabels, IM_ARRAYSIZE(g_DemoDeathCriticalLabels));
			state.FilterDirty |= ImGui::Combo("Kill method", &state.EventSpecialKill,
				g_DemoSpecialKillLabels, IM_ARRAYSIZE(g_DemoSpecialKillLabels));
			if (ImGui::Combo("Gameplay moment", &state.EventMoment,
				g_DemoMomentLabels, IM_ARRAYSIZE(g_DemoMomentLabels)))
			{
				if (state.EventMoment != 1) state.EventMedigunType = 0;
				if (state.EventMoment != 2) state.EventAirshotsOnly = false;
				state.FilterDirty = true;
			}
			if (state.EventMoment == 1)
				state.FilterDirty |= ImGui::Combo("Medigun type", &state.EventMedigunType,
					g_DemoMedigunTypeLabels, IM_ARRAYSIZE(g_DemoMedigunTypeLabels));
			else if (state.EventMoment == 2)
				state.FilterDirty |= ImGui::Checkbox("Airshots only", &state.EventAirshotsOnly);
			state.FilterDirty |= ImGui::InputText("Player name (event actor / cappers)", state.EventPlayerName,
				sizeof(state.EventPlayerName));
			state.FilterDirty |= ImGui::InputText("Attacker name", state.EventAttackerName,
				sizeof(state.EventAttackerName));
			state.FilterDirty |= ImGui::InputText("Victim name", state.EventVictimName,
				sizeof(state.EventVictimName));
			state.FilterDirty |= ImGui::InputText("Assister name", state.EventAssisterName,
				sizeof(state.EventAssisterName));
			state.FilterDirty |= ImGui::Combo("Player class (event actor)", &state.EventPlayerClass,
				g_DemoClassLabels, IM_ARRAYSIZE(g_DemoClassLabels));
			state.FilterDirty |= ImGui::Combo("Player team (event actor)", &state.EventPlayerTeam,
				g_DemoTeamLabels, IM_ARRAYSIZE(g_DemoTeamLabels));
			if (ImGui::SmallButton("Reset player and kill filters"))
			{
				state.EventAttackerClass = state.EventVictimClass = state.EventAssisterClass = 0;
				state.EventAttackerTeam = state.EventVictimTeam = state.EventAssisterTeam = 0;
				state.EventSpecialKill = state.EventMoment = 0;
				state.EventDeathCause = state.EventDeathCritical = state.EventMedigunType = 0;
				state.EventAirshotsOnly = false;
				state.EventCondition[0] = 0;
				state.EventPlayerClass = state.EventPlayerTeam = 0;
				state.EventPlayerName[0] = state.EventAttackerName[0] = 0;
				state.EventVictimName[0] = state.EventAssisterName[0] = 0;
				state.FilterDirty = true;
			}
			TextSecondary("Classes and teams may be unknown before a player first spawns in the demo.");
			TextSecondary("Gameplay moments are shown only when the demo contains enough evidence to classify them.");
			ImGui::TreePop();
		}
		FilterTimelineEvents();
		ImGui::Text("%zu matching events", state.Filtered.size());
		int reference = state.SelectedTick >= 0 ? state.SelectedTick : playhead;
		if (ImGui::Button("Previous event"))
			for (auto i = state.Filtered.rbegin(); i != state.Filtered.rend(); ++i)
				if (state.Index.Events[*i].Tick < reference)
				{
					state.SelectedTick = state.Index.Events[*i].Tick;
					break;
				}
		ImGui::SameLine();
		if (ImGui::Button("Next event"))
			for (auto i : state.Filtered)
				if (state.Index.Events[i].Tick > reference)
				{
					state.SelectedTick = state.Index.Events[i].Tick;
					break;
				}
		ImGui::SameLine();
		ImGui::BeginDisabled(state.SelectedTick < 0 || !TimelineMatchesDemo(MakeDemoLibraryOverlayContext()));
		if (ImGui::Button("Seek to event"))
			Afx_GotoDemoTick(EventSeekTick(state.SelectedTick));
		ImGui::EndDisabled();
		if (!state.Index.File.empty() && !TimelineMatchesDemo(MakeDemoLibraryOverlayContext()))
			DrawOverlayHint("Seeking requires a playing demo with the indexed map and tick count.");
		if (state.SelectedTick >= 0)
		{
			ImGui::Text("All events at tick %d (%.3f s)", state.SelectedTick,
			            state.SelectedTick * state.Index.Interval);
			auto first = std::lower_bound(
			    state.Index.Events.begin(), state.Index.Events.end(), state.SelectedTick,
			    [](const advancedfx::DemoTimeline::Event &e, int tick) { return e.Tick < tick; });
			for (auto i = first; i != state.Index.Events.end() && i->Tick == state.SelectedTick; ++i)
			{
				ImGui::PushID(int(i - state.Index.Events.begin()));
				const std::string displaySummary = advancedfx::DemoTimeline::DisplaySummary(*i);
				ImGui::TextWrapped("%s%s", i->RecorderDeath ? "[Recorder died] " : "", displaySummary.c_str());
				if (ImGui::TreeNode(i->Name.c_str()))
				{
					if (!i->Fields.empty() && ImGui::TreeNode("Recorded game-event fields"))
					{
						for (const auto &field : i->Fields)
							ImGui::TextWrapped("%s: %s", field.first.c_str(), field.second.c_str());
						ImGui::TreePop();
					}
					bool hasContext = false;
					bool hasInterpretation = false;
					for (const auto &field : i->EnrichedFields)
					{
						if (field.Layer == advancedfx::DemoTimeline::FieldLayer::Context) hasContext = true;
						else hasInterpretation = true;
					}
					if (hasContext && ImGui::TreeNode("Reconstructed context"))
					{
						for (const auto &field : i->EnrichedFields)
							if (field.Layer == advancedfx::DemoTimeline::FieldLayer::Context)
								ImGui::TextWrapped("%s: %s", field.Name.c_str(), field.Value.c_str());
						ImGui::TreePop();
					}
					if (hasInterpretation && ImGui::TreeNode("Interpretation and evidence"))
					{
						for (const auto &field : i->EnrichedFields)
							if (field.Layer == advancedfx::DemoTimeline::FieldLayer::Derived)
								ImGui::TextWrapped("%s: %s", field.Name.c_str(), field.Value.c_str());
						ImGui::TreePop();
					}
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
		}
}

static void DrawSharedCameraClipInspectorContents()
{
	auto &draft = GetCameraClipEditorDraft();
	auto &loaded = draft.Loaded;
	auto &tick = draft.Tick;
	auto &blend = draft.Blend;
	auto &transitionOffset = draft.TransitionOffset;
	auto &blendCurve = draft.BlendCurve;
	auto &rotationCurve = draft.RotationCurve;
	auto &fovCurve = draft.FovCurve;
	auto &freezeOutgoing = draft.FreezeOutgoing;
	auto &curvedPath = draft.CurvedPath;
	auto &handleOut = draft.HandleOut;
	auto &handleIn = draft.HandleIn;
	auto &campath = draft.Campath;
	auto &target = draft.Target;
	auto &loadedValue = draft.LoadedValue;
	auto &gesture = draft.Gesture;
	auto &loadedTick = draft.LoadedTick;
	auto &musicalDraftDemo = draft.MusicalDraftDemo;
	auto &clipStatus = draft.Status;
	bool textEditing = false;
	if (!ImGui::IsMouseDown(0)) gesture = 0;
	double demo = 0;
	bool mapping = GetCurrentDemoTime(demo);
	const auto scene = GetSceneCacheTimelineSnapshot();
	if (scene.Preview) { demo = scene.Cursor; mapping = scene.HasFrames; }
	const double interval = SceneTickInterval();
	mapping = mapping && std::isfinite(interval) && interval > 0;
	if (MirvCam_SequencePreviewActive()) {
		double mapped=0;
		if (CinematicClock(MirvCam_SequencePreviewTime(),true,mapped,SceneCachePreviewActive())) demo=mapped;
		else mapping=false;
	} else if (MirvCampathPreview_IsActive()) {
		double mapped=0;
		if (CinematicClock(MirvCampathPreview_GetTime()+g_Hook_VClient_RenderView.m_CamPath.GetOffset(),true,mapped,SceneCachePreviewActive())) demo=mapped;
		else mapping=false;
	}
	if (!draft.TargetInitialized) {
		target = g_Hook_VClient_RenderView.m_CamPaths.GetId(g_Hook_VClient_RenderView.m_CamPaths.GetActive());
		draft.TargetInitialized = true;
	}
	auto clips = MirvCam_Clips();
	auto found = std::find_if(clips.begin(), clips.end(), [](const auto &c) { return c.Id == g_SelectedCameraClip; });
	// Reload the shared Inspector draft when selection changes. Without this
	// synchronization, an unrelated edit on the newly selected clip can write
	// the previous clip's camera source/target back into the project.
	if (found != clips.end() && mapping &&
		(loaded != g_SelectedCameraClip || found->Time != loadedValue.Time ||
		 found->Blend != loadedValue.Blend || found->BlendCurve != loadedValue.BlendCurve ||
		 found->TransitionOffset != loadedValue.TransitionOffset ||
		 found->RotationCurve != loadedValue.RotationCurve || found->FovCurve != loadedValue.FovCurve ||
		 found->FreezeOutgoing != loadedValue.FreezeOutgoing || found->CurvedPath != loadedValue.CurvedPath ||
		 found->HandleOut != loadedValue.HandleOut || found->HandleIn != loadedValue.HandleIn ||
		 found->Target != loadedValue.Target || found->Campath != loadedValue.Campath))
	{
		loadedValue = *found;
		loaded = g_SelectedCameraClip;
		musicalDraftDemo = -1.;
		gesture = 0;
		double clipDemo = 0;
		CinematicClock(found->Time, true, clipDemo, SceneCachePreviewActive());
		tick = loadedTick = (std::max)(0, int(llround(clipDemo / interval)));
		blend = found->Blend;
		transitionOffset = found->TransitionOffset;
		blendCurve = found->BlendCurve;
		rotationCurve = found->RotationCurve;
		fovCurve = found->FovCurve;
		freezeOutgoing = found->FreezeOutgoing;
		curvedPath = found->CurvedPath;
		handleOut = found->HandleOut;
		handleIn = found->HandleIn;
		campath = found->Campath;
		target = found->Target;
	}
	if (found == clips.end()) TextSecondary("Choose a camera clip from the Sequencer list, or create one at the playhead.");
	ImGui::BeginChild("##shared_camera_clip_inspector", ImVec2(0, 0), false);
	ImGui::SeparatorText("Edit point");
	FocusClipField(ClipInspectorFocus::CameraStart);
	if(ImGui::InputInt("Start tick", &tick)) musicalDraftDemo=-1.;
    textEditing |= ImGui::IsItemActive();
    if(musicalDraftDemo>=0.) TextSecondary("Exact snapped start: %.6f demo seconds",musicalDraftDemo);
	tick = (std::max)(0, tick);
	ImGui::SeparatorText("Transition");
	FocusClipField(ClipInspectorFocus::CameraTransition);
	ImGui::InputDouble("Transition duration (s)", &blend, 0, 0, "%.3f"); textEditing |= ImGui::IsItemActive();
    if(advancedfx::TimelineTimebase().Mode==2) {
        double beats=blend/advancedfx::TimelineTimebase().Beat();
        if(ImGui::InputDouble("Transition duration (beats)",&beats,0,0,"%.4f"))blend=beats*advancedfx::TimelineTimebase().Beat();
        textEditing |= ImGui::IsItemActive();
        double bars=blend/advancedfx::TimelineTimebase().Bar();
        if(ImGui::InputDouble("Transition duration (bars)",&bars,0,0,"%.4f"))blend=bars*advancedfx::TimelineTimebase().Bar();
        textEditing |= ImGui::IsItemActive();
    }
	ImGui::InputDouble("Transition offset from edit point (s)", &transitionOffset, 0, 0, "%.3f"); textEditing |= ImGui::IsItemActive();
	if (ImGui::Button("Before edit")) transitionOffset = -blend;
	ImGui::SameLine();
	if (ImGui::Button("Center on edit")) transitionOffset = -blend * 0.5;
	ImGui::SameLine();
	if (ImGui::Button("After edit")) transitionOffset = 0;
	if (std::isfinite(blend) && std::isfinite(transitionOffset))
		TextSecondary("Envelope: %.3f - %.3f s (demo time)",
			(tick * interval) + transitionOffset, (tick * interval) + transitionOffset + blend);
	const char *blendCurves[] = {"Smooth", "Linear", "Smoother"};
	ImGui::Combo("Position easing", &blendCurve, blendCurves, 3);
	ImGui::Combo("Rotation easing", &rotationCurve, blendCurves, 3);
	ImGui::Combo("FOV easing", &fovCurve, blendCurves, 3);
	ImGui::Checkbox("Freeze outgoing camera at transition start", &freezeOutgoing);
	ImGui::Checkbox("Curved transition trajectory (cubic Bezier)", &curvedPath);
	if (curvedPath)
	{
		DrawTransitionTrajectoryGraph(handleOut, handleIn);
		if (ImGui::Button("Reset trajectory handles"))
			handleOut = handleIn = {{0, 0, 0}};
		if (ImGui::TreeNode("Precise XYZ handles (optional)"))
		{
			const char *axis[] = {"X", "Y", "Z"};
			for (int i = 0; i < 3; ++i)
			{
				ImGui::PushID(i);
				ImGui::InputDouble((std::string("Outgoing ") + axis[i]).c_str(), &handleOut[i], 0, 0, "%.2f"); textEditing |= ImGui::IsItemActive();
				ImGui::InputDouble((std::string("Incoming ") + axis[i]).c_str(), &handleIn[i], 0, 0, "%.2f"); textEditing |= ImGui::IsItemActive();
				ImGui::PopID();
			}
			ImGui::TreePop();
		}
	}
	ImGui::SeparatorText("Camera source");
	auto cameras = MirvCam_Cameras();
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	std::string selectedName = CameraClipSourceName(campath, target);
	if (ImGui::BeginCombo("Camera clip source", selectedName.c_str()))
	{
		for (const auto &c : cameras)
		{
			const auto name = c.Name;
			ImGui::PushID(("camera_source_" + std::to_string(c.Id)).c_str());
			if (ImGui::Selectable(name.c_str(), !campath && target == c.Id))
			{
				campath = false;
				target = c.Id;
			}
			ImGui::PopID();
		}
		for (size_t i = 0; i < paths.GetCount(); ++i)
		{
			const auto name = paths.GetName(i);
			ImGui::PushID(("path_source_" + std::to_string(paths.GetId(i))).c_str());
			if (ImGui::Selectable(name.c_str(), campath && target == paths.GetId(i)))
			{
				campath = true;
				target = paths.GetId(i);
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	ImGui::SeparatorText("Actions");
	ImGui::BeginDisabled(!mapping);
 const bool adding = g_SelectedCameraClip == ~std::uint64_t(0);
 const bool addRequested = adding && ImGui::Button("Add camera clip");
 if (!adding) TextSecondary("Camera clip properties update automatically.");
 if (addRequested || (!adding && !textEditing && mapping))
	{
		advancedfx::CameraClip clip = found != clips.end() ? *found : advancedfx::CameraClip{};
		clip.Id = g_SelectedCameraClip;
  bool timeMapped = true;
  if (adding || tick != loadedTick)
   timeMapped = CinematicClock(adding && musicalDraftDemo>=0. ? musicalDraftDemo : tick * interval, false, clip.Time, SceneCachePreviewActive());
		clip.Blend = blend;
		clip.TransitionOffset = transitionOffset;
		clip.BlendCurve = blendCurve;
		clip.RotationCurve = rotationCurve;
		clip.FovCurve = fovCurve;
		clip.FreezeOutgoing = freezeOutgoing;
		clip.CurvedPath = curvedPath;
		clip.HandleOut = handleOut;
		clip.HandleIn = handleIn;
		clip.Campath = campath;
		clip.Target = target;
  if (adding || !(clip == loadedValue))
  {
		clipStatus.clear();
  if (!timeMapped) clipStatus = "Clip time cannot be mapped to the demo clock.";
		for (const auto &other : clips)
			if (other.Id != clip.Id)
			{
				if (std::abs(other.Time - clip.Time) < 1e-9)
					clipStatus = "Another clip starts at this tick. Select that clip to edit it, or choose a "
								 "different tick.";
				else if ((other.Time < clip.Time && other.TransitionStart() >= clip.TransitionStart() - 1e-9) ||
						 (other.Time > clip.Time && other.TransitionStart() <= clip.TransitionStart() + 1e-9))
					clipStatus = "Transition starts must follow the same order as camera edit points. "
								 "Move the envelope offset or edit point.";
			}
		if (clipStatus.empty() && MirvCam_EditClipLive(clip, &gesture))
		{
			g_SelectedCameraClip = clip.Id;
   if (found != clips.end()) *found = clip;
			loaded = clip.Id;
   loadedValue = clip;
   loadedTick = tick;
   musicalDraftDemo = -1.;
			clipStatus = g_DocumentStatus = "Camera clip updated.";
		}
		else if (clipStatus.empty())
			clipStatus = "Clip rejected. Check its source, blend duration (0..3600 seconds), 256-clip limit "
						 "and demo session.";
  }
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(g_SelectedCameraClip==~std::uint64_t(0));
	if (ImGui::Button("Remove camera clip") && MirvCam_RemoveClip(g_SelectedCameraClip))
		g_SelectedCameraClip = loaded = ~std::uint64_t(0);
	ImGui::EndDisabled();
	if (ImGui::Button("Clear camera clips"))
	{
		MirvCam_ClearClips();
		g_SelectedCameraClip = loaded = ~std::uint64_t(0);
	}
	if (found != clips.end())
		ImGui::SeparatorText("Applied effects");
	if (found != clips.end() && ImGui::CollapsingHeader("Clip modifiers"))
	{
		auto clip = *found;
		auto definitions = MirvCam_Modifiers();
		static std::uint64_t inspectorClipId = ~std::uint64_t(0);
		static int selectedInstance = -1;
		if (inspectorClipId != clip.Id)
		{
			inspectorClipId = clip.Id;
			selectedInstance = clip.Modifiers.empty() ? -1 : 0;
		}
		if (selectedInstance >= static_cast<int>(clip.Modifiers.size()))
			selectedInstance = clip.Modifiers.empty() ? -1 : static_cast<int>(clip.Modifiers.size()) - 1;

		TextSecondary("Effect instances belong to this camera clip. Shared definitions are managed in Editor > Effects.");
		if (ImGui::BeginTable("##clip_effect_instance_layout", 2,
							  ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
		{
			ImGui::TableSetupColumn("Applied effects", ImGuiTableColumnFlags_WidthFixed, 180.0f);
			ImGui::TableSetupColumn("Instance inspector", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			if (ImGui::BeginCombo("Link modifier", "Choose shared modifier"))
			{
				for (const auto &definition : definitions)
				{
					ImGui::PushID(std::to_string(definition.Id).c_str());
					if (ImGui::Selectable(definition.Name.c_str()))
					{
						advancedfx::CameraClipModifier link;
						link.Id = definition.Id;
						auto next = std::next(found);
						link.End = next != clips.end() ? next->Time - clip.Time : (std::max)(1.0, clip.Blend);
						if (definition.Settings.End > definition.Settings.Begin)
						{
							link.FadeIn = std::clamp(
								definition.Settings.FadeIn / (definition.Settings.End - definition.Settings.Begin) * link.End,
								0.0, link.End);
							link.FadeOut = std::clamp(
								definition.Settings.FadeOut / (definition.Settings.End - definition.Settings.Begin) * link.End,
								0.0, link.End);
						}
						auto existing = std::find_if(clip.Modifiers.begin(), clip.Modifiers.end(),
							[&](const auto &candidate) { return candidate.Id == definition.Id; });
						if (existing == clip.Modifiers.end())
						{
							clip.Modifiers.push_back(link);
							selectedInstance = static_cast<int>(clip.Modifiers.size()) - 1;
						}
						else
						{
							existing->Enabled = true;
							if (existing->Influence == 0) existing->Influence = 1;
							selectedInstance = static_cast<int>(existing - clip.Modifiers.begin());
						}
						if (MirvCam_EditClip(clip))
							g_DocumentStatus = "Effect linked to selected camera clip.";
						else
							g_DocumentStatus = "Could not link modifier (64-instance limit).";
					}
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			if (ImGui::BeginChild("##clip_effect_instance_list", ImVec2(0, -32), true))
			{
				for (std::size_t index = 0; index < clip.Modifiers.size(); ++index)
				{
					const auto &instance = clip.Modifiers[index];
					const auto definition = std::find_if(definitions.begin(), definitions.end(),
						[&](const auto &candidate) { return candidate.Id == instance.Id; });
					const std::string label = (definition == definitions.end() ? "Missing effect" : definition->Name) +
						std::string(instance.Enabled ? "" : " [disabled]") + "##clip_effect_" + std::to_string(instance.Id);
					if (ImGui::Selectable(label.c_str(), selectedInstance == static_cast<int>(index)))
						selectedInstance = static_cast<int>(index);
				}
				if (clip.Modifiers.empty())
					TextSecondary("No effects linked to this clip.");
			}
			ImGui::EndChild();
			TextSecondary("%zu applied", clip.Modifiers.size());

			ImGui::TableSetColumnIndex(1);
			ImGui::BeginChild("##clip_effect_instance_inspector", ImVec2(0, 0), false);
			if (selectedInstance >= 0 && selectedInstance < static_cast<int>(clip.Modifiers.size()))
			{
				auto &link = clip.Modifiers[static_cast<std::size_t>(selectedInstance)];
				const auto definition = std::find_if(definitions.begin(), definitions.end(),
					[&](const auto &candidate) { return candidate.Id == link.Id; });
				ImGui::TextUnformatted(definition == definitions.end() ? "Missing shared effect" : definition->Name.c_str());
				bool changed = ImGui::Checkbox("Enabled", &link.Enabled);
				float influence = static_cast<float>(link.Influence);
				if (ImGui::SliderFloat("Influence", &influence, 0, 1, "%.2f"))
				{
					link.Influence = influence;
					changed = true;
				}
				double clipDemo = 0;
				CinematicClock(clip.Time, true, clipDemo, SceneCachePreviewActive());
				int beginTick = static_cast<int>(std::llround((clipDemo + link.Begin) / interval));
				int endTick = static_cast<int>(std::llround((clipDemo + link.End) / interval));
				int fadeIn = static_cast<int>(std::llround(link.FadeIn / interval));
				int fadeOut = static_cast<int>(std::llround(link.FadeOut / interval));
				ImGui::BeginDisabled(!mapping);
				if (ImGui::InputInt("Modifier start tick", &beginTick, 1, 100, ImGuiInputTextFlags_EnterReturnsTrue))
				{
					link.Begin = beginTick * interval - clipDemo;
					changed = true;
				}
				if (ImGui::InputInt("Modifier end tick", &endTick, 1, 100, ImGuiInputTextFlags_EnterReturnsTrue))
				{
					link.End = endTick * interval - clipDemo;
					changed = true;
				}
				if (ImGui::InputInt("Fade in (ticks)", &fadeIn, 1, 100, ImGuiInputTextFlags_EnterReturnsTrue))
				{
					link.FadeIn = fadeIn * interval;
					changed = true;
				}
				if (ImGui::InputInt("Fade out (ticks)", &fadeOut, 1, 100, ImGuiInputTextFlags_EnterReturnsTrue))
				{
					link.FadeOut = fadeOut * interval;
					changed = true;
				}
				ImGui::EndDisabled();
				if (ImGui::Button("Up") && selectedInstance > 0)
				{
					std::swap(clip.Modifiers[static_cast<std::size_t>(selectedInstance)],
						clip.Modifiers[static_cast<std::size_t>(selectedInstance - 1)]);
					--selectedInstance;
					changed = true;
				}
				ImGui::SameLine();
				if (ImGui::Button("Down") && selectedInstance + 1 < static_cast<int>(clip.Modifiers.size()))
				{
					std::swap(clip.Modifiers[static_cast<std::size_t>(selectedInstance)],
						clip.Modifiers[static_cast<std::size_t>(selectedInstance + 1)]);
					++selectedInstance;
					changed = true;
				}
				ImGui::NewLine();
				if (ImGui::Button("Convert to adjustment clip"))
				{
					advancedfx::SequenceModifierClip next;
					next.Begin = clip.Time + link.Begin;
					next.End = clip.Time + link.End;
					const int track = FreeModifierTrack(next, MirvCam_SequenceModifiers());
					if (track >= 0 && MirvCam_ConvertClipModifier(clip.Id, static_cast<std::size_t>(selectedInstance), track, next))
					{
						SelectSequenceModifier(next);
						clipStatus = "Converted: adjustment now affects the whole composite, including transitions.";
						changed = false;
					}
					else
						clipStatus = "Conversion rejected: no free track or invalid timing.";
				}
				if (ImGui::Button("Unlink"))
				{
					clip.Modifiers.erase(clip.Modifiers.begin() + selectedInstance);
					selectedInstance = clip.Modifiers.empty() ? -1 :
						(std::min)(selectedInstance, static_cast<int>(clip.Modifiers.size()) - 1);
					changed = true;
				}
				if (changed && !MirvCam_EditClip(clip))
					g_DocumentStatus = "Invalid modifier range or fades; previous values retained.";
				TextSecondary("Timing and fades are relative to this camera clip. Convert an instance to a sequence adjustment when it should affect the entire composite.");
			}
			else
				TextSecondary("Select an applied effect to inspect its influence, timing and fades.");
			ImGui::EndChild();
			ImGui::EndTable();
		}
	}
	ImGui::EndChild();
}

static void DrawSharedCommandInspectorContents()
{
	auto &state = GetSequencerTimeline();
	const auto &markers = g_CommandSystem.GetTickMarkers();
	const int playhead = g_SequencerPlayheadTick;
				ImGui::TextUnformatted("Selected command marker");
		auto selected = std::find_if(markers.begin(), markers.end(), [&](const CommandSystem::TickMarker &m) {
			return m.Id == state.SelectedCommand;
		});
		if (selected != markers.end())
		{
			if (state.DraftId != selected->Id ||
			    state.DraftRevision != g_CommandSystem.GetTickMarkerRevision())
			{
				state.Draft = *selected;
				state.DraftId = selected->Id;
				state.DraftRevision = g_CommandSystem.GetTickMarkerRevision();
				std::snprintf(state.CommandName, sizeof(state.CommandName), "%s", selected->Name.c_str());
				std::snprintf(state.CommandBody, sizeof(state.CommandBody), "%s", selected->Command.c_str());
			}
			ImGui::InputText("Command name", state.CommandName, sizeof(state.CommandName));
			ImGui::InputInt("Command tick", &state.Draft.Tick);
			ImGui::SameLine();
			if (ImGui::Button("Use playhead"))
				state.Draft.Tick = playhead;
			ImGui::Checkbox("Marker enabled", &state.Draft.Enabled);
			ImGui::SameLine();
			ImGui::Checkbox("Run on seek", &state.Draft.RunOnSeek);
			ImGui::InputTextMultiline("Command text", state.CommandBody, sizeof(state.CommandBody),
			                          ImVec2(-1, 90));
			// The Inspector can be narrowed substantially when docked. Keep the
			// full action captions reachable instead of forcing a long row beyond
			// the content clip.
			const char *editActions[] = {
				"Apply command edits", "Discard command edits", "Duplicate command", "Delete command"};
			const bool editActionsInline = OverlayButtonRowFits(editActions, IM_ARRAYSIZE(editActions));
			const ImVec2 editActionSize = editActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
			if (ImGui::Button("Apply command edits", editActionSize))
			{
				state.Draft.Name = state.CommandName;
				state.Draft.Command = state.CommandBody;
				state.Status = g_CommandSystem.SetTickMarker(state.Draft)
				                   ? "Command updated; no command executed."
				                   : "Invalid command tick or track size.";
			}
			if (editActionsInline) ImGui::SameLine();
			if (ImGui::Button("Discard command edits", editActionSize))
				state.DraftRevision = ~0ull;
			if (editActionsInline) ImGui::SameLine();
			if (ImGui::Button("Duplicate command", editActionSize))
			{
				auto copy = state.Draft;
				copy.Name = state.CommandName;
				copy.Command = state.CommandBody;
				copy.Id = g_CommandSystem.AddTickMarker(copy.Tick, copy.Name, copy.Command);
				if (copy.Id)
				{
					g_CommandSystem.SetTickMarker(copy);
					state.SelectedCommand = copy.Id;
				}
			}
			if (editActionsInline) ImGui::SameLine();
			if (ImGui::Button("Delete command", editActionSize))
			{
				g_CommandSystem.RemoveTickMarker(state.SelectedCommand);
				state.SelectedCommand = 0;
			}
			ImGui::BeginDisabled(!g_VEngineClient || !g_VEngineClient->IsPlayingDemo());
			const char *playbackActions[] = {"Run command now", "Seek to command"};
			const bool playbackActionsInline = OverlayButtonRowFits(playbackActions, IM_ARRAYSIZE(playbackActions));
			const ImVec2 playbackActionSize = playbackActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
			if (ImGui::Button("Run command now", playbackActionSize))
				g_CommandSystem.RunTickMarker(state.SelectedCommand);
			if (playbackActionsInline) ImGui::SameLine();
			if (ImGui::Button("Seek to command", playbackActionSize))
				Afx_GotoDemoTick(state.Draft.Tick);
			ImGui::EndDisabled();
		}
			if (selected == markers.end())
				TextSecondary("Select a marker from the list, or add one at the playhead.");
			TextSecondary("Playback runs crossed commands once in tick order; editing never executes them.");
			DrawOverlayHint("Run on seek reapplies enabled, flagged markers up to the destination in order; include initial/reset settings. Other crossed commands are skipped. Loading a track or starting another demo disables automatic execution.");
			if (!state.Status.empty())
				ImGui::TextWrapped("%s", state.Status.c_str());

}

static void GetSequenceResourceClock(bool &mapping, double &demo, double &interval)
{
	demo = 0.0;
	mapping = GetCurrentDemoTime(demo);
	const auto scene = GetSceneCacheTimelineSnapshot();
	if (scene.Preview)
	{
		demo = scene.Cursor;
		mapping = scene.HasFrames;
	}
	interval = SceneTickInterval();
	mapping = mapping && std::isfinite(interval) && interval > 0;
	if (MirvCam_SequencePreviewActive())
	{
		double mapped = 0.0;
		if (CinematicClock(MirvCam_SequencePreviewTime(), true, mapped, SceneCachePreviewActive()))
			demo = mapped;
		else
			mapping = false;
	}
	else if (MirvCampathPreview_IsActive())
	{
		double mapped = 0.0;
		if (CinematicClock(MirvCampathPreview_GetTime() +
			g_Hook_VClient_RenderView.m_CamPath.GetOffset(), true, mapped, SceneCachePreviewActive()))
			demo = mapped;
		else
			mapping = false;
	}
}

static void DrawCommandMarkersPanel(int playhead)
{
	auto &state = GetSequencerTimeline();
	g_SequencerPlayheadTick = playhead;
	bool enabled = g_CommandSystem.TickMarkersEnabled();
	ImGui::BeginDisabled(!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() ||
		!MirvCampath_CommandSeekObserverReady());
	if (ImGui::Checkbox("Enable command execution", &enabled))
		g_CommandSystem.EnableTickMarkers(enabled);
	ImGui::EndDisabled();
	if (!MirvCampath_CommandSeekObserverReady())
		TextSecondary("Automatic commands require the TF2/TF2C native seek observer.");
	if (!g_CommandSystem.Enabled)
		TextSecondary("The global mirv_cmd scheduler is disabled.");
	DrawCommandFiles();
	const auto &markers = g_CommandSystem.GetTickMarkers();
	if (markers.empty())
		TextSecondary("No command markers yet. Add one at the current playhead.");
	if (!ImGui::BeginTable("##command_marker_editor_layout", 1, ImGuiTableFlags_BordersInnerV))
		return;
	ImGui::TableSetupColumn("Markers", ImGuiTableColumnFlags_WidthStretch);
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	if (ImGui::Button("Add command at playhead"))
	{
		state.SelectedCommand = g_CommandSystem.AddTickMarker((std::max)(0, playhead), "Command", "");
		if (!state.SelectedCommand)
			state.Status = "Cannot add another command marker.";
		else
			SetEditorInspectorContext(2);
	}
	if (ImGui::BeginChild("Command marker list", ImVec2(0, -1), true))
	{
		ImGuiListClipper clipper;
		clipper.Begin(int(markers.size()));
		while (clipper.Step())
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
			{
				const auto &marker = markers[size_t(i)];
				ImGui::PushID(int(marker.Id));
				std::string label = std::to_string(marker.Tick) + ": " + marker.Name +
					(marker.Enabled ? "" : " [disabled]");
				if (ImGui::Selectable(label.c_str(), state.SelectedCommand == marker.Id))
				{
					state.SelectedCommand = marker.Id;
					SetEditorInspectorContext(2);
				}
				if (ImGui::BeginPopupContextItem("command_marker_context"))
				{
					if (ImGui::MenuItem("Open in Inspector"))
					{
						state.SelectedCommand = marker.Id;
						SetEditorInspectorContext(2);
					}
					if (ImGui::MenuItem("Seek to marker"))
						Afx_GotoDemoTick(marker.Tick);
					if (ImGui::MenuItem("Delete marker"))
					{
						g_CommandSystem.RemoveTickMarker(marker.Id);
						if (state.SelectedCommand == marker.Id)
							state.SelectedCommand = 0;
					}
					ImGui::EndPopup();
				}
				ImGui::PopID();
			}
	}
	ImGui::EndChild();
	ImGui::EndTable();
	if (!state.Status.empty())
		TextSecondary("%s", state.Status.c_str());
}


static std::atomic<bool> g_PreviewHudDrawn{false};
void ResetPreviewHudFrame() { g_PreviewHudDrawn.store(false); }
void SetPreviewHud(bool value) {g_PreviewHudEnabled=value; if(!value)g_PreviewHudDrawn=false; if(ImGui::GetCurrentContext())ImGui::MarkIniSettingsDirty();}
bool GetPreviewHud() { return g_PreviewHudEnabled; }
bool PreviewHudVisible() { return g_PreviewHudDrawn.load() && !Recording::IsActive(); }
static void DrawPreviewHud()
{
	g_PreviewHudDrawn = false;
	if (!g_PreviewHudEnabled || Recording::IsActive() ||
		(!MirvCampathPreview_IsActive() && !MirvCam_RigPreviewActive()))
		return;
	std::string text = "PREVIEW | ";
	if (MirvCam_RigPreviewActive())
		text += MirvCam_PreviewLabel();
	else
	{
		auto &path = g_Hook_VClient_RenderView.m_CamPath;
		int left = -1, right = -1, index = 0;
		double time = MirvCampathPreview_GetTime();
		for (auto it = path.GetBegin(); it != path.GetEnd(); ++it, ++index)
		{
			if (std::abs(it.GetTime() - time) < 1e-6)
			{
				left = right = index;
				break;
			}
			if (it.GetTime() > time)
			{
				right = index;
				break;
			}
			left = index;
		}
		std::string keys = left < 0 ? "no key" : "#" + std::to_string(left);
		if (right >= 0 && right != left)
			keys += " -> #" + std::to_string(right);
		auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
		std::string name =
			paths.GetActive() < paths.GetCount() ? paths.GetName(paths.GetActive()).substr(0, 24) : "Path";
		for (auto &c : name)
			if (c == '\n' || c == '\r')
				c = ' ';
		char label[160];
		snprintf(label, sizeof(label), "Keys | %s | %s | %.3fs", name.c_str(), keys.c_str(), time);
		text += label;
	}
	ImGui::SetNextWindowPos(ImVec2(8, ImGui::GetIO().DisplaySize.y - 8), ImGuiCond_Always, ImVec2(0, 1));
	ImGui::SetNextWindowBgAlpha(.65f);
	ImGui::Begin("##camera_preview_hud", nullptr,
				 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
					 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
					 ImGuiWindowFlags_NoDocking);
	ImGui::TextUnformatted(text.c_str());
	ImGui::End();
	g_PreviewHudDrawn = true;
}
void SetCameraGuides(bool enabled)
{
	g_ShowCameraGuides = enabled;
	g_CameraGuidesPublished.store(enabled);
	if (ImGui::GetCurrentContext())
		ImGui::MarkIniSettingsDirty();
}
void SetCameraFrustums(bool enabled)
{
	g_CameraFrustums = enabled;
	g_CameraFrustumsPublished.store(enabled);
	if (ImGui::GetCurrentContext())
		ImGui::MarkIniSettingsDirty();
}
bool CameraGuidesEnabled() { return g_CameraGuidesPublished.load(); }
bool CameraFrustumsEnabled() { return g_CameraFrustumsPublished.load(); }
std::uint64_t TransitionGuideClip() { return g_TransitionGuidePublished.load(); }
bool TransitionGuidesEnabled() { return CameraGuidesEnabled() && g_TransitionGuidesPublished.load(); }
static std::string CameraClipSourceName(bool campath, std::uint64_t target)
{
	if (campath)
	{
		auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
		for (size_t i = 0; i < paths.GetCount(); ++i)
			if (paths.GetId(i) == target)
				return paths.GetName(i);
	}
	else
		for (const auto &camera : MirvCam_Cameras(false))
			if (camera.Id == target)
				return camera.Name;
	return std::string("Missing ") + (campath ? "campath #" : "camera #") + std::to_string(target);
}
static int AdjustmentTick(double seconds, double interval)
{
 if (!std::isfinite(seconds) || !std::isfinite(interval) || interval <= 0) return 0;
 return int(std::llround(std::clamp(seconds / interval, 0.0, double(INT_MAX - 1))));
}
// This row is intentionally separate from source and adjustment tracks.
// A point marker retains a usable hit area at every zoom level.
static void DrawWorkRangeTrack(int total)
{
	g_WorkRangeTimelineTrack.Draw(total, g_WorkIn, g_WorkOut, !WorkRangeBusy() && !g_LockKeyTimes);
}

static void DrawWorkRangeControls(int playhead, int total)
{
	ImGui::PushID("sequencer_work_range");
	ImGui::BeginDisabled(WorkRangeBusy() || g_LockKeyTimes);
	if (ImGui::Button("Set in"))
	{
		g_WorkIn = std::clamp(playhead, 0, total);
		if (g_WorkOut <= g_WorkIn) g_WorkOut = -1;
	}
	ImGui::SameLine();
	if (ImGui::Button("Set out"))
	{
		g_WorkOut = std::clamp(playhead, 0, total);
		if (g_WorkIn >= g_WorkOut) g_WorkIn = -1;
	}
	ImGui::SameLine();
	if (ImGui::Button("Clear range")) { g_WorkIn = g_WorkOut = -1; g_WorkStatus.clear(); }
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Range actions")) ImGui::OpenPopup("range_actions");
	if (ImGui::BeginPopup("range_actions"))
	{
		ImGui::BeginDisabled(WorkRangeBusy() || g_LockKeyTimes);
		ImGui::InputInt("In tick", &g_WorkIn);
		ImGui::InputInt("Out tick", &g_WorkOut);
		if (!WorkRangeBusy() && !g_LockKeyTimes)
		{
			g_WorkIn = std::clamp(g_WorkIn, -1, total);
			g_WorkOut = std::clamp(g_WorkOut, -1, total);
		}
		ImGui::EndDisabled();
		ImGui::TextWrapped("Shared In/Out range for demo playback, video recording and Scene Cache capture. Video records up to (but not including) Out; cache capture includes the Out sample.");
		ImGui::BeginDisabled(!WorkRangeValid() || WorkRangeBusy() || Recording::IsActive());
		if (ImGui::Button("Seek actual demo to In")) Afx_GotoDemoTick(g_WorkIn);
		ImGui::BeginDisabled(g_ScenePreview);
		if (ImGui::Button("Play to Out")) StartWorkTransport(false);
		if (ImGui::Button("Record In to Out")) StartWorkTransport(true);
		ImGui::EndDisabled();
		DrawOverlayHint("Actual demo: seek to In or earlier, then play/record. Playback resumes at normal speed and pauses at Out.");
		ImGui::BeginDisabled(g_SceneRecord);
		if (ImGui::Button("Use range for cache capture"))
		{
			g_SceneRangeFirst = g_WorkIn; g_SceneRangeLast = g_WorkOut; g_SceneRangeEnabled = true;
			g_WorkStatus = "Cache capture range set (includes Out); arm capture in Scene Cache.";
		}
		ImGui::EndDisabled();
		ImGui::BeginDisabled(!g_ScenePreview);
		if (ImGui::Button("Play cached loop"))
		{
			if (WorkCacheBounds(g_WorkLoopFirst, g_WorkLoopLast) && g_VEngineClient && g_VEngineClient->IsPlayingDemo())
			{
				g_SceneScrubRate = 0;
				g_WorkLoopRevision = g_SceneCache.Revision();
				g_WorkLoop = true;
				g_SceneScrubLast = std::chrono::steady_clock::now();
				ScenePreviewTime(g_WorkLoopFirst);
				g_WorkStatus = "Looping cached range. Manual scrubbing pauses the loop.";
			}
			else g_WorkStatus = "Cached loop requires continuous recorded coverage from In through Out.";
		}
		ImGui::EndDisabled();
		ImGui::EndDisabled();
		DrawOverlayHint("Cached playback does not seek or record the actual demo.");
		ImGui::EndPopup();
	}
	if (WorkRangeBusy())
	{
		ImGui::SameLine();
		if (ImGui::Button("Stop range"))
		{
			if (g_WorkLoop) SceneCacheStopScrub();
			else StopWorkTransport(true, "Range stopped.");
		}
	}
	if (WorkRangeValid()) TextSecondary("In %d | Out %d | %.3f s", g_WorkIn, g_WorkOut,
		(double(g_WorkOut) - g_WorkIn) * SceneTickInterval());
	else TextSecondary("Set In and Out (Out must follow In).");
	if (!g_WorkStatus.empty()) ImGui::TextWrapped("%s", g_WorkStatus.c_str());
	ImGui::PopID();
}

static int FreeModifierTrack(const advancedfx::SequenceModifierClip &clip,
 const std::vector<advancedfx::SequenceModifierClip> &clips)
{
 auto candidate = clip;
 for (int track = 0; track < advancedfx::SequenceModifierClip::MaxTracks; ++track)
 {
  candidate.Track = track;
  if (std::none_of(clips.begin(), clips.end(), [&](const auto &other){return other.Id != candidate.Id && candidate.Overlaps(other);})) return track;
 }
 return -1;
}
static void SelectSequenceModifier(const advancedfx::SequenceModifierClip &clip)
{
 g_SelectedSequenceModifier = clip.Id;
 SetEditorInspectorContext(4);
 // Keep the camera source selected: adjustment clips have independent properties.
 g_SelectedModifierDefinition = clip.Definition;
 g_FocusModifierLibrary = false;
 g_FocusSequenceModifierInspector = false;
 g_FocusSequenceModifierResources = true;
}
// Draw zero-duration fade handles too. Only Ctrl makes marker hit areas
// interactive, so ordinary range drags and Alt-duplication are unchanged.
static void DrawClipModifierFades(int begin, int end, int in, int out,
 bool *inHovered = nullptr, bool *outHovered = nullptr, bool interactive = false)
{
 if (in > begin)
  ImGui::NeoTimelineSpan(begin, in, IM_COL32(230,190,255,100), "Fade in", nullptr, false, false, -1, false, false);
 if (out < end)
  ImGui::NeoTimelineSpan(out, end, IM_COL32(230,190,255,100), "Fade out", nullptr, false, false, -1, false, false);
 ImGui::NeoTimelineSpan(in, in, IM_COL32(240,210,255,255), "Fade in end", inHovered, false, false, -1, false, interactive);
 ImGui::NeoTimelineSpan(out, out, IM_COL32(240,210,255,255), "Fade out start", outHovered, false, false, -1, false, interactive);
}
static int PickClipModifierEdge(int mouse, int begin, int end, int in, int out,
 int threshold, bool fades, bool inHovered, bool outHovered)
{
 if (fades && (inHovered || outHovered))
  return inHovered && (!outHovered || std::abs(mouse-in) <= std::abs(mouse-out)) ? 2 : 3;
 const int edges[] = {begin, end, in, out};
 const int first = fades ? 2 : 0;
 int result = -1, distance = threshold + 1;
 for (int i = first; i < first + 2; ++i)
  if (std::abs(mouse - edges[i]) < distance)
  {distance = std::abs(mouse - edges[i]); result = i;}
 return result;
}
// Snap in demo time, not client time: cached demo coverage may have a different offset.
static double SnapClipDemoTime(double dest, int visibleStart, int visibleEnd, bool camera, std::uint64_t id,
 const std::vector<std::uint64_t> *ignoredCameraClipIds = nullptr,
 const std::vector<std::uint64_t> *ignoredAdjustmentIds = nullptr)
{
 if (ImGui::GetIO().KeyShift) return dest;
 const auto &grid = advancedfx::TimelineTimebase();
 if (grid.Mode == 2 && grid.Snap) return grid.SnapTime(dest);
 const double interval = SceneTickInterval();
 const double threshold = (std::max)(1.0, (double(visibleEnd) - visibleStart) / 180.0) * interval;
 double best = threshold, result = dest;
 auto consider = [&](double candidate) {
  const double distance = std::abs(candidate - dest);
  if (std::isfinite(candidate) && distance < best) { best = distance; result = candidate; }
 };
 auto considerClient = [&](double client) {
  double demo = 0;
  if (CinematicClock(client, true, demo, SceneCachePreviewActive())) consider(demo);
 };
 auto ignoredCamera = [&](std::uint64_t candidateId) {
  return ignoredCameraClipIds &&
   std::find(ignoredCameraClipIds->begin(), ignoredCameraClipIds->end(), candidateId) != ignoredCameraClipIds->end();
 };
 auto ignoredAdjustment = [&](std::uint64_t candidateId) {
  return ignoredAdjustmentIds &&
   std::find(ignoredAdjustmentIds->begin(), ignoredAdjustmentIds->end(), candidateId) != ignoredAdjustmentIds->end();
 };
 for (const auto &marker : g_CommandSystem.GetTickMarkers()) consider(marker.Tick * interval);
 if (!camera) for (const auto &clip : MirvCam_Clips())
  if (!ignoredCamera(clip.Id)) considerClient(clip.Time);
 for (const auto &clip : MirvCam_SequenceModifiers()) if ((camera || clip.Id != id) && !ignoredAdjustment(clip.Id)) {
  considerClient(clip.Begin); considerClient(clip.End);
 }
 return result;
}
static void DrawSequenceModifierTracks(const std::function<int(double)> &tick, int visibleStart, int visibleEnd, bool &contextOpened)
{
 auto clips = MirvCam_SequenceModifiers();
 static std::uint64_t lastInspectorSelection = ~std::uint64_t(0);
 if (lastInspectorSelection != g_SelectedSequenceModifier)
 {
  lastInspectorSelection = g_SelectedSequenceModifier;
  if (lastInspectorSelection != ~std::uint64_t(0))
  {
   const auto spanId = lastInspectorSelection ^ (std::uint64_t(1) << 62);
   if (!ImGui::NeoIsTimelineSpanSelected(spanId))
   {
    ImGui::NeoClearTimelineSpanSelection();
    ImGui::NeoSetTimelineSpanSelected(spanId, true);
   }
  }
 }
 const auto definitions = MirvCam_Modifiers();
 static advancedfx::SequenceModifierClip original, pending;
 static int mouseStart = 0, edge = -1;
 static bool dragging = false, duplicating = false;
 static std::vector<advancedfx::SequenceModifierClip> groupOriginal, groupPending;
 static int groupMouseStart = 0;
 static int groupDragEdge = -1; // -1 move, 0 resize start, 1 resize end
 static bool groupDragging = false;
 int mouseTick = 0;
 const bool haveMouse = ImGui::GetNeoSequencerMouseFrame(&mouseTick, ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
 if (groupDragging)
 {
  bool valid = !g_LockKeyTimes && !ImGui::IsKeyPressed(ImGuiKey_Escape);
  for (const auto &item : groupOriginal)
  {
   auto found = std::find_if(clips.begin(), clips.end(), [&](const auto &candidate) { return candidate.Id == item.Id; });
   valid = valid && found != clips.end() && *found == item;
  }
  if (!valid || (!ImGui::IsMouseDown(0) && !ImGui::IsMouseReleased(0)))
  {
   groupDragging = false;
   groupDragEdge = -1;
   groupOriginal.clear();
   groupPending.clear();
  }
  else if (haveMouse && ImGui::IsMouseDown(0))
  {
   groupPending = groupOriginal;
   const int deltaTicks = mouseTick - groupMouseStart;
   if (deltaTicks != 0 && !groupOriginal.empty())
   {
    const auto anchorTime = groupDragEdge == 1 ? groupOriginal.front().End : groupOriginal.front().Begin;
    double anchorDemo = 0.0;
    if (!CinematicClock(anchorTime, true, anchorDemo, SceneCachePreviewActive()))
     valid = false;
    else
    {
     const double minimumDuration = (std::max)(SceneTickInterval(), 1.0e-9);
     double targetDemo = (std::max)(0.0, anchorDemo + deltaTicks * SceneTickInterval());
     std::vector<std::uint64_t> ignoredIds;
     ignoredIds.reserve(groupOriginal.size());
     double minDelta = -1.0e100, maxDelta = 1.0e100;
     for (const auto &item : groupOriginal)
     {
      ignoredIds.push_back(item.Id);
      double beginDemo = 0.0, endDemo = 0.0;
      if (!CinematicClock(item.Begin, true, beginDemo, SceneCachePreviewActive()) ||
          !CinematicClock(item.End, true, endDemo, SceneCachePreviewActive()))
      {
       valid = false;
       break;
      }
      if (groupDragEdge == 0)
      {
       minDelta = (std::max)(minDelta, -beginDemo);
       maxDelta = (std::min)(maxDelta, endDemo - beginDemo - minimumDuration);
      }
      else if (groupDragEdge == 1)
       minDelta = (std::max)(minDelta, beginDemo + minimumDuration - endDemo);
      else
       minDelta = (std::max)(minDelta, -beginDemo);
     }
     targetDemo = SnapClipDemoTime(targetDemo, visibleStart, visibleEnd, false,
      groupOriginal.front().Id, nullptr, &ignoredIds);
     if (minDelta > maxDelta)
      valid = false;
     else
     {
      const double clampedDelta = std::clamp(targetDemo - anchorDemo, minDelta, maxDelta);
      for (auto &item : groupPending)
      {
       double beginDemo = 0.0, endDemo = 0.0;
       if (!CinematicClock(item.Begin, true, beginDemo, SceneCachePreviewActive()) ||
           !CinematicClock(item.End, true, endDemo, SceneCachePreviewActive()))
       {
        valid = false;
        break;
       }
       if (groupDragEdge == 0)
        beginDemo += clampedDelta;
       else if (groupDragEdge == 1)
        endDemo += clampedDelta;
       else
       {
        beginDemo += clampedDelta;
        endDemo += clampedDelta;
       }
       if (beginDemo < 0.0 || endDemo - beginDemo < minimumDuration - 1.0e-9 ||
           !CinematicClock(beginDemo, false, item.Begin, SceneCachePreviewActive()) ||
           !CinematicClock(endDemo, false, item.End, SceneCachePreviewActive()))
       {
        valid = false;
        break;
       }
       const double duration = item.End - item.Begin;
       item.FadeIn = std::clamp(item.FadeIn, 0.0, duration);
       item.FadeOut = std::clamp(item.FadeOut, 0.0, duration);
      }
     }
    }
    if (valid)
    {
     for (const auto &item : groupPending)
     {
      auto found = std::find_if(clips.begin(), clips.end(), [&](const auto &candidate) { return candidate.Id == item.Id; });
      if (found != clips.end()) *found = item;
     }
    }
    else
    {
     groupPending = groupOriginal;
     for (const auto &item : groupOriginal)
     {
      auto found = std::find_if(clips.begin(), clips.end(), [&](const auto &candidate) { return candidate.Id == item.Id; });
      if (found != clips.end()) *found = item;
     }
    }
   }
   ImGui::NeoCancelSelection();
  }
  else if (ImGui::IsMouseReleased(0))
  {
   if (groupPending != groupOriginal && !MirvCam_EditSequenceModifiers(groupPending))
    g_DocumentStatus = groupDragEdge < 0
     ? "Group move rejected: the selected adjustments would overlap or exceed the valid demo range."
     : "Group resize rejected: every selected adjustment must retain a positive duration and valid demo range.";
   groupDragging = false;
   groupDragEdge = -1;
   groupOriginal.clear();
   groupPending.clear();
  }
 }
 if (dragging)
 {
  auto found = std::find_if(clips.begin(), clips.end(), [&](const auto &c){return c.Id == original.Id;});
  if (found == clips.end() || !(*found == original) || g_SelectedSequenceModifier != original.Id || g_LockKeyTimes ||
      ImGui::IsKeyPressed(ImGuiKey_Escape) || (!ImGui::IsMouseDown(0) && !ImGui::IsMouseReleased(0))) dragging = false;
  else if (haveMouse && ImGui::IsMouseDown(0))
  {
   const double interval = SceneTickInterval();
   const int delta = mouseTick - mouseStart;
   auto shifted = [&](double client, double &value, bool snap)
   {
    double demo = 0;
    if (!CinematicClock(client, true, demo, SceneCachePreviewActive())) return false;
    double dest = (std::max)(0.0, demo + delta * interval);
    if (delta == 0) { value = client; return true; }
    if (snap) dest = SnapClipDemoTime(dest, visibleStart, visibleEnd, false, original.Id);
    return CinematicClock(dest, false, value, SceneCachePreviewActive());
   };
   pending = original;
   double moved = 0;
   if (edge == 0 && shifted(original.Begin, moved, true))
    pending.Begin = (std::min)(moved, original.End - (std::min)(interval, original.End - original.Begin));
   else if (edge == 1 && shifted(original.End, moved, true))
    pending.End = (std::max)(original.Begin + (std::min)(interval, original.End - original.Begin), moved);
   else if (edge == 2 && shifted(original.Begin + original.FadeIn, moved, advancedfx::TimelineTimebase().Mode == 2 && advancedfx::TimelineTimebase().Snap))
    pending.FadeIn = std::clamp(moved - original.Begin, 0.0, original.End - original.Begin);
   else if (edge == 3 && shifted(original.End - original.FadeOut, moved, advancedfx::TimelineTimebase().Mode == 2 && advancedfx::TimelineTimebase().Snap))
    pending.FadeOut = std::clamp(original.End - moved, 0.0, original.End - original.Begin);
   else if (edge == -1 && shifted(original.Begin, moved, true))
   {pending.Begin = moved; pending.End = moved + original.End - original.Begin;}
   pending.FadeIn = (std::min)(pending.FadeIn, pending.End - pending.Begin);
   pending.FadeOut = (std::min)(pending.FadeOut, pending.End - pending.Begin);
   if (duplicating && !(pending == original)) {
    auto ghost = pending; ghost.Id = ~std::uint64_t(0);
    // A duplicate can use its original track if it fits; otherwise choose a free track.
    if (std::any_of(clips.begin(), clips.end(), [&](const auto &c){return ghost.Overlaps(c);})) {
     const int track = FreeModifierTrack(ghost, clips);
     if (track >= 0) ghost.Track = track;
    }
    pending.Track = ghost.Track;
    clips.push_back(ghost);
   } else if (!duplicating) *found = pending;
   ImGui::NeoCancelSelection();
  }
  else if (ImGui::IsMouseReleased(0))
  {
   if (!(pending == original)) {
    if (duplicating) pending.Id = ~std::uint64_t(0);
    if (MirvCam_EditSequenceModifier(pending, nullptr)) SelectSequenceModifier(pending);
    else g_DocumentStatus = "Modifier edit rejected: check range, clip limit and free tracks.";
   }
   dragging = false;
  }
 }
 for (int track = advancedfx::SequenceModifierClip::MaxTracks - 1; track >= 0; --track)
 {
  if (std::none_of(clips.begin(), clips.end(), [&](const auto &c){return c.Track == track;})) continue;
  const std::string row = "Modifier track " + std::to_string(track + 1);
  if (!ImGui::BeginNeoTimelineEx(row.c_str(), nullptr, ImGuiNeoTimelineFlags_None)) continue;
  for (const auto &clip : clips)
  {
   if (clip.Track != track) continue;
   const int begin = tick(clip.Begin), end = (std::max)(begin + 1, tick(clip.End));
   if (begin > visibleEnd || end < visibleStart) continue;
   const int in = tick(clip.Begin + clip.FadeIn), out = tick(clip.End - clip.FadeOut);
   const auto definition = std::find_if(definitions.begin(), definitions.end(), [&](const auto &m){return m.Id == clip.Definition;});
   const std::string label = definition == definitions.end() ? "Missing modifier" : definition->Name;
   bool hovered = false;
   const bool ghost = clip.Id == ~std::uint64_t(0);
   const std::uint64_t spanSelectionId = ghost ? 0 : (clip.Id ^ (std::uint64_t(1) << 62));
   const bool selected = !ghost && (clip.Id == g_SelectedSequenceModifier ||
    ImGui::NeoIsTimelineSpanSelected(spanSelectionId));
   const bool editFades = !ghost && !g_LockKeyTimes && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt;
   bool inHovered = false, outHovered = false;
   // Probe fade handles before the selectable block. Ctrl-dragging a handle edits
   // its fade and must not simultaneously toggle the block's multi-selection.
   DrawClipModifierFades(begin, end, in, out, &inHovered, &outHovered, editFades);
   const std::uint64_t interactiveSelectionId = editFades && (inHovered || outHovered) ? 0 : spanSelectionId;
   const bool choose = ImGui::NeoTimelineSpan(begin, end, clip.Enabled ? IM_COL32(150, 105, 198, 210) : IM_COL32(95, 95, 95, 150),
    label.c_str(), &hovered, true, selected || ghost, -1, false, !ghost, interactiveSelectionId);
   // Repaint the fade overlays above the block; the first pass only establishes
   // their hit targets before the block processes the same mouse press.
   DrawClipModifierFades(begin, end, in, out, nullptr, nullptr, false);
   if (!ghost) {
    ImGui::PushID(("adjustment_context_" + std::to_string(clip.Id)).c_str());
    if (!contextOpened && hovered && ImGui::IsMouseClicked(1)) {
     contextOpened = true;
     // Keep a group selection when right-clicking one of its members. An
     // unselected clip becomes the sole target of the context menu.
     if (!ImGui::NeoIsTimelineSpanSelected(spanSelectionId)) {
      ImGui::NeoClearTimelineSpanSelection();
      ImGui::NeoSetTimelineSpanSelected(spanSelectionId, true);
     }
     SelectSequenceModifier(clip);
     ImGui::NeoCancelSelection();
     ImGui::OpenPopup("Clip options");
    }
    if (ImGui::BeginPopup("Clip options")) {
     if (ImGui::MenuItem("Edit start")) g_ClipInspectorFocus = ClipInspectorFocus::AdjustmentStart;
     if (ImGui::MenuItem("Edit duration / end")) g_ClipInspectorFocus = ClipInspectorFocus::AdjustmentEnd;
     if (ImGui::MenuItem(clip.Enabled ? "Disable effect" : "Enable effect")) { auto edit = clip; edit.Enabled = !edit.Enabled; MirvCam_EditSequenceModifier(edit, nullptr); }
     std::vector<advancedfx::SequenceModifierClip> selectedClips;
     bool anyEnabled = false, anyDisabled = false;
     for (const auto &candidate : clips) {
      const std::uint64_t candidateSelectionId = candidate.Id ^ (std::uint64_t(1) << 62);
      if (!ImGui::NeoIsTimelineSpanSelected(candidateSelectionId)) continue;
      selectedClips.push_back(candidate);
      anyEnabled |= candidate.Enabled;
      anyDisabled |= !candidate.Enabled;
     }
     if (!selectedClips.empty()) {
      auto setSelectedEnabled = [&](bool enabled) {
       std::size_t changed = 0, failed = 0;
       for (auto &candidate : selectedClips) {
        if (candidate.Enabled == enabled) continue;
        candidate.Enabled = enabled;
        ++changed;
       }
       if (!MirvCam_EditSequenceModifiers(selectedClips))
        g_DocumentStatus = "The selected adjustments could not be updated atomically; their previous states were retained.";
       else
        g_DocumentStatus = std::to_string(changed) + (enabled
         ? " adjustment(s) enabled." : " adjustment(s) disabled.");
      };
      if (anyDisabled && ImGui::MenuItem("Enable selected"))
       setSelectedEnabled(true);
      if (anyEnabled && ImGui::MenuItem("Disable selected"))
       setSelectedEnabled(false);
     }
     if (ImGui::MenuItem("Delete adjustment") && MirvCam_RemoveSequenceModifier(clip.Id)) g_SelectedSequenceModifier = ~std::uint64_t(0);
     ImGui::EndPopup();
    }
    ImGui::PopID();
   }
   const bool editingFadeHandle = editFades && (inHovered || outHovered);
   if (!ghost && choose && haveMouse && !editingFadeHandle &&
       !ImGui::NeoIsTimelineSpanSelected(spanSelectionId))
   {
    if (g_SelectedSequenceModifier == clip.Id)
     g_SelectedSequenceModifier = ~std::uint64_t(0);
   }
   if (!ghost && !dragging && !groupDragging &&
       (choose || ((hovered || inHovered || outHovered) && ImGui::IsMouseClicked(0))) && haveMouse &&
       (ImGui::NeoIsTimelineSpanSelected(spanSelectionId) || editingFadeHandle))
   {
    SelectSequenceModifier(clip);
    if (!g_LockKeyTimes && !ImGui::GetIO().KeyShift && (!ImGui::GetIO().KeyAlt || selected))
    {
     duplicating = selected && ImGui::GetIO().KeyAlt;
     edge = -1;
     const int threshold = (std::max)(1, (visibleEnd - visibleStart) / 150);
     if (!duplicating)
      edge = PickClipModifierEdge(mouseTick, begin, end, in, out, threshold, editFades, inHovered, outHovered);
     std::vector<advancedfx::SequenceModifierClip> selectedGroup;
     if (!duplicating && edge <= 1 && !editFades)
     {
      for (const auto &candidate : clips)
       if (ImGui::NeoIsTimelineSpanSelected(candidate.Id ^ (std::uint64_t(1) << 62)))
        selectedGroup.push_back(candidate);
     }
     if (selectedGroup.size() > 1)
     {
      groupOriginal = selectedGroup;
      groupPending = selectedGroup;
      groupMouseStart = mouseTick;
      groupDragEdge = edge;
      groupDragging = true;
     }
     else
     {
      groupDragEdge = -1;
      original = pending = clip;
      dragging = !(editFades && edge < 0);
      mouseStart = mouseTick;
      if (editFades && edge < 0) dragging = false;
     }
     ImGui::NeoCancelSelection();
    }
   }
  }
  ImGui::EndNeoTimeLine();
 }
 g_AdjustmentDuplicateDrag = dragging && duplicating;
}
static std::uint64_t CameraClipModifierSpanSelectionId(std::uint64_t clipId, std::size_t index)
{
	std::uint64_t value = clipId ^ (std::uint64_t(index) + 0x9e3779b97f4a7c15ull +
		(clipId << 6) + (clipId >> 2));
	value ^= value >> 30;
	value *= 0xbf58476d1ce4e5b9ull;
	value ^= value >> 27;
	value *= 0x94d049bb133111ebull;
	value ^= value >> 31;
	return (value & 0x1fffffffffffffffull) | (std::uint64_t(1) << 61);
}
static void DrawCameraClipTrack(const std::function<int(double)> &tick, int visibleStart, int visibleEnd, bool &contextOpened)
{
	const bool wasOpen = g_SequencerSourcesOpen;
	const bool childrenOpen = ImGui::BeginNeoGroup("Camera sources", &g_SequencerSourcesOpen);
	if (wasOpen != g_SequencerSourcesOpen)
		ImGui::MarkIniSettingsDirty();
	auto clips = MirvCam_Clips();
	static std::uint64_t lastInspectorSelection = ~std::uint64_t(0);
	if (lastInspectorSelection != g_SelectedCameraClip)
	{
		lastInspectorSelection = g_SelectedCameraClip;
		if (lastInspectorSelection != ~std::uint64_t(0))
		{
			const auto spanId = lastInspectorSelection ^ (std::uint64_t(1) << 63);
			if (!ImGui::NeoIsTimelineSpanSelected(spanId))
			{
				ImGui::NeoClearTimelineSpanSelection();
				ImGui::NeoSetTimelineSpanSelected(spanId, true);
			}
		}
	}
	static std::uint64_t moving = ~std::uint64_t(0);
	static advancedfx::CameraClip originalMove, pendingMove;
	static int moveMouse = 0;
 static bool duplicateMove = false;
 static std::vector<advancedfx::CameraClip> groupMoveOriginal, groupMovePending;
 static int groupMoveMouse = 0;
 static bool groupMoving = false;
	// Envelope editing is independent of dragging the underlying source block.
	static std::uint64_t movingEnvelope = ~std::uint64_t(0);
	static advancedfx::CameraClip originalEnvelope, pendingEnvelope;
	static int envelopeMouse = 0, envelopeEdge = 0;
	int mouseTick = 0;
	const bool haveMouseTick =
		ImGui::GetNeoSequencerMouseFrame(&mouseTick, ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
	if (groupMoving)
	{
		bool valid = !g_LockKeyTimes && !ImGui::IsKeyPressed(ImGuiKey_Escape);
		for (const auto &item : groupMoveOriginal)
		{
			auto found = std::find_if(clips.begin(), clips.end(), [&](const auto &candidate) { return candidate.Id == item.Id; });
			valid = valid && found != clips.end() && *found == item;
		}
		if (!valid || (!ImGui::IsMouseDown(0) && !ImGui::IsMouseReleased(0)))
		{
			groupMoving = false;
			groupMoveOriginal.clear();
			groupMovePending.clear();
		}
		else if (haveMouseTick && ImGui::IsMouseDown(0))
		{
			groupMovePending = groupMoveOriginal;
			const int deltaTicks = mouseTick - groupMoveMouse;
			if (deltaTicks != 0 && !groupMoveOriginal.empty())
			{
				double anchorDemo = 0.0;
				if (!CinematicClock(groupMoveOriginal.front().Time, true, anchorDemo, SceneCachePreviewActive()))
					valid = false;
				else
				{
					double targetDemo = (std::max)(0.0, anchorDemo + deltaTicks * SceneTickInterval());
					std::vector<std::uint64_t> ignoredIds;
					ignoredIds.reserve(groupMoveOriginal.size());
					double earliestDemo = anchorDemo;
					for (const auto &item : groupMoveOriginal)
					{
						ignoredIds.push_back(item.Id);
						double currentDemo = 0.0;
						if (!CinematicClock(item.Time, true, currentDemo, SceneCachePreviewActive())) valid = false;
						else earliestDemo = (std::min)(earliestDemo, currentDemo);
					}
					targetDemo = SnapClipDemoTime(targetDemo, visibleStart, visibleEnd, true, groupMoveOriginal.front().Id);
					double deltaDemo = targetDemo - anchorDemo;
					deltaDemo = (std::max)(deltaDemo, -earliestDemo);
					for (auto &item : groupMovePending)
					{
						double currentDemo = 0.0;
						if (!CinematicClock(item.Time, true, currentDemo, SceneCachePreviewActive()) ||
							currentDemo + deltaDemo < 0.0 ||
							!CinematicClock(currentDemo + deltaDemo, false, item.Time, SceneCachePreviewActive()))
						{
							valid = false;
							break;
						}
					}
				}
				if (valid)
				{
					for (const auto &item : groupMovePending)
					{
						auto found = std::find_if(clips.begin(), clips.end(), [&](const auto &candidate) { return candidate.Id == item.Id; });
						if (found != clips.end()) *found = item;
					}
					std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) { return a.Time < b.Time; });
				}
				else
					groupMovePending = groupMoveOriginal;
			}
			ImGui::NeoCancelSelection();
		}
		else if (ImGui::IsMouseReleased(0))
		{
			if (groupMovePending != groupMoveOriginal && !MirvCam_EditClips(groupMovePending))
				g_DocumentStatus = "Group camera move rejected: the selected clips would violate edit-point or transition order.";
			groupMoving = false;
			groupMoveOriginal.clear();
			groupMovePending.clear();
		}
	}
	if (moving != ~std::uint64_t(0))
	{
		auto found = std::find_if(clips.begin(), clips.end(), [&](const auto &c) { return c.Id == moving; });
		if (found == clips.end() || g_SelectedCameraClip != moving || !(*found == originalMove) || g_LockKeyTimes ||
			ImGui::IsKeyPressed(ImGuiKey_Escape) || (!ImGui::IsMouseDown(0) && !ImGui::IsMouseReleased(0)))
			moving = ~std::uint64_t(0);
		else if (haveMouseTick && ImGui::IsMouseDown(0))
		{
			pendingMove = originalMove;
			double originalDemo = 0;
			if (mouseTick != moveMouse && CinematicClock(originalMove.Time, true, originalDemo, SceneCachePreviewActive())) {
    const double dest = (std::max)(0.0, originalDemo + (mouseTick - moveMouse) * SceneTickInterval());
    CinematicClock(SnapClipDemoTime(dest, visibleStart, visibleEnd, true, originalMove.Id), false, pendingMove.Time, SceneCachePreviewActive());
   }
   if (duplicateMove && !(pendingMove == originalMove)) {
    auto ghost = pendingMove; ghost.Id = ~std::uint64_t(0); clips.push_back(ghost);
   } else if (!duplicateMove) *found = pendingMove;
   std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b){return a.Time < b.Time;});
			ImGui::NeoCancelSelection();
		}
		else if (ImGui::IsMouseReleased(0))
		{
   if (!(pendingMove == originalMove)) {
    if (duplicateMove) pendingMove.Id = ~std::uint64_t(0);
    if (MirvCam_EditClip(pendingMove)) g_SelectedCameraClip = pendingMove.Id;
    else g_DocumentStatus = "Clip edit rejected: check neighboring clips, transition order and clip limit.";
   }
			moving = ~std::uint64_t(0);
		}
	}
	if (movingEnvelope != ~std::uint64_t(0))
	{
		auto found = std::find_if(clips.begin(), clips.end(),
			[&](const auto &c) { return c.Id == movingEnvelope; });
		if (found == clips.end() || !(*found == originalEnvelope) || g_LockKeyTimes || g_SelectedCameraClip != movingEnvelope ||
			ImGui::IsKeyPressed(ImGuiKey_Escape) ||
			(!ImGui::IsMouseDown(0) && !ImGui::IsMouseReleased(0)))
			movingEnvelope = ~std::uint64_t(0);
		else if (haveMouseTick && ImGui::IsMouseDown(0))
		{
			double originalDemo = 0, shifted = 0;
			const double edgeTime = originalEnvelope.TransitionStart() + (envelopeEdge == 1 ? originalEnvelope.Blend : 0.);
            if (CinematicClock(edgeTime, true, originalDemo, SceneCachePreviewActive()) &&
                CinematicClock((!ImGui::GetIO().KeyShift && mouseTick != envelopeMouse) ? advancedfx::TimelineTimebase().SnapTime(originalDemo + (mouseTick - envelopeMouse) * SceneTickInterval()) : originalDemo + (mouseTick - envelopeMouse) * SceneTickInterval(), false,
                    shifted, SceneCachePreviewActive()))
			{
				pendingEnvelope = originalEnvelope;
				if (envelopeEdge == 1)
					pendingEnvelope.Blend = (std::max)(0.0,
						shifted - originalEnvelope.TransitionStart());
				else
					pendingEnvelope.TransitionOffset =
						originalEnvelope.TransitionOffset + shifted - originalEnvelope.TransitionStart();
				*found = pendingEnvelope;
			}
			ImGui::NeoCancelSelection();
		}
		else if (ImGui::IsMouseReleased(0))
		{
			if (!(pendingEnvelope == originalEnvelope) && !MirvCam_EditClip(pendingEnvelope))
				g_DocumentStatus = "Transition edit rejected: envelope starts must remain in clip order.";
			movingEnvelope = ~std::uint64_t(0);
		}
	}
	for (size_t i = 0; i < clips.size(); ++i)
	{
		const auto &clip = clips[i];
		const int begin = tick(clip.Time);
		const int end = i + 1 < clips.size() ? tick(clips[i + 1].Time) : (std::max)(begin + 1, visibleEnd);
		if (begin > visibleEnd || end < visibleStart)
			continue;
		std::string label = CameraClipSourceName(clip.Campath, clip.Target);
		if (i && clip.Blend > 0) { char blend[64]; snprintf(blend, sizeof(blend),
			" | Transition %.2f s", clip.Blend); label += blend; }
  const bool ghost = clip.Id == ~std::uint64_t(0);
  const std::uint64_t spanSelectionId = ghost ? 0 : (clip.Id ^ (std::uint64_t(1) << 63));
  const bool selected = !ghost && (clip.Id == g_SelectedCameraClip ||
   ImGui::NeoIsTimelineSpanSelected(spanSelectionId));
  bool hovered = false;
		const bool choose = ImGui::NeoTimelineSpan(
			begin, end, IM_COL32(65, 126, 166, 230), label.c_str(), &hovered, true,
			selected || ghost, -1, true, !ghost, spanSelectionId);
  if (!ghost) {
   ImGui::PushID(("camera_context_" + std::to_string(clip.Id)).c_str());
   if (!contextOpened && hovered && ImGui::IsMouseClicked(1)) {
    contextOpened = true;
    if (!ImGui::NeoIsTimelineSpanSelected(spanSelectionId)) {
     ImGui::NeoClearTimelineSpanSelection();
     ImGui::NeoSetTimelineSpanSelected(spanSelectionId, true);
    }
    g_SelectedCameraClip = clip.Id; g_SelectedSequenceModifier = ~std::uint64_t(0); g_FocusCameraClipsResources = true;
    ImGui::NeoCancelSelection(); ImGui::OpenPopup("Clip options");
   }
   if (ImGui::BeginPopup("Clip options")) {
    if (ImGui::MenuItem("Edit start")) g_ClipInspectorFocus = ClipInspectorFocus::CameraStart;
    if (ImGui::MenuItem("Edit transition duration")) g_ClipInspectorFocus = ClipInspectorFocus::CameraTransition;
    std::vector<std::uint64_t> selectedClipIds;
    for (const auto &candidate : clips)
     if (ImGui::NeoIsTimelineSpanSelected(candidate.Id ^ (std::uint64_t(1) << 63)))
      selectedClipIds.push_back(candidate.Id);
    if (selectedClipIds.size() > 1) {
     const std::string action = "Delete selected camera clips (" + std::to_string(selectedClipIds.size()) + ")";
     if (ImGui::MenuItem(action.c_str()) && MirvCam_RemoveClips(selectedClipIds)) {
      if (std::find(selectedClipIds.begin(), selectedClipIds.end(), g_SelectedCameraClip) != selectedClipIds.end())
       g_SelectedCameraClip = ~std::uint64_t(0);
      ImGui::NeoClearTimelineSpanSelection();
     }
    } else if (ImGui::MenuItem("Delete camera clip") && MirvCam_RemoveClip(clip.Id)) {
     g_SelectedCameraClip = ~std::uint64_t(0);
     ImGui::NeoClearTimelineSpanSelection();
    }
    ImGui::EndPopup();
   }
   ImGui::PopID();
  }
		if (choose && !ImGui::NeoIsTimelineSpanSelected(spanSelectionId))
		{
			if (g_SelectedCameraClip == clip.Id)
				g_SelectedCameraClip = ~std::uint64_t(0);
		}
		else if (choose)
		{
			g_SelectedCameraClip = clip.Id;
   g_SelectedSequenceModifier = ~std::uint64_t(0);
			g_FocusCameraClipsResources = true;
			if (haveMouseTick && !g_LockKeyTimes && !ImGui::GetIO().KeyShift && (!ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyAlt) && (!ImGui::GetIO().KeyAlt || selected))
			{
    const bool selectedNow = ImGui::NeoIsTimelineSpanSelected(spanSelectionId);
    duplicateMove = selectedNow && ImGui::GetIO().KeyAlt;
    std::vector<advancedfx::CameraClip> selectedGroup;
    if (!duplicateMove && !ImGui::GetIO().KeyAlt)
    {
     for (const auto &candidate : clips)
      if (ImGui::NeoIsTimelineSpanSelected(candidate.Id ^ (std::uint64_t(1) << 63)))
       selectedGroup.push_back(candidate);
    }
    if (selectedGroup.size() > 1)
    {
     groupMoveOriginal = selectedGroup;
     groupMovePending = selectedGroup;
     groupMoveMouse = mouseTick;
     groupMoving = true;
    }
    else
    {
     moving = clip.Id;
     originalMove = pendingMove = clip;
     moveMouse = mouseTick;
    }
				ImGui::NeoCancelSelection();
			}
		}
	}
	// Render all transition envelopes on the SAME camera-source row. The
	// sequencer's groupHeader span mode supplies the parent row's exact Y,
	// eliminating the former one-row-per-transition clutter.
	for (size_t i = 1; i < clips.size(); ++i)
	{
		const auto &clip = clips[i];
		const int begin = tick(clip.TransitionStart());
		const int end = (std::max)(begin, tick(clip.TransitionStart() + clip.Blend));
		if (end < visibleStart || begin > visibleEnd)
			continue;
		const std::string caption = CameraClipSourceName(clip.Campath, clip.Target) +
			(begin == end ? " transition | Ctrl-drag marker to extend" :
			 " transition | Ctrl-drag to move; Ctrl-drag right edge to resize");
		// Default drags go to the camera clip. Only Ctrl+drag turns the
		// overlaid transition into an interactive target. Keeping the span
		// visible but inert avoids the lower clip's mouse events being stolen.
		const bool editEnvelope = !g_LockKeyTimes && clip.Id != ~std::uint64_t(0) && ((ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt &&
			movingEnvelope == ~std::uint64_t(0)) || movingEnvelope == clip.Id);
		const bool chose = ImGui::NeoTimelineSpan(begin, end, IM_COL32(66, 174, 205, 145),
			caption.c_str(), nullptr, false, clip.Id == g_SelectedCameraClip, -1, true, editEnvelope);
		if (chose && haveMouseTick)
		{
			moving = ~std::uint64_t(0); // The envelope takes precedence over the source block.
			movingEnvelope = clip.Id;
			originalEnvelope = pendingEnvelope = clip;
			envelopeMouse = mouseTick;
			envelopeEdge = begin == end || std::abs(mouseTick - end) <=
				(std::max)(2, (visibleEnd - visibleStart) / 180) ? 1 : 0;
			g_SelectedCameraClip = clip.Id;
   g_SelectedSequenceModifier = ~std::uint64_t(0);
			g_FocusCameraClipsResources = true;
			ImGui::NeoCancelSelection();
		}
	}
	if (!childrenOpen)
		return;
	static advancedfx::CameraClip dragClip, dragOriginal;
	static std::vector<std::size_t> dragIndices;
	static std::size_t dragIndex = 0;
	static int dragEdge = -1, dragMouse = 0;
	static std::uint64_t dragging = ~std::uint64_t(0);
	auto selected = std::find_if(clips.begin(), clips.end(),
		[](const auto &c) { return c.Id == g_SelectedCameraClip; });
	// An interrupted drag must not overwrite a later edit, undo, deletion or selection change.
	if (dragging != ~std::uint64_t(0) &&
		(selected == clips.end() || !(*selected == dragOriginal) || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
		 (!ImGui::IsMouseDown(0) && !ImGui::IsMouseReleased(0))))
	{
		dragging = ~std::uint64_t(0);
		dragIndices.clear();
	}
	if (selected != clips.end())
	{
		auto definitions = MirvCam_Modifiers();
		for (std::size_t i = 0; i < selected->Modifiers.size(); ++i)
		{
			auto source = dragging == selected->Id ? dragClip : *selected;
			if (i >= source.Modifiers.size()) break;
			auto &link = source.Modifiers[i];
			const auto definition = std::find_if(definitions.begin(), definitions.end(),
				[&](const auto &m) { return m.Id == link.Id; });
			const std::string label =
				(definition == definitions.end() ? std::string("Missing modifier") : definition->Name) +
				"##clip_modifier_" + std::to_string(i);
			if (!ImGui::BeginNeoTimelineEx(label.c_str(), nullptr, ImGuiNeoTimelineFlags_None))
				continue;
			const int begin = tick(source.Time + link.Begin), end = tick(source.Time + link.End);
			const int in = tick(source.Time + link.Begin + link.FadeIn);
			const int out = tick(source.Time + link.End - link.FadeOut);
			bool hovered = false, inHovered = false, outHovered = false;
			const bool editFades = !g_LockKeyTimes && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt;
			DrawClipModifierFades(begin, end, in, out, &inHovered, &outHovered, editFades);
			const std::uint64_t spanId = CameraClipModifierSpanSelectionId(selected->Id, i);
			const bool selectedSpan = ImGui::NeoIsTimelineSpanSelected(spanId);
			const std::uint64_t activeSpanId = editFades && (inHovered || outHovered) ? 0 : spanId;
			const bool choose = ImGui::NeoTimelineSpan(
				begin, end, link.Enabled ? IM_COL32(150, 105, 198, 210) : IM_COL32(95, 95, 95, 150),
				definition == definitions.end() ? "Missing modifier" : definition->Name.c_str(),
				&hovered, true, selectedSpan, -1, false, true, activeSpanId);
			ImGui::PushID(("camera_clip_modifier_context_" + std::to_string(spanId)).c_str());
			if (!contextOpened && hovered && ImGui::IsMouseClicked(1))
			{
				contextOpened = true;
				if (!ImGui::NeoIsTimelineSpanSelected(spanId))
				{
					ImGui::NeoClearTimelineSpanSelection();
					ImGui::NeoSetTimelineSpanSelected(spanId, true);
				}
				ImGui::NeoCancelSelection();
				ImGui::OpenPopup("Clip effect options");
			}
			if (ImGui::BeginPopup("Clip effect options"))
			{
				std::vector<std::size_t> selectedIndices;
				bool anyEnabled = false, anyDisabled = false;
				for (std::size_t j = 0; j < selected->Modifiers.size(); ++j)
				{
					if (!ImGui::NeoIsTimelineSpanSelected(CameraClipModifierSpanSelectionId(selected->Id, j)))
						continue;
					selectedIndices.push_back(j);
					anyEnabled |= selected->Modifiers[j].Enabled;
					anyDisabled |= !selected->Modifiers[j].Enabled;
				}
				if (selectedIndices.empty()) selectedIndices.push_back(i);
				auto editSelected = [&](bool enabled, bool unlink)
				{
					auto edit = *selected;
					if (unlink)
					{
						std::sort(selectedIndices.begin(), selectedIndices.end(), std::greater<std::size_t>());
						for (const auto index : selectedIndices)
							if (index < edit.Modifiers.size())
								edit.Modifiers.erase(edit.Modifiers.begin() + index);
					}
					else
						for (const auto index : selectedIndices)
							if (index < edit.Modifiers.size())
								edit.Modifiers[index].Enabled = enabled;
					if (MirvCam_EditClip(edit))
					{
						*selected = edit;
						if (unlink) ImGui::NeoClearTimelineSpanSelection();
						g_DocumentStatus = unlink
							? std::to_string(selectedIndices.size()) + " camera-clip effect(s) unlinked."
							: std::to_string(selectedIndices.size()) + (enabled
								? " camera-clip effect(s) enabled." : " camera-clip effect(s) disabled.");
					}
					else
						g_DocumentStatus = "The selected camera-clip effects could not be updated atomically.";
				};
				if (selectedIndices.size() > 1)
				{
					if (anyDisabled && ImGui::MenuItem("Enable selected effects"))
						editSelected(true, false);
					if (anyEnabled && ImGui::MenuItem("Disable selected effects"))
						editSelected(false, false);
					if (ImGui::MenuItem("Unlink selected effects"))
						editSelected(false, true);
				}
				else
				{
					if (ImGui::MenuItem(link.Enabled ? "Disable effect" : "Enable effect"))
						editSelected(!link.Enabled, false);
					if (ImGui::MenuItem("Unlink"))
						editSelected(false, true);
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();

			ImGui::FrameIndexType mouse = 0;
			const bool haveMouse = ImGui::GetNeoSequencerMouseFrame(
				&mouse, ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
			if ((hovered || inHovered || outHovered) && haveMouse && !g_LockKeyTimes &&
				dragging == ~std::uint64_t(0) && ImGui::IsMouseClicked(0) &&
				(choose || inHovered || outHovered))
			{
				const int threshold = (std::max)(1, (visibleEnd - visibleStart) / 150);
				const int edge = PickClipModifierEdge(mouse, begin, end, in, out, threshold,
					editFades, inHovered, outHovered);
				std::vector<std::size_t> indices;
				if (edge <= 1 && !editFades)
				{
					for (std::size_t j = 0; j < selected->Modifiers.size(); ++j)
						if (ImGui::NeoIsTimelineSpanSelected(CameraClipModifierSpanSelectionId(selected->Id, j)))
							indices.push_back(j);
				}
				if (indices.size() <= 1 || edge > 1 || editFades)
				{
					indices.clear();
					indices.push_back(i);
				}
				dragClip = dragOriginal = *selected;
				dragIndices = std::move(indices);
				dragIndex = i;
				dragEdge = edge;
				dragMouse = mouse;
				dragging = selected->Id;
				ImGui::NeoCancelSelection();
			}
			if (dragging == selected->Id && haveMouse && ImGui::IsMouseDown(0) &&
				std::find(dragIndices.begin(), dragIndices.end(), i) != dragIndices.end())
			{
				const double interval = SceneTickInterval();
				double delta = (mouse - dragMouse) * interval;
				if (delta != 0 && !ImGui::GetIO().KeyShift && !dragIndices.empty())
				{
					const auto anchorIndex = dragIndices.front();
					const auto &anchorLink = dragOriginal.Modifiers[anchorIndex];
					const double base = dragOriginal.Time + (dragEdge == 1 ? anchorLink.End : anchorLink.Begin);
					double demoTime = 0.0, client = 0.0;
					const std::vector<std::uint64_t> ignoredCameraIds{selected->Id};
					if (CinematicClock(base, true, demoTime, SceneCachePreviewActive()) &&
						CinematicClock(SnapClipDemoTime(demoTime + delta, visibleStart, visibleEnd,
							false, selected->Id, &ignoredCameraIds, nullptr), false, client, SceneCachePreviewActive()))
						delta = client - base;
				}
				if (dragIndices.size() > 1)
				{
					double minDelta = -1.0e100, maxDelta = 1.0e100;
					for (const auto index : dragIndices)
					{
						const auto &original = dragOriginal.Modifiers[index];
						if (dragEdge == 0)
						{
							minDelta = (std::max)(minDelta, -original.Begin);
							maxDelta = (std::min)(maxDelta, original.End - original.Begin - interval);
						}
						else if (dragEdge == 1)
							minDelta = (std::max)(minDelta, original.Begin + interval - original.End);
						else
							minDelta = (std::max)(minDelta, -original.Begin);
					}
					if (minDelta > maxDelta)
						delta = 0.0;
					else
						delta = std::clamp(delta, minDelta, maxDelta);
					for (const auto index : dragIndices)
					{
						auto &moved = dragClip.Modifiers[index];
						const auto &original = dragOriginal.Modifiers[index];
						moved = original;
						if (dragEdge == 0)
							moved.Begin = original.Begin + delta;
						else if (dragEdge == 1)
							moved.End = original.End + delta;
						else
						{
							moved.Begin = original.Begin + delta;
							moved.End = original.End + delta;
						}
						moved.FadeIn = (std::min)(moved.FadeIn, moved.End - moved.Begin);
						moved.FadeOut = (std::min)(moved.FadeOut, moved.End - moved.Begin);
					}
				}
				else
				{
					auto &moved = dragClip.Modifiers[i];
					const auto &original = dragOriginal.Modifiers[i];
					moved = original;
					if (dragEdge == 0)
						moved.Begin = std::clamp(original.Begin + delta, 0.0,
							original.End - (std::min)(interval, original.End - original.Begin));
					else if (dragEdge == 1)
						moved.End = (std::max)(original.Begin + interval, original.End + delta);
					else if (dragEdge == 2)
						moved.FadeIn = std::clamp(original.FadeIn + delta, 0.0, moved.End - moved.Begin);
					else if (dragEdge == 3)
						moved.FadeOut = std::clamp(original.FadeOut - delta, 0.0, moved.End - moved.Begin);
					else
					{
						moved.Begin = (std::max)(0.0, original.Begin + delta);
						moved.End = moved.Begin + original.End - original.Begin;
					}
					moved.FadeIn = (std::min)(moved.FadeIn, moved.End - moved.Begin);
					moved.FadeOut = (std::min)(moved.FadeOut, moved.End - moved.Begin);
				}
			}
			ImGui::EndNeoTimeLine();
		}
		if (dragging != ~std::uint64_t(0) && !ImGui::IsMouseDown(0))
		{
			if (dragging == selected->Id && !(dragClip == dragOriginal))
			{
				if (MirvCam_EditClip(dragClip))
					*selected = dragClip;
				else
					g_DocumentStatus = "Camera-clip effect timing edit rejected; previous values retained.";
			}
			dragging = ~std::uint64_t(0);
			dragIndices.clear();
		}
	}
	ImGui::EndNeoGroup();

}

static void DrawTransitionTrajectoryGraph(std::array<double, 3> &handleOut,
										  std::array<double, 3> &handleIn)
{
	// An uncomplicated projected handle editor. The origin/end and reference
	// controls are fixed; handle movement edits actual world-space offset axes.
	static int plane = 0;
	static float halfRange = 64;
	static std::uint64_t activeClip = ~std::uint64_t(0);
	static int activeHandle = -1;
	const char *planes[] = {"XY (top)", "XZ (side)", "YZ (side)"};
	ImGui::Combo("Graph plane", &plane, planes, 3);
	ImGui::SliderFloat("Graph scale (units)", &halfRange, 8, 2048, "%.0f");
	TextSecondary("Drag either control point. Switch planes to edit the third axis.");
	const int axes[3][2] = {{0, 1}, {0, 2}, {1, 2}};
	const int horizontal = axes[plane][0], vertical = axes[plane][1];
	const float width = (std::max)(240.0f, ImGui::GetContentRegionAvail().x);
	const ImVec2 size(width, 180);
	ImGui::InvisibleButton("##transition_bezier_graph", size, ImGuiButtonFlags_MouseButtonLeft);
	const ImVec2 origin = ImGui::GetItemRectMin(), end = ImGui::GetItemRectMax();
	const ImVec2 a(origin.x + 24, end.y - 24), b(end.x - 24, origin.y + 24);
	const float pixelsPerUnit = (std::min)(size.x, size.y) * 0.42f / halfRange;
	auto baseline = [&](double t) {
		return ImVec2(float(a.x + (b.x - a.x) * t), float(a.y + (b.y - a.y) * t));
	};
	auto move = [&](const std::array<double, 3> &handle, double t) {
		auto p = baseline(t);
		p.x += float(handle[horizontal]) * pixelsPerUnit;
		p.y -= float(handle[vertical]) * pixelsPerUnit;
		return p;
	};
	ImVec2 p1 = move(handleOut, 1.0 / 3.0), p2 = move(handleIn, 2.0 / 3.0);
	const ImVec2 cursor = ImGui::GetIO().MousePos;
	auto distanceSquared = [&](const ImVec2 &p) {
		const float dx = p.x - cursor.x, dy = p.y - cursor.y;
		return dx * dx + dy * dy;
	};
	if (activeClip != g_SelectedCameraClip || !ImGui::IsMouseDown(0))
	{
		activeHandle = -1;
		activeClip = g_SelectedCameraClip;
	}
	if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0))
	{
		const float d1 = distanceSquared(p1), d2 = distanceSquared(p2);
		if ((std::min)(d1, d2) < 16 * 16)
			activeHandle = d1 <= d2 ? 0 : 1;
	}
	if (activeHandle >= 0 && ImGui::IsMouseDown(0) && pixelsPerUnit > 0)
	{
		auto &handle = activeHandle == 0 ? handleOut : handleIn;
		const auto delta = ImGui::GetIO().MouseDelta;
		handle[horizontal] = std::clamp(handle[horizontal] + double(delta.x / pixelsPerUnit), -1e6, 1e6);
		handle[vertical] = std::clamp(handle[vertical] - double(delta.y / pixelsPerUnit), -1e6, 1e6);
		p1 = move(handleOut, 1.0 / 3.0);
		p2 = move(handleIn, 2.0 / 3.0);
	}
	ImDrawList *draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(origin, end, IM_COL32(23, 28, 38, 245), 5);
	draw->PushClipRect(origin, end, true);
	for (int n = 1; n < 4; ++n)
	{
		const float x = origin.x + size.x * n / 4, y = origin.y + size.y * n / 4;
		draw->AddLine(ImVec2(x, origin.y), ImVec2(x, end.y), IM_COL32(100, 115, 135, 60));
		draw->AddLine(ImVec2(origin.x, y), ImVec2(end.x, y), IM_COL32(100, 115, 135, 60));
	}
	draw->AddLine(a, b, IM_COL32(155, 155, 160, 100), 1.3f);
	draw->AddLine(a, p1, IM_COL32(190, 165, 255, 160));
	draw->AddLine(p2, b, IM_COL32(190, 165, 255, 160));
	ImVec2 last = a;
	for (int i = 1; i <= 64; ++i)
	{
		const double t = i / 64.0, u = 1 - t;
		const ImVec2 point(
			float(u*u*u*a.x + 3*u*u*t*p1.x + 3*u*t*t*p2.x + t*t*t*b.x),
			float(u*u*u*a.y + 3*u*u*t*p1.y + 3*u*t*t*p2.y + t*t*t*b.y));
		draw->AddLine(last, point, IM_COL32(130, 198, 255, 245), 2.5f);
		last = point;
	}
	draw->AddCircleFilled(a, 4, IM_COL32(80, 215, 170, 255));
	draw->AddCircleFilled(b, 4, IM_COL32(80, 215, 170, 255));
	draw->AddCircleFilled(p1, 7, IM_COL32(210, 155, 255, 255));
	draw->AddCircleFilled(p2, 7, IM_COL32(255, 189, 120, 255));
	draw->AddCircle(p1, 10, IM_COL32(210, 155, 255, 190));
	draw->AddCircle(p2, 10, IM_COL32(255, 189, 120, 190));
	draw->PopClipRect();
	TextSecondary("Projected offset handles: %s. Dashed in-world preview shows the actual path.", planes[plane]);
}

static void DrawCameraModifierLibrary(bool showHeader = true);
static void DrawSharedSequenceAdjustmentInspectorContents()
{
	double demo = 0;
	bool mapping = GetCurrentDemoTime(demo);
	const auto scene = GetSceneCacheTimelineSnapshot();
	if (scene.Preview) { demo = scene.Cursor; mapping = scene.HasFrames; }
	const double interval = SceneTickInterval();
	mapping = mapping && std::isfinite(interval) && interval > 0;
	if (MirvCam_SequencePreviewActive()) {
		double mapped = 0;
		if (CinematicClock(MirvCam_SequencePreviewTime(), true, mapped, SceneCachePreviewActive())) demo = mapped;
		else mapping = false;
	} else if (MirvCampathPreview_IsActive()) {
		double mapped = 0;
		if (CinematicClock(MirvCampathPreview_GetTime() + g_Hook_VClient_RenderView.m_CamPath.GetOffset(), true, mapped, SceneCachePreviewActive())) demo = mapped;
		else mapping = false;
	}
	const auto definitions = MirvCam_Modifiers();
	auto clips = MirvCam_SequenceModifiers();
	const auto definition = std::find_if(definitions.begin(), definitions.end(), [](const auto &m) { return m.Id == g_SelectedModifierDefinition; });
	auto addAtPlayhead = [&](advancedfx::SequenceModifierClip clip, double duration)
	{
		clip.Id = ~std::uint64_t(0);
		if (!CinematicClock(ImGui::GetIO().KeyShift ? demo : advancedfx::TimelineTimebase().SnapTime(demo), false, clip.Begin, SceneCachePreviewActive())) return false;
		clip.End = clip.Begin + duration;
		clip.Track = FreeModifierTrack(clip, clips);
		if (clip.Track < 0 || !MirvCam_EditSequenceModifier(clip, nullptr)) return false;
		SelectSequenceModifier(clip);
		return true;
	};
	ImGui::BeginChild("##shared_sequence_adjustment_inspector", ImVec2(0, 0), false);
 auto found = std::find_if(clips.begin(), clips.end(), [](const auto &c){return c.Id == g_SelectedSequenceModifier;});
 if (found != clips.end())
 {
  auto clip = *found;
  static std::uint64_t gesture = 0, lastId = ~std::uint64_t(0);
  static advancedfx::SequenceModifierClip baseline;
  static int beginTick = 0, endTick = 0, trackNumber = 1;
  static double fadeIn = 0, fadeOut = 0;
  if (lastId != clip.Id || !(baseline == clip))
  {
   lastId = clip.Id; baseline = clip; gesture = 0;
   double start = 0, end = 0;
   if (mapping && CinematicClock(clip.Begin, true, start, SceneCachePreviewActive()) && CinematicClock(clip.End, true, end, SceneCachePreviewActive()))
   {beginTick = AdjustmentTick(start, interval); endTick = AdjustmentTick(end, interval);}
   trackNumber = clip.Track + 1; fadeIn = clip.FadeIn; fadeOut = clip.FadeOut;
  }
  if (!ImGui::IsMouseDown(0)) gesture = 0;
  ImGui::Separator();
  ImGui::SeparatorText("Influence");
  TextSecondary("Selected adjustment properties (live)");
  bool changed = ImGui::Checkbox("Adjustment enabled", &clip.Enabled);
  float influence = float(clip.Influence);
  if (ImGui::SliderFloat("Adjustment influence", &influence, 0, 1, "%.2f")) {clip.Influence = influence; changed = true;}
  ImGui::BeginDisabled(!mapping || g_LockKeyTimes);
  ImGui::SeparatorText("Timing");
  FocusClipField(ClipInspectorFocus::AdjustmentStart);
  ImGui::InputInt("Adjustment start tick", &beginTick);
  if (ImGui::IsItemDeactivatedAfterEdit())
  {double next; if (beginTick >= 0 && CinematicClock(beginTick * interval, false, next, SceneCachePreviewActive())) {clip.Begin = next; changed = true;}}
  FocusClipField(ClipInspectorFocus::AdjustmentEnd);
  ImGui::InputInt("Adjustment end tick", &endTick);
  if (ImGui::IsItemDeactivatedAfterEdit())
  {double next; if (endTick >= 0 && CinematicClock(endTick * interval, false, next, SceneCachePreviewActive())) {clip.End = next; changed = true;}}
  if(advancedfx::TimelineTimebase().Mode==2) {
   double beats=(clip.End-clip.Begin)/advancedfx::TimelineTimebase().Beat();
   if(ImGui::InputDouble("Adjustment duration (beats)",&beats,0,0,"%.4f",ImGuiInputTextFlags_EnterReturnsTrue)) {clip.End=clip.Begin+beats*advancedfx::TimelineTimebase().Beat();changed=true;}
   double bars=(clip.End-clip.Begin)/advancedfx::TimelineTimebase().Bar();
   if(ImGui::InputDouble("Adjustment duration (bars)",&bars,0,0,"%.4f",ImGuiInputTextFlags_EnterReturnsTrue)) {clip.End=clip.Begin+bars*advancedfx::TimelineTimebase().Bar();changed=true;}
  }
  ImGui::EndDisabled();
  ImGui::InputInt("Adjustment track (1-8)", &trackNumber);
  if (ImGui::IsItemDeactivatedAfterEdit()) {clip.Track = trackNumber >= 1 && trackNumber <= advancedfx::SequenceModifierClip::MaxTracks ? trackNumber - 1 : -1; changed = true;}
  ImGui::InputDouble("Adjustment fade in (s)", &fadeIn, 0, 0, "%.3f");
  if (ImGui::IsItemDeactivatedAfterEdit()) {clip.FadeIn = fadeIn; changed = true;}
  ImGui::InputDouble("Adjustment fade out (s)", &fadeOut, 0, 0, "%.3f");
  if (ImGui::IsItemDeactivatedAfterEdit()) {clip.FadeOut = fadeOut; changed = true;}
  if (changed)
  {
   if (clip.End > clip.Begin)
   {clip.FadeIn = (std::min)(clip.FadeIn, clip.End - clip.Begin); clip.FadeOut = (std::min)(clip.FadeOut, clip.End - clip.Begin);}
   if (MirvCam_EditSequenceModifier(clip, &gesture)) {baseline = clip; g_DocumentStatus = "Adjustment updated.";}
   else {lastId = ~std::uint64_t(0); g_DocumentStatus = "Adjustment rejected: check timing, fades, or track overlap.";}
  }
  ImGui::BeginDisabled(!mapping);
  ImGui::SeparatorText("Effect and actions");
  if (ImGui::Button("Duplicate adjustment at playhead"))
   g_DocumentStatus = addAtPlayhead(*found, found->End - found->Begin) ? "Adjustment duplicated." : "No free track at the playhead.";
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Remove adjustment") && MirvCam_RemoveSequenceModifier(found->Id)) g_SelectedSequenceModifier = ~std::uint64_t(0);
  if (ImGui::Button("Make effect unique"))
  {
   advancedfx::SequenceModifierClip unique;
   if (MirvCam_MakeSequenceModifierUnique(found->Id, unique)) {SelectSequenceModifier(unique); g_DocumentStatus = "Adjustment now has its own effect definition.";}
   else g_DocumentStatus = "Could not duplicate the effect (definition limit).";
  }
  if (ImGui::Button("Edit adjustment effect")) {g_SelectedModifierDefinition = found->Definition; g_FocusModifierLibrary = true; SetEditorInspectorContext(5);}
  ImGui::SameLine();
  if (ImGui::Button("Use chosen effect") && definition != definitions.end())
  {clip.Definition = definition->Id; if (MirvCam_EditSequenceModifier(clip, nullptr)) g_DocumentStatus = "Adjustment effect updated.";}
  if (ImGui::Button("Deselect adjustment")) g_SelectedSequenceModifier = ~std::uint64_t(0);
 }
 else TextSecondary("Select an adjustment clip to inspect its timing, fades and influence.");
 ImGui::TextWrapped("%s", g_DocumentStatus.c_str());
 
	ImGui::EndChild();
}

static void DrawSequenceModifierPanel(bool mapping, double demo, double interval, bool showHeader = true)
{
 // Reveal on selection, but allow the user to collapse the section again.
 static std::uint64_t lastRevealed = ~std::uint64_t(0);
 if (showHeader)
 {
  if (g_SelectedSequenceModifier != lastRevealed && g_SelectedSequenceModifier != ~std::uint64_t(0))
   ImGui::SetNextItemOpen(true, ImGuiCond_Always);
  lastRevealed = g_SelectedSequenceModifier;
  if (!ImGui::CollapsingHeader("Sequence modifier clips")) return;
 }
 ImGui::PushID("sequence_modifier_panel");
 ImGui::TextUnformatted("Sequence adjustments");
 TextSecondary("Independent clips affect the evaluated sequence, including transitions. Higher tracks apply last.");
 const auto definitions = MirvCam_Modifiers();
 auto clips = MirvCam_SequenceModifiers();
 if (std::none_of(clips.begin(), clips.end(), [](const auto &clip) { return clip.Id == g_SelectedSequenceModifier; }))
  g_SelectedSequenceModifier = ~std::uint64_t(0);
 const auto definition = std::find_if(definitions.begin(), definitions.end(), [](const auto &m){return m.Id == g_SelectedModifierDefinition;});
 if (!ImGui::BeginTable("##sequence_adjustment_layout", 1, ImGuiTableFlags_BordersInnerV)) { ImGui::PopID(); return; }
 ImGui::TableSetupColumn("Adjustments", ImGuiTableColumnFlags_WidthStretch);
 ImGui::TableNextRow();
 ImGui::TableSetColumnIndex(0);
 ImGui::BeginChild("##sequence_adjustment_list", ImVec2(0, 0), true);
 if (ImGui::BeginCombo("Adjustment effect", definition == definitions.end() ? "Choose an effect" : definition->Name.c_str()))
 {
  for (const auto &m : definitions)
  {
   ImGui::PushID(std::to_string(m.Id).c_str());
   if (ImGui::Selectable(m.Name.c_str(), m.Id == g_SelectedModifierDefinition))
   {g_SelectedModifierDefinition = m.Id; g_FocusModifierLibrary = false;}
   ImGui::PopID();
  }
  ImGui::EndCombo();
 }
 auto addAtPlayhead = [&](advancedfx::SequenceModifierClip clip, double duration)
 {
  clip.Id = ~std::uint64_t(0);
  if (!CinematicClock(ImGui::GetIO().KeyShift ? demo : advancedfx::TimelineTimebase().SnapTime(demo), false, clip.Begin, SceneCachePreviewActive())) return false;
  clip.End = clip.Begin + duration;
  clip.Track = FreeModifierTrack(clip, clips);
  if (clip.Track < 0 || !MirvCam_EditSequenceModifier(clip, nullptr)) return false;
  SelectSequenceModifier(clip);
  return true;
 };
 ImGui::BeginDisabled(!mapping || definition == definitions.end());
 if (ImGui::Button("Add modifier clip at playhead"))
 {
  advancedfx::SequenceModifierClip clip;
  clip.Definition = g_SelectedModifierDefinition;
  if (definition != definitions.end())
  {
   const double duration = definition->Settings.End - definition->Settings.Begin;
   clip.FadeIn = (std::min)(1.0, definition->Settings.FadeIn / duration);
   clip.FadeOut = (std::min)(1.0, definition->Settings.FadeOut / duration);
  }
  g_DocumentStatus = addAtPlayhead(clip, 1.0) ? "Modifier clip added." : "Could not add adjustment: check clock, effect or free tracks.";
 }
 ImGui::EndDisabled();
 if (definitions.empty())
	TextSecondary("Create or choose a shared effect in Editor > Effects; edit its properties in HLAE Inspector > Effect.");
else if (clips.empty())
	TextSecondary("No sequence adjustments yet. Choose an effect and add a clip at the playhead.");
 for (const auto &clip : clips)
 {
  const auto m = std::find_if(definitions.begin(), definitions.end(), [&](const auto &d){return d.Id == clip.Definition;});
  const std::string label = "Track " + std::to_string(clip.Track + 1) + ": " + (m == definitions.end() ? "Missing modifier" : m->Name) + "##adjustment_" + std::to_string(clip.Id);
  if (ImGui::Selectable(label.c_str(), clip.Id == g_SelectedSequenceModifier)) SelectSequenceModifier(clip);
 }
 ImGui::EndChild();
 
 ImGui::EndTable();
 ImGui::PopID();
}
static void DrawCameraClipsPanel()
{
	TextSecondary("Enable the sequence to play its clips; preview navigation remains independent.");
	DrawOverlayHint("You can use free camera to edit shots while playback stays enabled. Cached preview supplies the scene and clock.");
	TextSecondary("Drag clips to move; Ctrl-drag transition or fade edges; right-click for options.");
	DrawOverlayHint("Alt-drag duplicates; Shift bypasses snapping. Ctrl-drag adjusts transition edges or fade markers, including zero-duration markers.");
	ImGui::BeginDisabled(!g_ShowCameraGuides);
	ImGui::Checkbox("Show transition guides in 3D", &g_ShowTransitionGuide);
	ImGui::EndDisabled();
	if (!g_ShowCameraGuides)
		DrawOverlayHint("Enable Show camera guides in Cameras > Display to draw transitions. "
			"Amber: transition; cyan: selected transition; labels mark the sampled start and end. "
			"Editor only, hidden during recording. Moving/aimed cameras need Scene Cache history.");
	else
		DrawOverlayHint("Amber: transition; cyan: selected transition; labels mark the sampled start and end. "
			"Editor only, hidden during recording. Moving/aimed cameras need Scene Cache history.");
	if (SceneCachePreviewActive())
		TextSecondary("Smooth cached aiming requires recorded camera samples and cached targets.");
		DrawOverlayHint("Recorded tracking preserves observed aiming. Without camera samples, aiming is unsmoothed. Re-record after editing a camera, and include the targets in the cache.");
	auto &clipStatus = GetCameraClipEditorDraft().Status;
	bool enabled = MirvCam_SequenceEnabled();
	if (ImGui::Checkbox("Enable camera sequence", &enabled) && !MirvCam_EnableSequence(enabled))
		g_DocumentStatus = "Add a camera clip first, and use the demo session it belongs to.";
	if (enabled)
	{
		auto input = g_Hook_VClient_RenderView.m_MirvInput;
		TextSecondary(MirvCampathPreview_IsActive()
								? "Sequence enabled; preview temporarily overrides the view."
							: input && input->GetCameraControlMode()
								? "Sequence enabled; free camera temporarily overrides the view."
								: "Sequence enabled; following the demo/cache clock.");
	}
	double demo = 0;
	bool mapping = GetCurrentDemoTime(demo);
	const auto scene = GetSceneCacheTimelineSnapshot();
	if (scene.Preview)
	{
		demo = scene.Cursor;
		mapping = scene.HasFrames;
	}
	const double interval = SceneTickInterval();
	mapping = mapping && std::isfinite(interval) && interval > 0;
 if (MirvCam_SequencePreviewActive())
 {
  double mapped = 0;
  if (CinematicClock(MirvCam_SequencePreviewTime(), true, mapped, SceneCachePreviewActive())) demo = mapped;
  else mapping = false;
 }
 else if (MirvCampathPreview_IsActive())
 {
  double mapped = 0;
  if (CinematicClock(MirvCampathPreview_GetTime() + g_Hook_VClient_RenderView.m_CamPath.GetOffset(), true, mapped, SceneCachePreviewActive())) demo = mapped;
  else mapping = false;
 }
 // Camera clip sources and transition envelopes are edited here; sequence adjustments have their own Sequencer inspector.
	auto clips = MirvCam_Clips();
	auto &draft = GetCameraClipEditorDraft();
	auto &loaded = draft.Loaded;
	auto &tick = draft.Tick;
	auto &blend = draft.Blend;
	auto &transitionOffset = draft.TransitionOffset;
	auto &blendCurve = draft.BlendCurve;
	auto &rotationCurve = draft.RotationCurve;
	auto &fovCurve = draft.FovCurve;
	auto &freezeOutgoing = draft.FreezeOutgoing;
	auto &curvedPath = draft.CurvedPath;
	auto &handleOut = draft.HandleOut;
	auto &handleIn = draft.HandleIn;
	auto &campath = draft.Campath;
	auto &target = draft.Target;
	if (!draft.TargetInitialized) { target = g_Hook_VClient_RenderView.m_CamPaths.GetId(g_Hook_VClient_RenderView.m_CamPaths.GetActive()); draft.TargetInitialized = true; }
	auto &loadedValue = draft.LoadedValue;
	auto &gesture = draft.Gesture;
	auto &loadedTick = draft.LoadedTick;
	auto &musicalDraftDemo = draft.MusicalDraftDemo;
	if (!ImGui::IsMouseDown(0)) gesture = 0;
	auto found =
		std::find_if(clips.begin(), clips.end(), [](const auto &c) { return c.Id == g_SelectedCameraClip; });
	if (found != clips.end() && mapping &&
		(loaded != g_SelectedCameraClip || found->Time != loadedValue.Time ||
		 found->Blend != loadedValue.Blend || found->BlendCurve != loadedValue.BlendCurve ||
		 found->TransitionOffset != loadedValue.TransitionOffset ||
		 found->RotationCurve != loadedValue.RotationCurve || found->FovCurve != loadedValue.FovCurve ||
		 found->FreezeOutgoing != loadedValue.FreezeOutgoing || found->CurvedPath != loadedValue.CurvedPath ||
		 found->HandleOut != loadedValue.HandleOut || found->HandleIn != loadedValue.HandleIn ||
		 found->Target != loadedValue.Target || found->Campath != loadedValue.Campath))
	{
		loadedValue = *found;
		loaded = g_SelectedCameraClip;
        musicalDraftDemo = -1.;
  gesture = 0;
		double clipDemo = 0;
		CinematicClock(found->Time, true, clipDemo, SceneCachePreviewActive());
		tick = loadedTick = (std::max)(0, int(llround(clipDemo / interval)));
		blend = found->Blend;
		transitionOffset = found->TransitionOffset;
		blendCurve = found->BlendCurve;
		rotationCurve = found->RotationCurve;
		fovCurve = found->FovCurve;
		freezeOutgoing = found->FreezeOutgoing;
		curvedPath = found->CurvedPath;
		handleOut = found->HandleOut;
		handleIn = found->HandleIn;
		campath = found->Campath;
		target = found->Target;
	}
	if(found==clips.end())g_SelectedCameraClip=~std::uint64_t(0);
	const bool editing=found!=clips.end();
	if (!ImGui::BeginTable("##camera_clip_editor_layout", 1, ImGuiTableFlags_BordersInnerV))
		return;
	ImGui::TableSetupColumn("Camera clips", ImGuiTableColumnFlags_WidthStretch);
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::TextUnformatted("Camera clip list");
	TextSecondary("%zu clips | select one to edit its source and transition", clips.size());
	const float cameraClipListHeight = (std::max)(60.0f, ImGui::GetContentRegionAvail().y - 92.0f);
	if (ImGui::BeginChild("##camera_clip_list", ImVec2(0, cameraClipListHeight), true))
	{
		for (const auto &candidate : clips)
		{
			double startDemo = 0.0;
			const bool haveTick = CinematicClock(candidate.Time, true, startDemo, SceneCachePreviewActive());
			const std::string label = (haveTick ? ("Tick " + std::to_string(AdjustmentTick(startDemo, interval)) + " | ") : std::string()) +
				CameraClipSourceName(candidate.Campath, candidate.Target) +
				(candidate.Blend > 0.0 ? (" | " + std::to_string(candidate.Blend) + "s") : std::string()) +
				"##camera_clip_" + std::to_string(candidate.Id);
			ImGui::PushID(("camera_clip_item_" + std::to_string(candidate.Id)).c_str());
			if (ImGui::Selectable(label.c_str(), candidate.Id == g_SelectedCameraClip))
			{
				g_SelectedCameraClip = candidate.Id;
				g_SelectedSequenceModifier = ~std::uint64_t(0);
				SetEditorInspectorContext(3);
			}
			if (ImGui::BeginPopupContextItem("camera_clip_context"))
			{
				if (ImGui::MenuItem("Open in Inspector"))
				{
					g_SelectedCameraClip = candidate.Id;
					g_SelectedSequenceModifier = ~std::uint64_t(0);
					SetEditorInspectorContext(3);
				}
				if (ImGui::MenuItem("Delete clip"))
				{
					if (MirvCam_RemoveClip(candidate.Id) && g_SelectedCameraClip == candidate.Id)
						g_SelectedCameraClip = ~std::uint64_t(0);
					g_SequencerNeedsRefresh = true;
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();
		}
		if (clips.empty())
			TextSecondary("No camera clips yet. Create a clip at the playhead to begin a sequence.");
	}
	ImGui::EndChild();
	if(editing && ImGui::Button("New clip"))
	{
		g_SelectedCameraClip=loaded=~std::uint64_t(0);
        musicalDraftDemo = -1.;
		blend = transitionOffset = 0;
		blendCurve = rotationCurve = fovCurve = 0;
		freezeOutgoing = true;
		curvedPath = false;
		handleOut = handleIn = {{0, 0, 0}};
		clipStatus="Choose a start tick and source, then add the new camera clip.";
	}
	if (ImGui::Button("New camera clip at playhead") && mapping)
	{
        // The panel already resolved the exact active sequence/cached/campath clock.
        const auto &grid=advancedfx::TimelineTimebase();
        const bool musical=grid.Mode==2 && grid.Snap && !ImGui::GetIO().KeyShift;
        const double playheadDemo=musical ? grid.SnapTime(demo) : demo;
        if (std::isfinite(playheadDemo) && playheadDemo>=0 && playheadDemo/interval<=INT_MAX)
        {
            musicalDraftDemo=musical ? playheadDemo : -1.;
            tick=AdjustmentTick(playheadDemo,interval);
			g_SelectedCameraClip = loaded = ~std::uint64_t(0);
			blend = transitionOffset = 0;
			blendCurve = rotationCurve = fovCurve = 0;
			freezeOutgoing = true;
			curvedPath = false;
			handleOut = handleIn = {{0, 0, 0}};
			clipStatus = "Start tick set to playhead; choose a source and press Add camera clip.";
		}
	}

			ImGui::EndTable();

	TextSecondary("Edit points and transition envelopes are independent.");
	DrawOverlayHint("Envelopes may overlap: a later transition blends from the prior composite, and Freeze outgoing captures it at the boundary. Envelope starts must retain edit-point order. The first clip provides pre-roll and has no incoming transition. Save the cinematic project to preserve timing, handles and easing.");
	if (!clipStatus.empty())
		ImGui::TextWrapped("%s", clipStatus.c_str());
	if (!mapping)
		TextSecondary("Demo tick mapping is unavailable.");
}
static bool OverlayButtonRowFits(const char *const *labels, std::size_t count)
{
 const ImGuiStyle &style = ImGui::GetStyle();
 float required = count > 1 ? style.ItemSpacing.x * float(count - 1) : 0.0f;
 for (std::size_t i = 0; i < count; ++i)
  required += ImGui::CalcTextSize(labels[i]).x + 2.0f * style.FramePadding.x;
 required += (std::max)(1.0f, style.FramePadding.x * 0.25f);
 return ImGui::GetContentRegionAvail().x >= required;
}

template <typename Draw>
static bool OverlayLabeledField(const char *label, float minimumControlWidth, Draw draw)
{
 const ImGuiStyle &style = ImGui::GetStyle();
 const float availableWidth = ImGui::GetContentRegionAvail().x;
 const float labelWidth = ImGui::CalcTextSize(label).x + style.ItemInnerSpacing.x;
 const float defaultWidth = ImGui::CalcItemWidth();
 if (defaultWidth + labelWidth <= availableWidth + 1.0f)
  return draw(label);
 const float fittedWidth = availableWidth - labelWidth - style.ItemInnerSpacing.x;
 if (fittedWidth >= minimumControlWidth)
 {
  ImGui::SetNextItemWidth(fittedWidth);
  return draw(label);
 }
 ImGui::TextWrapped("%s", label);
 ImGui::PushID(label);
 ImGui::SetNextItemWidth(-FLT_MIN);
 const std::string hiddenLabel = std::string("##overlay_field:") + label;
 const bool changed = draw(hiddenLabel.c_str());
 ImGui::PopID();
 return changed;
}
static bool OverlayInputDouble(const char *label, double *value, double step=0.0,
 double stepFast=0.0, const char *format="%.6f", ImGuiInputTextFlags flags=0)
{
 const float minimumWidth=(std::max)(72.0f*g_UiScale,4.5f*ImGui::GetFontSize());
 return OverlayLabeledField(label,minimumWidth,[&](const char *itemLabel)
 { return ImGui::InputDouble(itemLabel,value,step,stepFast,format,flags); });
}
static bool OverlayInputInt(const char *label,int *value,int step=1,int stepFast=100,
 ImGuiInputTextFlags flags=0)
{
 const float minimumWidth=(std::max)(64.0f*g_UiScale,4.0f*ImGui::GetFontSize());
 return OverlayLabeledField(label,minimumWidth,[&](const char *itemLabel)
 { return ImGui::InputInt(itemLabel,value,step,stepFast,flags); });
}
static bool OverlayInputText(const char *label,char *buffer,std::size_t bufferSize,
 ImGuiInputTextFlags flags=0)
{
 const float minimumWidth=(std::max)(96.0f*g_UiScale,5.0f*ImGui::GetFontSize());
 return OverlayLabeledField(label,minimumWidth,[&](const char *itemLabel)
 { return ImGui::InputText(itemLabel,buffer,bufferSize,flags); });
}
static bool OverlayInputScalarN(const char *label,ImGuiDataType dataType,void *values,int components,
 const void *step=nullptr,const void *stepFast=nullptr,const char *format=nullptr,
 ImGuiInputTextFlags flags=0)
{
 const float minimumWidth=(std::max)(150.0f*g_UiScale,6.5f*ImGui::GetFontSize());
 return OverlayLabeledField(label,minimumWidth,[&](const char *itemLabel)
 { return ImGui::InputScalarN(itemLabel,dataType,values,components,step,stepFast,format,flags); });
}
static bool OverlayCombo(const char *label,int *currentItem,const char *const items[],
 int itemCount,int popupMaxHeight=-1)
{
 const float minimumWidth=(std::max)(100.0f*g_UiScale,5.0f*ImGui::GetFontSize());
 return OverlayLabeledField(label,minimumWidth,[&](const char *itemLabel)
 { return ImGui::Combo(itemLabel,currentItem,items,itemCount,popupMaxHeight); });
}
static bool OverlaySliderFloat(const char *label,float *value,float minimum,float maximum,
 const char *format="%.3f",ImGuiSliderFlags flags=0)
{
 const float minimumWidth=(std::max)(100.0f*g_UiScale,5.0f*ImGui::GetFontSize());
 return OverlayLabeledField(label,minimumWidth,[&](const char *itemLabel)
 { return ImGui::SliderFloat(itemLabel,value,minimum,maximum,format,flags); });
}
static bool OverlayCheckbox(const char *label,bool *value)
{
 const ImGuiStyle &style=ImGui::GetStyle();
 const float required=ImGui::GetFrameHeight()+style.ItemInnerSpacing.x+ImGui::CalcTextSize(label).x;
 if(required<=ImGui::GetContentRegionAvail().x) return ImGui::Checkbox(label,value);
 ImGui::PushID(label);
 const bool changed=ImGui::Checkbox("##value",value);
 ImGui::SameLine();
 ImGui::TextWrapped("%s",label);
 const bool labelClicked=ImGui::IsItemClicked();
 ImGui::PopID();
 if(labelClicked) *value=!*value;
 return changed||labelClicked;
}

static void DrawSharedCollisionOptions(MirvCameraCollisionSettings *value=nullptr,
 const std::function<bool(const MirvCameraCollisionSettings&)> &commit={})
{
 auto collision=value?*value:MirvCameraCollisionGet();bool dirty=false;
 dirty|=OverlayCheckbox("Ignore local player",&collision.IgnoreLocal);
 dirty|=OverlayCheckbox("Collide with other players",&collision.Players);
 dirty|=OverlayCheckbox("Slide along obstacles",&collision.Slide);
 dirty|=OverlayInputDouble("Camera clearance (units)",&collision.Radius,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue);
 dirty|=OverlayInputDouble("Collision return half-life (s)",&collision.ReturnHalfLife,0,0,"%.3f",ImGuiInputTextFlags_EnterReturnsTrue);
 dirty|=OverlayInputDouble("Maximum return speed (units/s)",&collision.ReturnSpeed,0,0,"%.1f",ImGuiInputTextFlags_EnterReturnsTrue);
 if(dirty){if(commit)commit(collision);else MirvCameraCollisionSet(collision);}
 if(value)*value=collision;
}

static std::string CameraModifierLabel(const MirvCameraModifier &modifier,
									   const std::vector<MirvCameraModifier> &definitions)
{
	return std::count_if(definitions.begin(), definitions.end(),
						 [&](const auto &m) { return m.Name == modifier.Name; }) > 1
			   ? modifier.Name + " [#" + std::to_string(modifier.Id) + "]"
			   : modifier.Name;
}
static const char *CameraModifierDefaultName(CamPath::ModifierType type)
{
	return type == CamPath::ModifierType::Remap			? "Remap"
		   : type == CamPath::ModifierType::Limits		? "Limits"
		   : type == CamPath::ModifierType::Oscillation ? "Oscillation"
														: "Shake";
}
static bool CameraModifierHasDefaultName(const std::string &name, CamPath::ModifierType type)
{
	const std::string base = CameraModifierDefaultName(type);
	if (name == base)
		return true;
	if (name.compare(0, base.size() + 1, base + " ") != 0)
		return false;
	const std::string suffix = name.substr(base.size() + 1);
	return !suffix.empty() && suffix[0] != '0' &&
		   std::all_of(suffix.begin(), suffix.end(), [](char c) { return c >= '0' && c <= '9'; });
}
static void DrawCameraModifierLibrary(bool showHeader)
{
	if (g_FocusModifierLibrary)
	{
		if (showHeader) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
		g_FocusModifierLibrary = false;
	}
	if (showHeader && !ImGui::CollapsingHeader("Camera modifiers")) return;
	ImGui::PushID("camera_modifier_library");
	ImGui::TextUnformatted("Shared effect definitions");
	TextSecondary("Definitions are reusable; each clip or adjustment owns its own timing, fades and influence.");
	auto modifiers = MirvCam_Modifiers();
	auto &selected = g_SelectedModifierDefinition;
	static int cameraPreset = 0;
	const char *cameraPresets[] = {"Handheld","Impact shake","Oscillation","Subtle handheld","Heavy handheld","Gentle drift","FOV punch","Recoil","Dolly","Slide","Roll / bank","FOV soft bounds","Pitch soft bounds","Half roll","Widen FOV"};
	const char *cameraPresetIds[] = {"handheld","impact",nullptr,"subtle-handheld","heavy-handheld","camera-drift","zoom-punch","recoil","dolly","slide","bank","fov-safe","pitch-safe","reduce-roll","widen-fov"};
	ImGui::SetNextItemWidth(-1);
	OverlayCombo("Camera modifier preset", &cameraPreset, cameraPresets, IM_ARRAYSIZE(cameraPresets));
	if (ImGui::Button("Create modifier from preset", ImVec2(-1, 0)))
	{
		MirvCameraModifier preset; preset.Name = cameraPresets[cameraPreset]; bool ok = true;
		if (cameraPresetIds[cameraPreset]) ok = CamPath::MakeModifierPreset(cameraPresetIds[cameraPreset], 0, 1, preset.Settings);
		else { preset.Settings.Type = CamPath::ModifierType::Oscillation; preset.Settings.Begin = 0; preset.Settings.End = 1; preset.Settings.Amplitude[4] = preset.Settings.Amplitude[5] = 1; }
		if (ok && MirvCam_SetModifier(preset)) { selected = preset.Id; SetEditorInspectorContext(5); }
	}
	const char *modifierActions[] = {"New modifier", "Duplicate modifier"};
	const bool modifierActionsInline = OverlayButtonRowFits(modifierActions, IM_ARRAYSIZE(modifierActions));
	const ImVec2 modifierActionSize = modifierActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
	if (ImGui::Button("New modifier", modifierActionSize))
	{
		MirvCameraModifier modifier; modifier.Name = "Shake"; modifier.Settings.Begin = 0; modifier.Settings.End = 1000000;
		modifier.Settings.FadeIn = modifier.Settings.FadeOut = 0; modifier.Settings.Frequency = 4;
		modifier.Settings.Amplitude[4] = modifier.Settings.Amplitude[5] = 1;
		if (MirvCam_SetModifier(modifier)) { selected = modifier.Id; SetEditorInspectorContext(5); }
	}
	if (modifierActionsInline) ImGui::SameLine();
	if (ImGui::Button("Duplicate modifier", modifierActionSize) && selected)
	{
		auto found = std::find_if(modifiers.begin(), modifiers.end(), [&](const auto &modifier) { return modifier.Id == selected; });
		if (found != modifiers.end())
		{
			auto copy = *found; copy.Id = 0; copy.Name += " copy";
			if (MirvCam_SetModifier(copy)) { selected = copy.Id; SetEditorInspectorContext(5); modifiers = MirvCam_Modifiers(); }
		}
	}
	if (ImGui::BeginChild("##camera_effect_definition_list", ImVec2(0, 0), true))
	{
		for (const auto &modifier : modifiers)
		{
			ImGui::PushID(std::to_string(modifier.Id).c_str());
			if (ImGui::Selectable(CameraModifierLabel(modifier, modifiers).c_str(), selected == modifier.Id))
			{ selected = modifier.Id; SetEditorInspectorContext(5); }
			if (ImGui::BeginPopupContextItem("effect_context"))
			{
				if (ImGui::MenuItem("Open in Inspector"))
				{ selected = modifier.Id; SetEditorInspectorContext(5); }
				if (ImGui::MenuItem("Duplicate"))
				{
					auto copy = modifier;
					copy.Id = 0;
					copy.Name += " copy";
					if (MirvCam_SetModifier(copy))
					{ selected = copy.Id; SetEditorInspectorContext(5); }
				}
				if (ImGui::MenuItem("Remove"))
				{
					if (MirvCam_RemoveModifier(modifier.Id) && selected == modifier.Id)
					{ selected = 0; SetEditorInspectorContext(0); }
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
	if (modifiers.empty())
		TextSecondary("No reusable effects yet. Create a modifier above or start with a preset.");
	else
		TextSecondary("Select a definition to edit its properties in HLAE Inspector > Effect.");
	ImGui::PopID();
}

static void DrawSharedCameraModifierInspectorContents()
{
	ImGui::PushID("shared_camera_effect_definition");
	ImGui::TextUnformatted("Shared effect definition");
	ImGui::Separator();
	ImGui::BeginChild("##shared_camera_effect_definition_inspector", ImVec2(0, 0), false);
	auto modifiers = MirvCam_Modifiers();
	auto &selected = g_SelectedModifierDefinition;
	static std::uint64_t gesture = 0;
	if (!ImGui::IsMouseDown(0)) gesture = 0;
	static MirvCameraModifier draft, baseline;
	static std::uint64_t draftId = ~std::uint64_t(0);
	static char name[129]{};
	auto found =
		std::find_if(modifiers.begin(), modifiers.end(), [&](const auto &m) { return m.Id == selected; });
	if (found != modifiers.end())
	{
		if (draftId != selected || baseline.Name != found->Name || !(baseline.Settings == found->Settings))
		{
			baseline = *found;
			draft = *found;
			std::snprintf(name, sizeof(name), "%s", draft.Name.c_str());
			draftId = selected;
   gesture = 0;
		}
		ImGui::InputText("Modifier name", name, sizeof(name));
  bool textEditing = ImGui::IsItemActive();
  if (ImGui::IsItemDeactivatedAfterEdit()) draft.Name = name;
		int type = draft.Settings.Type == CamPath::ModifierType::Remap		   ? 3
				   : draft.Settings.Type == CamPath::ModifierType::Limits	   ? 2
				   : draft.Settings.Type == CamPath::ModifierType::Oscillation ? 1
																			   : 0;
		const char *types[] = {"Noise / shake", "Oscillation", "Value limits", "Value remap"};
		const auto oldType = draft.Settings.Type;
		if (OverlayCombo("Modifier type", &type, types, 4))
		{
			draft.Settings.Type = type == 3	  ? CamPath::ModifierType::Remap
								  : type == 2 ? CamPath::ModifierType::Limits
								  : type	  ? CamPath::ModifierType::Oscillation
											  : CamPath::ModifierType::Noise;
			if (type >= 2)
			{
				draft.Settings.CameraSpace = false;
				if (draft.Settings.Frequency <= 0)
					draft.Settings.Frequency = 1;
				std::fill(draft.Settings.Amplitude, draft.Settings.Amplitude + 7, 0.0);
				draft.Settings.Amplitude[3] = 1;
			}
			if (CameraModifierHasDefaultName(draft.Name, oldType))
			{
				auto renamed = *found;
				const std::string base = CameraModifierDefaultName(draft.Settings.Type);
				renamed.Name = base;
				unsigned suffix = 2;
				while (std::any_of(modifiers.begin(), modifiers.end(), [&](const auto &m)
								   { return m.Id != renamed.Id && m.Name == renamed.Name; }))
					renamed.Name = base + " " + std::to_string(suffix++);
    draft.Name = renamed.Name;
    std::snprintf(name, sizeof(name), "%s", renamed.Name.c_str());
			}
		}
		auto &m = draft.Settings;
		OverlayCheckbox("Modifier enabled", &m.Enabled);
		if (m.Type == CamPath::ModifierType::Limits)
		{
			OverlayInputDouble("Lower bound", &m.Lower); textEditing |= ImGui::IsItemActive();
			OverlayInputDouble("Upper bound", &m.Upper); textEditing |= ImGui::IsItemActive();
			OverlayInputDouble("Softness", &m.Softness); textEditing |= ImGui::IsItemActive();
		}
		if (m.Type == CamPath::ModifierType::Remap)
		{
			OverlayInputDouble("Scale", &m.Scale); textEditing |= ImGui::IsItemActive();
			OverlayInputDouble("Offset", &m.Offset); textEditing |= ImGui::IsItemActive();
			OverlayInputDouble("Pivot", &m.Pivot); textEditing |= ImGui::IsItemActive();
		}
		ImGui::BeginDisabled(m.Type == CamPath::ModifierType::Limits ||
							 m.Type == CamPath::ModifierType::Remap);
		OverlayCheckbox("Camera space", &m.CameraSpace);
		ImGui::EndDisabled();
		OverlayInputDouble("Strength", &m.Strength); textEditing |= ImGui::IsItemActive();
		OverlayInputDouble("Frequency (Hz)", &m.Frequency); textEditing |= ImGui::IsItemActive();
		OverlayInputDouble("Phase (cycles)", &m.Phase); textEditing |= ImGui::IsItemActive();
		ImGui::InputScalar("Octaves", ImGuiDataType_U32, &m.Octaves); textEditing |= ImGui::IsItemActive();
		OverlayInputDouble("Roughness", &m.Roughness); textEditing |= ImGui::IsItemActive();
		DrawModifierEnvelope(m, selected);
		TextSecondary("Gesture presets use camera-space forward, right and up axes.");
		DrawOverlayHint("Gesture presets start with zero frequency and phase 0.25; edit the strength envelope to shape movement. Clip timing and fades are edited in the Sequencer.");
		ImGui::InputScalar("Seed", ImGuiDataType_U32, &m.Seed); textEditing |= ImGui::IsItemActive();
		OverlayInputScalarN("Position amplitude (X/Y/Z)", ImGuiDataType_Double, m.Amplitude, 3); textEditing |= ImGui::IsItemActive();
		OverlayInputDouble("FOV amplitude", &m.Amplitude[3]); textEditing |= ImGui::IsItemActive();
		OverlayInputScalarN("Angle amplitude (pitch/yaw/roll)", ImGuiDataType_Double, m.Amplitude + 4, 3); textEditing |= ImGui::IsItemActive();
  if (!textEditing && (draft.Name != baseline.Name || !(draft.Settings == baseline.Settings)))
  {
   if (MirvCam_SetModifierLive(draft, &gesture))
   {baseline = draft; g_DocumentStatus = "Shared effect updated live.";}
   else g_DocumentStatus = "Use a unique name and valid modifier values; previous settings retained.";
  }
  TextSecondary("Changes take effect automatically when valid.");
		if (ImGui::Button("Delete modifier"))
		{
			if (MirvCam_RemoveModifier(selected))
			{
				selected = 0;
				draftId = ~std::uint64_t(0);
				g_DocumentStatus =
					"Modifier deleted and unlinked from all clips and legacy cameras. Undo restores it.";
			}
			else
				g_DocumentStatus = "Modifier was not deleted; its entry no longer exists.";
		}
	}
	else TextSecondary("Choose a shared effect to inspect or create one from a preset.");
	ImGui::TextWrapped("%s", g_DocumentStatus.c_str());

	ImGui::EndChild();
	ImGui::PopID();
}
static void DrawCamerasTab()
{
	g_CamerasTabActive = true;
	g_FocusCameras = false;
	if (ImGui::Button("Add camera", ImVec2(-FLT_MIN, 0)) && MirvCam_SelectedCameraAction("add"))
	{
		MirvCam_SetRigNavigation(true);
		g_DocumentStatus = "Camera added. The free camera is ready.";
	}
	auto cameras = MirvCam_Cameras(true);
	auto &selectedIds = g_SelectedCameraIds;
	auto &observed = g_ObservedCameraSelection;
	auto &rangeAnchor = g_CameraSelectionRangeAnchor;
	std::uint64_t selected = ~std::uint64_t(0);
	for (const auto &camera : cameras)
		if (camera.Selected) selected = camera.Id;
	selectedIds.erase(std::remove_if(selectedIds.begin(), selectedIds.end(),
		[&](auto id) { return std::none_of(cameras.begin(), cameras.end(),
			[&](const auto &c) { return c.Id == id; }); }), selectedIds.end());
	if (selected != observed)
	{
		if (std::find(selectedIds.begin(), selectedIds.end(), selected) == selectedIds.end())
		{
			selectedIds.clear();
			if (selected != ~std::uint64_t(0)) selectedIds.push_back(selected);
		}
		observed = selected;
		SetEditorInspectorContext(selected == ~std::uint64_t(0) ? 0 : 1);
	}
	if (cameras.empty())
		TextSecondary("No cameras yet. Add one here, or use mirv_cam attach in live playback.");

	const char *selectionActions[] = {"Select all cameras", "Deselect cameras"};
	const bool selectionActionsInline = OverlayButtonRowFits(selectionActions, IM_ARRAYSIZE(selectionActions));
	const bool hasRemoveAction = !selectedIds.empty();
	const bool hasStopPreviewAction = MirvCam_RigPreviewActive();
	const char *removeLabel = selectedIds.size() > 1 ? "Remove selected cameras" : "Remove camera";
	const char *destructiveActions[] = {removeLabel, "Stop preview"};
	const bool destructiveActionsInline = hasRemoveAction && hasStopPreviewAction
		? OverlayButtonRowFits(destructiveActions, IM_ARRAYSIZE(destructiveActions)) : true;
	const float footerRows = (selectionActionsInline ? 1.0f : 2.0f) + 1.0f +
		(hasRemoveAction || hasStopPreviewAction
			? (hasRemoveAction && hasStopPreviewAction && !destructiveActionsInline ? 2.0f : 1.0f)
			: 0.0f) + 1.0f;
	const float footerHeight = footerRows * ImGui::GetFrameHeightWithSpacing() +
		2.0f * ImGui::GetStyle().ItemSpacing.y;
	const ImVec2 cameraListAvailable = ImGui::GetContentRegionAvail();
	// Keep one complete camera row visible when the pane can fit it. The
	// enclosing Editor pane can scroll the footer on very short layouts.
	const ImGuiStyle &cameraListStyle = ImGui::GetStyle();
	const float minimumCameraRowHeight = ImGui::GetFrameHeight() +
		2.0f * cameraListStyle.WindowPadding.y + 2.0f * cameraListStyle.ChildBorderSize;
	const float cameraListHeight = cameraListAvailable.y >= minimumCameraRowHeight
		? (std::max)(minimumCameraRowHeight, cameraListAvailable.y - footerHeight)
		: cameraListAvailable.y;
	// Explicitly size both the child and its rows. In this nested Editor pane,
	// ImGui's negative "fill remaining width" convention can resolve against a
	// collapsed inner content width, leaving camera rows as narrow hit targets.
	const float cameraListWidth = (std::max)(1.0f, cameraListAvailable.x);
	if (ImGui::BeginChild("##camera_list", ImVec2(cameraListWidth, cameraListHeight), true))
	{
		const float cameraRowWidth = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);
		for (const auto &camera : cameras)
		{
			ImGui::PushID(std::to_string(camera.Id).c_str());
			const auto label = std::to_string(camera.Index) + ": " + camera.Name +
				(camera.Attached ? " [attached]" : " [stationary]") +
				(camera.Viewed ? " [viewing]" : "") + (!camera.Available ? " [unavailable]" : "");
			const bool picked = std::find(selectedIds.begin(), selectedIds.end(), camera.Id) != selectedIds.end();
			if (ImGui::Selectable(label.c_str(), picked, ImGuiSelectableFlags_None, ImVec2(cameraRowWidth, 0)))
			{
				if (ImGui::GetIO().KeyShift && rangeAnchor != ~std::uint64_t(0))
				{
					if (!ImGui::GetIO().KeyCtrl) selectedIds.clear();
					auto anchor = std::find_if(cameras.begin(), cameras.end(),
						[&](const auto &c) { return c.Id == rangeAnchor; });
					const size_t start = anchor == cameras.end() ? camera.Index : anchor->Index;
					for (const auto &c : cameras)
						if (c.Index >= (std::min)(start, camera.Index) && c.Index <= (std::max)(start, camera.Index) &&
							std::find(selectedIds.begin(), selectedIds.end(), c.Id) == selectedIds.end())
							selectedIds.push_back(c.Id);
				}
				else if (ImGui::GetIO().KeyCtrl)
				{
					if (picked) selectedIds.erase(std::remove(selectedIds.begin(), selectedIds.end(), camera.Id), selectedIds.end());
					else selectedIds.push_back(camera.Id);
					rangeAnchor = camera.Id;
				}
				else
				{
					const bool deselect = picked && selectedIds.size() == 1;
					selectedIds.clear();
					if (!deselect) selectedIds.push_back(camera.Id);
					rangeAnchor = camera.Id;
				}
				if (selectedIds.empty())
				{
					MirvCam_ClearCameraSelection();
					selected = ~std::uint64_t(0);
				}
				else
				{
					selected = std::find(selectedIds.begin(), selectedIds.end(), camera.Id) != selectedIds.end()
						? camera.Id : selectedIds.back();
					MirvCam_SelectCamera(selected);
				}
				observed = selected;
				SetEditorInspectorContext(selected == ~std::uint64_t(0) ? 0 : 1);
			}
			if (ImGui::BeginPopupContextItem("camera_context"))
			{
				if (ImGui::MenuItem("Select only this camera"))
				{
					selectedIds.assign(1, camera.Id);
					rangeAnchor = camera.Id;
					selected = observed = camera.Id;
					MirvCam_SelectCamera(camera.Id);
					SetEditorInspectorContext(1);
				}
				if (ImGui::MenuItem("Add to selection"))
				{
					if (std::find(selectedIds.begin(), selectedIds.end(), camera.Id) == selectedIds.end())
						selectedIds.push_back(camera.Id);
					rangeAnchor = camera.Id;
					selected = observed = camera.Id;
					MirvCam_SelectCamera(camera.Id);
					SetEditorInspectorContext(1);
				}
				if (ImGui::MenuItem("Deselect this camera"))
				{
					selectedIds.erase(std::remove(selectedIds.begin(), selectedIds.end(), camera.Id), selectedIds.end());
					if (selectedIds.empty())
					{
						selected = observed = ~std::uint64_t(0);
						MirvCam_ClearCameraSelection();
						SetEditorInspectorContext(0);
					}
					else
					{
						selected = observed = selectedIds.back();
						MirvCam_SelectCamera(selected);
						SetEditorInspectorContext(1);
					}
				}
				ImGui::EndPopup();
			}
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", label.c_str());
			ImGui::PopID();
		}
	}
	ImGui::EndChild();

	const ImVec2 selectionButtonSize = selectionActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
	if (ImGui::Button("Select all cameras", selectionButtonSize))
	{
		selectedIds.clear();
		for (const auto &c : cameras) selectedIds.push_back(c.Id);
		if (!selectedIds.empty())
		{
			selected = selectedIds.front();
			observed = selected;
			SetEditorInspectorContext(1);
			MirvCam_SelectCamera(selected);
		}
	}
	if (selectionActionsInline) ImGui::SameLine();
	if (ImGui::Button("Deselect cameras", selectionButtonSize))
	{
		selectedIds.clear();
		selected = observed = ~std::uint64_t(0);
		MirvCam_ClearCameraSelection();
		SetEditorInspectorContext(0);
	}
	TextSecondary("%zu selected", selectedIds.size());

	const ImVec2 destructiveButtonSize = destructiveActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
	if (hasRemoveAction && ImGui::Button(removeLabel, destructiveButtonSize))
	{
		auto editSelected = [&](const std::function<bool(std::uint64_t)> &edit)
		{ return MirvCam_EditCameras(selectedIds, edit); };
		g_DocumentStatus = editSelected([](auto id) { return MirvCam_CameraAction("remove", id); })
			? "Cameras removed. Undo restores them." : "Could not remove cameras.";
		selectedIds.clear();
		selected = observed = ~std::uint64_t(0);
		MirvCam_ClearCameraSelection();
		SetEditorInspectorContext(0);
	}
	if (hasRemoveAction && hasStopPreviewAction && destructiveActionsInline) ImGui::SameLine();
	if (hasStopPreviewAction && ImGui::Button("Stop preview", destructiveButtonSize))
		MirvCam_EndRigPreview();

	TextSecondary("Select a camera; its properties appear in HLAE Inspector.");
}

static void DrawSharedCameraInspectorContents()
{
	auto &selectedIds = g_SelectedCameraIds;
	auto cameras = MirvCam_Cameras(true);
	std::uint64_t selected = ~std::uint64_t(0);
	for (const auto &camera : cameras)
		if (camera.Selected)
			selected = camera.Id;
	if (selected == ~std::uint64_t(0) && !selectedIds.empty())
		selected = selectedIds.back();
	auto found =
		std::find_if(cameras.begin(), cameras.end(), [&](const auto &camera) { return camera.Id == selected; });
	auto editSelected = [&](const std::function<bool(std::uint64_t)> &edit)
	{ return MirvCam_EditCameras(selectedIds, edit); };
	ImGui::BeginChild("##shared_camera_inspector", ImVec2(0, 0), false);
	if (found == cameras.end()) TextSecondary("Select a camera from the list to inspect its settings.");
	if (found != cameras.end())
	{
			ImGui::BeginDisabled(selectedIds.size() != 1);
			static std::uint64_t nameId = ~std::uint64_t(0);
			static std::string previousName;
			static char name[129]{};
			if (nameId != selected || previousName != found->Name)
			{
				nameId = selected;
				previousName = found->Name;
				snprintf(name, sizeof(name), "%s", found->Name.c_str());
			}
			const float renameButtonWidth = ImGui::CalcTextSize("Rename camera").x +
				2.0f * ImGui::GetStyle().FramePadding.x;
			const float nameLabelWidth = ImGui::CalcTextSize("Camera name").x +
				ImGui::GetStyle().ItemInnerSpacing.x;
			const float availableWidth = ImGui::GetContentRegionAvail().x;
			const float nameInputWidth = availableWidth - nameLabelWidth -
				ImGui::GetStyle().ItemSpacing.x - renameButtonWidth;
			bool rename = false;
			if (nameInputWidth >= 96.0f)
			{
				ImGui::SetNextItemWidth(nameInputWidth);
				rename = ImGui::InputText("Camera name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
				ImGui::SameLine();
				rename = ImGui::Button("Rename camera") || rename;
			}
			else
			{
				// Put the action on its own row in narrow Inspectors.
				const float inputWidth = availableWidth - nameLabelWidth -
					ImGui::GetStyle().ItemInnerSpacing.x;
				if (inputWidth >= (std::max)(64.0f * g_UiScale, 4.0f * ImGui::GetFontSize()))
				{
					ImGui::SetNextItemWidth(inputWidth);
					rename = ImGui::InputText("Camera name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
				}
				else
				{
					ImGui::TextUnformatted("Camera name");
					ImGui::PushID("camera_name");
					ImGui::SetNextItemWidth(-FLT_MIN);
					rename = ImGui::InputText("##value", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
					ImGui::PopID();
				}
				if (ImGui::Button("Rename camera", ImVec2(-FLT_MIN, 0)))
					rename = true;
			}
			if (rename)
				g_DocumentStatus = MirvCam_RenameCamera(selected, name)
									   ? "Camera renamed."
									   : "Use a unique, nonnumeric camera name (1..128 bytes).";
	
			ImGui::EndDisabled();
			if (selectedIds.size() > 1)
				ImGui::TextWrapped("Edits apply to all selected cameras; unchanged fields keep their values.");
				DrawOverlayHint("Recapture applies the full current view to every selected camera.");
			const char *previewActionLabel = MirvCam_SequenceEnabled() ? "Preview sequence" : "Preview camera";
			const char *cameraActions[] = {previewActionLabel, "Edit camera", "Recapture camera"};
			const bool cameraActionsInline = OverlayButtonRowFits(cameraActions, IM_ARRAYSIZE(cameraActions));
			const ImVec2 cameraActionSize = cameraActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
			if (ImGui::Button(previewActionLabel, cameraActionSize))
			{
				if (MirvCam_SequenceEnabled()) MirvCampathPreview_SetActive(true);
				else MirvCam_CameraAction("preview", selected);
			}
			if (cameraActionsInline) ImGui::SameLine();
			if (ImGui::Button("Edit camera", cameraActionSize))
			{
				if (MirvCam_CameraAction("edit", selected))
				{
					MirvCam_SetRigNavigation(true);
					g_DocumentStatus = "Reframe with the free camera, then Recapture camera.";
				}
			}
			if (cameraActionsInline) ImGui::SameLine();
			if (ImGui::Button("Recapture camera", cameraActionSize))
				g_DocumentStatus = editSelected([](auto id) { return MirvCam_CameraAction("capture", id); })
								   ? "Camera recaptured."
								   : "Camera could not be recaptured; its target is unavailable.";
		ImGui::Separator();
	}
	if (!BeginSubTabBar("##camera_inspector_sections"))
	{
		ImGui::EndChild();
		return;
	}
	static bool restoreCameraInspectorTab = true;
	auto beginInspectorTab = [](const char *label, int tab)
	{
		const bool restore = restoreCameraInspectorTab && g_OverlayPaths.cameraInspectorTab == tab;
		const bool active = ImGui::BeginTabItem(label, nullptr,
			restore ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
		if (active)
		{
			restoreCameraInspectorTab = false;
			if (g_OverlayPaths.cameraInspectorTab != tab)
			{
				g_OverlayPaths.cameraInspectorTab = tab;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
			}
		}
		return active;
	};
	if (found != cameras.end())
	{
		if (beginInspectorTab("Camera pose", 0))
		{
			static std::uint64_t poseId = ~std::uint64_t(0);
			static double position[3]{}, angles[3]{}, fov = 90;
			static double basePosition[3]{}, baseAngles[3]{}, baseFov = 90;
			static bool poseDirty = false;
			auto readPose = [&]()
			{
				poseId = selected;
				for (int axis = 0; axis < 3; ++axis)
					position[axis] = found->BasePose.Position[axis];
				const auto rotation = found->BasePose.Rotation.ToQREulerAngles().ToQEulerAngles();
				angles[0] = rotation.Pitch;
				angles[1] = rotation.Yaw;
				angles[2] = rotation.Roll;
				fov = found->BasePose.Fov;
				std::copy(position, position + 3, basePosition);
				std::copy(angles, angles + 3, baseAngles);
				baseFov = fov;
				poseDirty = false;
			};
			if (poseId != selected || (!poseDirty && !ImGui::IsAnyItemActive()))
				readPose();
			poseDirty |= OverlayInputScalarN("Position (X/Y/Z)", ImGuiDataType_Double, position, 3, nullptr,
											 nullptr, "%.3f");
			poseDirty |= OverlayInputScalarN("Angles (pitch/yaw/roll)", ImGuiDataType_Double, angles, 3,
											 nullptr, nullptr, "%.3f");
			poseDirty |= OverlayInputDouble("Camera FOV", &fov, 0, 0, "%.3f");
			const char *poseActions[] = {"Apply camera pose", "Reset camera fields"};
			const bool poseActionsInline = OverlayButtonRowFits(poseActions, IM_ARRAYSIZE(poseActions));
			const ImVec2 poseActionSize = poseActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
			if (ImGui::Button("Apply camera pose", poseActionSize))
			{
				advancedfx::CameraPose pose;
				for (int axis = 0; axis < 3; ++axis)
					pose.Position[axis] = position[axis];
				pose.Rotation = Quaternion::FromQREulerAngles(
					QREulerAngles::FromQEulerAngles(QEulerAngles(angles[0], angles[1], angles[2])));
				pose.Fov = fov;
				const bool valid = pose.Valid() && std::all_of(std::begin(angles), std::end(angles),
															   [](double a) { return std::isfinite(a); });
				const bool applied =
					valid &&
					editSelected(
						[&](auto id)
						{
							if (selectedIds.size() == 1)
								return MirvCam_EditCamera(id, pose);
							auto camera = std::find_if(cameras.begin(), cameras.end(),
													   [&](const auto &c) { return c.Id == id; });
							if (camera == cameras.end())
								return false;
							auto updated = camera->BasePose;
							const auto euler = updated.Rotation.ToQREulerAngles().ToQEulerAngles();
							double updatedAngles[3] = {euler.Pitch, euler.Yaw, euler.Roll};
							bool changed = false, rotationChanged = false;
							for (int axis = 0; axis < 3; ++axis)
							{
								if (position[axis] != basePosition[axis])
								{
									updated.Position[axis] = position[axis];
									changed = true;
								}
								if (angles[axis] != baseAngles[axis])
								{
									updatedAngles[axis] = angles[axis];
									changed = rotationChanged = true;
								}
							}
							if (fov != baseFov)
							{
								updated.Fov = fov;
								changed = true;
							}
							if (rotationChanged)
								updated.Rotation =
									Quaternion::FromQREulerAngles(QREulerAngles::FromQEulerAngles(
										QEulerAngles(updatedAngles[0], updatedAngles[1], updatedAngles[2])));
							return !changed || MirvCam_EditCamera(id, updated);
						});
				g_DocumentStatus = applied ? "Camera pose updated."
								   : valid ? "Camera target unavailable; pose retained."
										   : "Use finite pose values and a FOV between 1 and 179 degrees.";
				if (applied)
					poseDirty = false;
			}
			if (poseActionsInline) ImGui::SameLine();
			if (ImGui::Button("Reset camera fields", poseActionSize))
				readPose();
			TextSecondary(
				"World position and angles. Attached cameras keep their target and attachment mode.");
		
			ImGui::EndTabItem();
}
		if (beginInspectorTab("Attachment", 1))
		{
			static std::uint64_t attachmentId = ~std::uint64_t(0);
			static int entity = -1, mode = 0;
			static char bone[128]{};
			static int sourceEntity = -2, sourceMode = -1, sourceBone = -2;
			static std::string sourceBoneName;
			if (attachmentId != selected || sourceEntity != found->EntityAddress ||
				sourceMode != found->AttachMode || sourceBone != found->BoneIndex ||
				sourceBoneName != found->BoneName)
			{
				attachmentId = selected;
				sourceEntity = found->EntityAddress;
				sourceMode = found->AttachMode;
				sourceBone = found->BoneIndex;
				sourceBoneName = found->BoneName;
				entity = found->EntityAddress;
				mode = found->AttachMode;
				std::snprintf(bone, sizeof(bone), "%s",
							  found->BoneName.empty() ? std::to_string(found->BoneIndex).c_str()
													  : found->BoneName.c_str());
			}
			OverlayInputInt("Attachment entity", &entity);
			OverlayInputText("Attachment bone", bone, sizeof(bone));
			const char *modes[] = {"Bone", "Entity", "Aligned", "World"};
			OverlayCombo("Attachment mode", &mode, modes, 4);
			ImGui::BeginDisabled(SceneCachePreviewActive());
			if (ImGui::Button("Apply attachment"))
				g_DocumentStatus =
					editSelected(
						[&](auto id)
						{
							auto camera = std::find_if(cameras.begin(), cameras.end(),
													   [&](const auto &c) { return c.Id == id; });
							if (camera == cameras.end())
								return false;
							const auto initialBone =
								found->BoneName.empty() ? std::to_string(found->BoneIndex) : found->BoneName;
							const auto cameraBone = camera->BoneName.empty()
														? std::to_string(camera->BoneIndex)
														: camera->BoneName;
							return MirvCam_EditAttachment(
								id, entity != found->EntityAddress ? entity : camera->EntityAddress,
								bone != initialBone ? bone : cameraBone.c_str(),
								mode != found->AttachMode ? mode : camera->AttachMode);
						})
						? "Camera attachment updated; relative framing preserved."
						: "Attachment unavailable. Check the entity and bone in live playback.";
			ImGui::EndDisabled();
			ImGui::TextWrapped("Bone accepts -1, an index, or a name. Apply changes this camera without "
							   "creating another. Return to live playback to change targets.");
		
			ImGui::EndTabItem();
}
		if (beginInspectorTab("Motion", 2))
		{
			static std::uint64_t motionId = ~std::uint64_t(0);
			static advancedfx::CameraMotion motion;
			static bool motionDirty = false;
			if (motionId != selected || (!motionDirty && !ImGui::IsAnyItemActive()))
			{
				motionId = selected;
				motion = found->Motion;
				motionDirty = false;
			}
			ImGui::BeginDisabled(!found->Attached);
			static int followPreset = 0;
			const char *followPresets[] = {"Rigid attachment", "Stable head mount", "Soft follow"};
			const char *followPresetIds[] = {"rigid", "stable-head", "soft-follow"};
			const ImGuiStyle &motionStyle = ImGui::GetStyle();
			const float motionAvailableWidth = ImGui::GetContentRegionAvail().x;
			const float presetApplyWidth = ImGui::CalcTextSize("Apply motion preset").x +
				2.0f * motionStyle.FramePadding.x;
			const float presetLabelWidth = ImGui::CalcTextSize("Motion preset").x + motionStyle.ItemInnerSpacing.x;
			const bool motionPresetInline = motionAvailableWidth >=
				presetLabelWidth + 120.0f + motionStyle.ItemSpacing.x + presetApplyWidth;
			const float presetWidth = motionPresetInline
				? (std::min)(180.0f, motionAvailableWidth - presetLabelWidth - motionStyle.ItemSpacing.x - presetApplyWidth)
				: (std::max)(64.0f, motionAvailableWidth - presetLabelWidth);
			ImGui::SetNextItemWidth(presetWidth);
			OverlayCombo("Motion preset", &followPreset, followPresets, 3);
			if (motionPresetInline) ImGui::SameLine();
			if (ImGui::Button("Apply motion preset",
				motionPresetInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0)))
			{
				advancedfx::CameraMotion preset;
				advancedfx::CameraMotion::MakePreset(followPresetIds[followPreset], preset);
				motionDirty = !editSelected([&](auto id) { return MirvCam_EditMotion(id, preset); });
				motion = preset;
			}
			ImGui::BeginDisabled(found->AttachMode == 3); // World heading remains fixed.
			motionDirty |= OverlayCheckbox("Preserve subject framing", &motion.PreserveFraming);
			ImGui::EndDisabled();
			motionDirty |= OverlayInputDouble("Follow half-life (s)", &motion.FollowHalfLife, 0, 0, "%.3f");
   if(ImGui::IsItemHovered())ImGui::SetTooltip("Smooths entity root translation. Bone and orbit half-lives control the other motion channels; zero keeps that channel rigid.");
			motionDirty |=
				OverlayInputDouble("Follow bone half-life (s)", &motion.BoneHalfLife, 0, 0, "%.3f");
			motionDirty |=
				OverlayInputDouble("Follow turn-rate limit (deg/s)", &motion.TurnRate, 0, 0, "%.1f");
			motionDirty |=
				OverlayInputDouble("Follow orbit half-life (s)", &motion.RotationHalfLife, 0, 0, "%.3f");
			motionDirty |= OverlayInputDouble("Maximum follow lag", &motion.MaxDistance, 0, 0, "%.1f");
			motionDirty |=
				OverlayInputDouble("Teleport reset distance", &motion.TeleportDistance, 0, 0, "%.1f");
			motionDirty |= OverlayInputDouble("Orbit speed (deg/s)", &motion.OrbitSpeed, 0, 0, "%.3f");
			ImGui::Indent();
			if (ImGui::CollapsingHeader("Bone influence and framing limits"))
			{
				motionDirty |=
					OverlayInputDouble("Framing margin (0..0.45)", &motion.FramingMargin, 0, 0, "%.3f");
				motionDirty |= OverlayInputDouble("Bone position influence (0..1)",
												  &motion.BonePositionInfluence, 0, 0, "%.3f");
				motionDirty |= OverlayInputDouble("Bone rotation influence (0..1)",
												  &motion.BoneRotationInfluence, 0, 0, "%.3f");
				motionDirty |= OverlayInputDouble("Bone displacement soft limit (units)",
												  &motion.BonePositionLimit, 0, 0, "%.2f");
				motionDirty |= OverlayInputDouble("Bone rotation soft limit (degrees)",
												  &motion.BoneRotationLimit, 0, 0, "%.2f");
			}
			ImGui::Unindent();
			const char *motionActions[] = {"Apply camera motion", "Reset camera motion"};
			const bool motionActionsInline = OverlayButtonRowFits(motionActions, IM_ARRAYSIZE(motionActions));
			const ImVec2 motionActionSize = motionActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
			if (ImGui::Button("Apply camera motion", motionActionSize))
			{
				const bool applied = editSelected(
					[&](auto id)
					{
						auto camera = std::find_if(cameras.begin(), cameras.end(),
												   [&](const auto &c) { return c.Id == id; });
						if (camera == cameras.end())
							return false;
						auto updated = camera->Motion;
						if (motion.PreserveFraming != found->Motion.PreserveFraming)
							updated.PreserveFraming = motion.PreserveFraming;
						for (auto field :
							 {&advancedfx::CameraMotion::FollowHalfLife,
							  &advancedfx::CameraMotion::BoneHalfLife,
							  &advancedfx::CameraMotion::RotationHalfLife,
							  &advancedfx::CameraMotion::FramingMargin,
							  &advancedfx::CameraMotion::BonePositionInfluence,
							  &advancedfx::CameraMotion::BoneRotationInfluence,
							  &advancedfx::CameraMotion::BonePositionLimit,
							  &advancedfx::CameraMotion::BoneRotationLimit,
							  &advancedfx::CameraMotion::TurnRate, &advancedfx::CameraMotion::MaxDistance,
							  &advancedfx::CameraMotion::TeleportDistance,
							  &advancedfx::CameraMotion::OrbitSpeed})
							if (motion.*field != found->Motion.*field)
								updated.*field = motion.*field;
						return MirvCam_EditMotion(id, updated);
					});
				g_DocumentStatus = applied ? "Camera motion updated."
										   : "Use half-lives 0..10 s, influence 0..1, margin 0..0.45, "
											 "rotation limit 0..180 degrees and nonnegative distances.";
				if (applied)
					motionDirty = false;
			}
			if (motionActionsInline) ImGui::SameLine();
			if (ImGui::Button("Reset camera motion", motionActionSize))
			{
				motion = {};
				motionDirty = !editSelected([&](auto id) { return MirvCam_EditMotion(id, motion); });
				g_DocumentStatus = motionDirty ? "Could not reset camera motion." : "Camera motion reset.";
			}
			ImGui::EndDisabled();
			if (!found->Attached)
				TextSecondary("Attach this camera to an entity or bone to use follow and orbit.");
			ImGui::TextWrapped(
				"Root follow adds travel lag. Bone follow and influence reduce animation movement.");
			TextSecondary("Attachment framing, limits and orbit (?)");
			if (ImGui::IsItemHovered())
			{
				ImGui::BeginTooltip();
				ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34);
				ImGui::TextUnformatted(
					"Framing preserves the attachment anchor's captured screen location. The margin limits "
					"positional lag when the anchor starts inside that safe region. A camera needs an offset "
					"to show its own attachment point. Collision and occlusion can make framing "
					"impossible.\n\nBone influence and soft limits use the captured attachment pose as their "
					"reference; recapture sets a new reference. Zero limits disable the bound. Explicit "
					"aiming owns the final heading. World mode retains its fixed heading and ignores angular "
					"bone controls.\n\nOrbit speed circles the physical pivot on the world-up axis. Capture "
					"an offset first; orbit smoothing and turn limits apply with root follow.");
				ImGui::PopTextWrapPos();
				ImGui::EndTooltip();
			}
		
			ImGui::EndTabItem();
}
		if (beginInspectorTab("Aiming", 3))
		{
			auto aimCommand = [&](const char *option, const std::string &value)
			{
				editSelected(
					[&](auto id)
					{
						const std::string command =
							"mirv_aim camera @" + std::to_string(id) + " " + option + " " + value;
						Afx_ExecClientCmd(command.c_str());
						return true;
					});
			};
			auto triple = [](const std::array<double, 3> &values)
			{
				char text[192];
				std::snprintf(text, sizeof(text), "%.17g %.17g %.17g", values[0], values[1], values[2]);
				return std::string(text);
			};
			if (found->AimCustomSource)
				ImGui::TextWrapped("Using a mirv_calcs source. Choosing an entity or world point replaces it. Custom "
								   "aim sources currently require live playback.");
			bool active = found->AimActive, snap = found->AimSnap;
			if (OverlayCheckbox("Aim at target", &active))
				aimCommand("active", active ? "1" : "0");
			if (OverlayCheckbox("Snap to target", &snap))
				aimCommand("snapTo", snap ? "1" : "0");
			int entity = found->AimEntity;
			if (OverlayInputInt("Aim entity", &entity, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue))
				aimCommand("entityIndex", std::to_string(entity));
			auto point = found->AimPoint, offset = found->AimOffset;
			if (OverlayInputScalarN("Aim world point", ImGuiDataType_Double, point.data(), 3, nullptr, nullptr, "%.3f",
									ImGuiInputTextFlags_EnterReturnsTrue))
				aimCommand("point abs", triple(point));
			if (OverlayInputScalarN("Aim target offset", ImGuiDataType_Double, offset.data(), 3, nullptr, nullptr,
									"%.3f", ImGuiInputTextFlags_EnterReturnsTrue))
				aimCommand("offset", triple(offset));
			if (!snap)
			{
				double velocity = found->AimVelocity, acceleration = found->AimAcceleration;
				if (OverlayInputDouble("Aim velocity limit", &velocity, 0, 0, "%.3f",
									   ImGuiInputTextFlags_EnterReturnsTrue))
					aimCommand("velLimit", std::to_string(velocity));
				if (OverlayInputDouble("Aim acceleration limit", &acceleration, 0, 0, "%.3f",
									   ImGuiInputTextFlags_EnterReturnsTrue))
					aimCommand("accelLimit", std::to_string(acceleration));
				if (SceneCachePreviewActive())
					TextSecondary("Cached aiming currently requires Snap to target.");
			}
			TextSecondary("Press Enter to save target fields; active aiming overrides saved angles.");
		DrawOverlayHint("A world point replaces entity tracking. Active aiming changes the camera's orientation while preserving its position.");
		
			ImGui::EndTabItem();
}
	}
	else
	{
		if (beginInspectorTab("Camera pose", 0))
		{
			TextSecondary("Select a camera from the list to edit its pose.");
			ImGui::EndTabItem();
		}
		if (beginInspectorTab("Attachment", 1))
		{
			TextSecondary("Select a camera from the list to edit its attachment.");
			ImGui::EndTabItem();
		}
		if (beginInspectorTab("Motion", 2))
		{
			TextSecondary("Select an attached camera to edit follow and orbit motion.");
			ImGui::EndTabItem();
		}
		if (beginInspectorTab("Aiming", 3))
		{
			TextSecondary("Select a camera from the list to edit its aiming target.");
			ImGui::EndTabItem();
		}
	}
	if (beginInspectorTab("Transitions", 4))
	{
		static double transitionSeconds = 1;
		static std::uint64_t destination = ~std::uint64_t(0);
		OverlayInputDouble("Transition duration (s)", &transitionSeconds, 0, 0, "%.3f");
		if (!std::isfinite(transitionSeconds))
			transitionSeconds = 0;
		transitionSeconds = std::clamp(transitionSeconds, 0.0, 3600.0);
		auto target =
			std::find_if(cameras.begin(), cameras.end(), [&](const auto &c) { return c.Id == destination; });
		const bool campath = destination == ~std::uint64_t(0);
		const std::string targetName = campath					 ? "Active campath"
									   : target != cameras.end() ? target->Name
																 : "Choose a destination";
		if (ImGui::BeginCombo("Transition destination", targetName.c_str()))
		{
			if (ImGui::Selectable("Active campath", campath))
				destination = ~std::uint64_t(0);
			for (const auto &c : cameras)
			{
				const auto label = std::to_string(c.Index) + ": " + c.Name;
				if (ImGui::Selectable(label.c_str(), c.Id == destination))
					destination = c.Id;
			}
			ImGui::EndCombo();
		}
		const bool destinationIsCampath = destination == ~std::uint64_t(0);
		ImGui::BeginDisabled(
			!destinationIsCampath &&
			std::none_of(cameras.begin(), cameras.end(), [&](const auto &c) { return c.Id == destination; }));
		if (ImGui::Button("Transition"))
		{
			char command[160];
			const auto reference =
				destinationIsCampath ? std::string("campath") : "@" + std::to_string(destination);
			std::snprintf(command, sizeof(command), "mirv_cam transition %s %.9g", reference.c_str(),
						  transitionSeconds);
			Afx_ExecClientCmd(command);
		}
		ImGui::EndDisabled();
	
			ImGui::EndTabItem();
}

 if (beginInspectorTab("Collision", 5)){
  ImGui::TextUnformatted("Attached camera collision");
  bool overrideCollision=found!=cameras.end() && found->CollisionOverride.has_value();
  if(found!=cameras.end() && OverlayCheckbox("Use per-camera collision override",&overrideCollision)){
   const auto defaults=MirvCameraCollisionGet();
   editSelected([&](auto id){return MirvCam_EditCollision(id,overrideCollision?std::optional<MirvCameraCollisionSettings>(defaults):std::nullopt);});
  }
  auto collision=overrideCollision && found!=cameras.end()?found->CollisionOverride.value_or(MirvCameraCollisionGet()):MirvCameraCollisionGet();
  const auto initialCollision=collision;
  auto commit=[&](const MirvCameraCollisionSettings &value){
   const bool ok=overrideCollision?editSelected([&](auto id){
    auto target=std::find_if(cameras.begin(),cameras.end(),[&](const auto &c){return c.Id==id;});
    if(target==cameras.end())return false;
    auto next=target->CollisionOverride.value_or(MirvCameraCollisionGet());
    auto patch=[&](auto field){if(initialCollision.*field!=value.*field)next.*field=value.*field;};
    patch(&MirvCameraCollisionSettings::Attached);patch(&MirvCameraCollisionSettings::Players);patch(&MirvCameraCollisionSettings::Slide);patch(&MirvCameraCollisionSettings::IgnoreLocal);patch(&MirvCameraCollisionSettings::Debug);patch(&MirvCameraCollisionSettings::Radius);patch(&MirvCameraCollisionSettings::ReturnHalfLife);patch(&MirvCameraCollisionSettings::ReturnSpeed);patch(&MirvCameraCollisionSettings::AttachedSoftDistance);patch(&MirvCameraCollisionSettings::SubjectClearance);patch(&MirvCameraCollisionSettings::NearPlane);patch(&MirvCameraCollisionSettings::FollowRecoveryDelay);
    return MirvCam_EditCollision(id,next);
   }):MirvCameraCollisionSet(value);
   if(!ok)g_DocumentStatus="Invalid collision settings.";return ok;
  };
  TextSecondary(overrideCollision?"Editing selected camera overrides.":"Editing global collision defaults.");
  DrawSharedCollisionOptions(&collision,commit);
  bool dirty=false;
  dirty|=OverlayInputDouble("Minimum subject distance (units)",&collision.SubjectClearance,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue);
  dirty|=OverlayInputDouble("Attached near-plane depth (0 disables)",&collision.NearPlane,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue);
  dirty|=OverlayCheckbox("Draw collision diagnostics",&collision.Debug);
  dirty|=OverlayCheckbox("Enable attached collision",&collision.Attached);
  dirty|=OverlayInputDouble("Attached collision soft zone (units)",&collision.AttachedSoftDistance,0,0,"%.1f",ImGuiInputTextFlags_EnterReturnsTrue);
  dirty|=OverlayInputDouble("Blocked recovery cut delay (s)",&collision.FollowRecoveryDelay,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue);
  if(dirty)commit(collision);
  if(found!=cameras.end() && found->CollisionDebug)ImGui::TextWrapped("Collision: %s%s",found->CollisionBlocked?"no subject-sized gap":"clear camera hull",found->CollisionAnchorEmbedded?"; anchor hull overlaps geometry":"");
  DrawOverlayHint("Cameras inherit global settings unless overridden. Freecam and campath always use global collision settings. Cached preview does not trace the live world.");
 
			ImGui::EndTabItem();
}
	if (beginInspectorTab("Display", 6))
	{
		OverlayCheckbox("Show camera guides", &g_ShowCameraGuides);
		OverlayCheckbox("Camera frustums", &g_CameraFrustums);
		TextSecondary(
			"Selected: gold. Other cameras: purple. Unavailable: gray. Hidden during HLAE recording.");
	
			ImGui::EndTabItem();
}
	if (found != cameras.end() && !found->Modifiers.empty() && beginInspectorTab("Legacy effects", 7))
		{
			auto definitions = MirvCam_Modifiers();
			if (selectedIds.size() == 1)
			{
				for (size_t i = 0; i < found->Modifiers.size(); ++i)
				{
					auto links = found->Modifiers;
					auto &link = links[i];
					ImGui::PushID(int(i));
					auto definition = std::find_if(definitions.begin(), definitions.end(),
												   [&](const auto &m) { return m.Id == link.Id; });
					ImGui::TextUnformatted(definition == definitions.end() ? "Missing modifier"
																		   : definition->Name.c_str());
					bool changed = OverlayCheckbox("Enabled", &link.Enabled);
					float influence = float(link.Influence);
					if (OverlaySliderFloat("Influence", &influence, 0, 1, "%.2f"))
					{
						link.Influence = influence;
						changed = true;
					}
					const char *legacyLinkActions[] = {"Up", "Down", "Unlink", "Make independent"};
					const bool legacyLinkActionsInline = OverlayButtonRowFits(
						legacyLinkActions, IM_ARRAYSIZE(legacyLinkActions));
					const ImVec2 legacyLinkActionSize = legacyLinkActionsInline
						? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
					if (ImGui::Button("Up", legacyLinkActionSize) && i)
					{
						std::swap(links[i], links[i - 1]);
						changed = true;
					}
					if (legacyLinkActionsInline) ImGui::SameLine();
					if (ImGui::Button("Down", legacyLinkActionSize) && i + 1 < links.size())
					{
						std::swap(links[i], links[i + 1]);
						changed = true;
					}
					if (legacyLinkActionsInline) ImGui::SameLine();
					if (ImGui::Button("Unlink", legacyLinkActionSize))
					{
						links.erase(links.begin() + i);
						changed = true;
					}
					if (legacyLinkActionsInline) ImGui::SameLine();
					if (ImGui::Button("Make independent", legacyLinkActionSize) && definition != definitions.end())
					{
						auto copy = *definition;
						copy.Id = 0;
						copy.Name += " copy";
						MirvCam_EditCameras({selected},
											[&](auto id)
											{
												if (!MirvCam_SetModifier(copy))
													return false;
												links[i].Id = copy.Id;
												return MirvCam_SetModifierLinks(id, links);
											});
					}					if (changed)
						MirvCam_SetModifierLinks(selected, links);
					ImGui::PopID();
				}
			}
			DrawOverlayHint("Legacy links are retained for project compatibility. New effects belong to "
								"clips. These links affect camera preview and "
								"sequence playback; free-camera editing shows the base pose.");
		
		ImGui::EndTabItem();
	}
	EndSubTabBar();
	TextSecondary(
		"Ctrl-click selects multiple cameras; Shift-click selects a range. During preview, selection "
		"switches the view. Tab switches Cameras/Keys.");
	ImGui::TextWrapped("%s", g_DocumentStatus.c_str());
	ImGui::EndChild();
}

static void DrawDemoFixesPanel()
{
	ImGui::TextUnformatted("Demo playback fixes");
	ImGui::Separator();

				int recorderSoundMode = static_cast<int>(g_DemoRecorderSoundMode);
				static const char *recorderSoundModes[] = {"Default", "World-space", "Muted"};
				if (ImGui::Combo("POV player audio", &recorderSoundMode, recorderSoundModes,
				                 IM_ARRAYSIZE(recorderSoundModes)))
					RememberDemoFixPreference(DemoFixPreference::RecorderSoundMode, recorderSoundMode);
				if (g_DemoRecorderSoundMode == RecorderSoundMode::WorldSpace &&
				    !MirvFix_GetRecorderSoundPosition())
					TextSecondary("Saved; activates during compatible POV demo playback.");
				if (g_DemoRecorderSoundMode == RecorderSoundMode::Muted && !MirvFix_GetRecorderSoundMute())
					TextSecondary("Saved; waiting for compatible POV playback.");
				TextSecondary("TF2/TF2C POV demos only; choose normal, world-space, or muted recorder audio.");
				DrawOverlayHint("Default leaves audio unchanged. World-space uses native POV-player entity spatialization. Muted blocks recorder and owned-weapon sounds. These modes are mutually exclusive, and the selected mode is saved for later compatible demos.");
				bool deathcam = g_DemoDeathcam;
				if (ImGui::Checkbox("Suppress POV deathcam", &deathcam))
				{
					RememberDemoFixPreference(DemoFixPreference::Deathcam, deathcam);
					MirvFix_SetPovDeathcam(deathcam);
				}
				if (g_DemoDeathcam && !MirvFix_GetPovDeathcam())
					TextSecondary("Saved; waiting for the TF2/TF2C observer hook.");
				TextSecondary("Prevents the POV deathcam from activating during demo playback.");
				DrawOverlayHint("Uses roaming observer mode instead of entering the local deathcam or freeze-cam state. The exact FreezeCam zoom sound is also filtered when the engine sound-start hook is available; other demo audio stays normal. Enable this before the player dies, then check mirv_fix povDeathcam status for sound-filter availability.");
				ImGui::Spacing();
				bool povScreenOverlay = g_DemoPovScreenOverlay;
				if (ImGui::Checkbox("Suppress POV screen effects", &povScreenOverlay))
				{
					RememberDemoFixPreference(DemoFixPreference::PovScreenOverlay, povScreenOverlay);
					MirvFix_SetPovScreenOverlay(povScreenOverlay);
				}
				if (g_DemoPovScreenOverlay && !MirvFix_PovScreenOverlayAvailable())
					TextSecondary("Saved; one or more screen-effect hooks are unavailable. Check mirv_fix povScreenOverlay status.");
				TextSecondary("TF2/TF2C POV demos only; hides screen-overlay materials, screen fades and full-screen HUD panels during independent-camera playback.");
				DrawOverlayHint("Suppresses every material assigned to the screen-overlay slot, masks all composed screen fades, and skips full-screen leaf HUD panels rather than matching individual effect names. Ordinary HUD widgets remain visible. Live play and HLTV are unaffected.");

				bool sniperPov = g_DemoSniperPov;
				if (ImGui::Checkbox("Sniper scoped world-model fix", &sniperPov))
				{
					RememberDemoFixPreference(DemoFixPreference::SniperPov, sniperPov);
					MirvFix_SetSniperPov(sniperPov);
				}
				TextSecondary("TF2/TF2C demos only; keeps the recorded Sniper world model and owned wearables visible while scoped.");
				DrawOverlayHint("Temporarily clears only the zoom condition while Source evaluates the recorded local player and owned wearables for drawing, then restores it. Live gameplay and HLTV are unaffected. The preference is saved for later compatible demos.");

				if (MirvFix_StaticPropFadeSupported())
				{
					bool enabled = g_NoStaticPropFade;
					if (ImGui::Checkbox("Disable static prop fading", &enabled))
					{
						RememberDemoFixPreference(DemoFixPreference::NoStaticPropFade, enabled);
						MirvFix_SetNoStaticPropFade(enabled);
					}
					TextSecondary("Prevents static props from fading during demo playback.");
					DrawOverlayHint("Overrides Source's native static-prop opacity fading for demo views only. Ordinary live gameplay is unaffected.");
					if (g_NoStaticPropFade && !MirvFix_GetNoStaticPropFade())
						TextSecondary("Waiting for the static prop renderer.");
				}
				bool active = g_DemoSmooth;
				if (ImGui::Checkbox("Smooth player movement", &active))
				{
					RememberDemoFixPreference(DemoFixPreference::PlayerInterpolation,
					                          active ? g_DemoInterpolation : -1);
					MirvFix_SetPlayerInterpolation(active ? g_DemoInterpolation : -1);
				}
				double interpolation = g_DemoInterpolation;
				if (ImGui::InputDouble("Player interpolation (seconds)", &interpolation, 0, 0, "%.3f"))
				{
					if (std::isfinite(interpolation) && interpolation >= .001 && interpolation <= 1)
					{
						g_DemoInterpolation = interpolation;
						g_DemoFixAttempt = {};
						ImGui::MarkIniSettingsDirty();
						if (g_DemoSmooth)
							MirvFix_SetPlayerInterpolation(interpolation);
					}
					else
						g_DocumentStatus =
						    "Use 0.001..1 seconds; existing interpolation preference retained.";
				}
				if (g_DemoSmooth && MirvFix_GetPlayerInterpolation() < 0)
					TextSecondary("Saved; waiting for compatible demo playback.");
				if (ImGui::Button("Interpolation status") && g_VEngineClient)
					g_VEngineClient->ClientCmd_Unrestricted("mirv_fix playerInterpolation status");
				TextSecondary("Adds TF2 interpolation delay; it cannot reconstruct missing snapshots.");
				DrawOverlayHint("Native interpolation settings are restored when playback ends. The saved preference applies to the next demo.");
			
}

static void DrawProjectWindow()
{
	if (!g_ShowProjectWindow) return;
	const ImGuiViewport *projectViewport = ImGui::GetMainViewport();
	const ImVec2 projectPreferredSize(420.0f, 640.0f);
	const auto projectInitial = CalculateOverlayFloatingWindowSizing(
		projectViewport->WorkPos, projectViewport->WorkSize,
		ImVec2(projectViewport->WorkPos.x + 20.0f, projectViewport->WorkPos.y + 30.0f), projectPreferredSize,
		ImVec2(320.0f, 320.0f), ImVec2(20.0f, 20.0f));
	ImVec2 projectPosition = projectInitial.Position;
	if (auto *studio = ImGui::FindWindowByName("HLAE Studio"))
	{
		const ImVec2 workPos = projectViewport->WorkPos;
		const ImVec2 workEnd = ImVec2(workPos.x + projectViewport->WorkSize.x, workPos.y + projectViewport->WorkSize.y);
		const float right = studio->Pos.x + studio->Size.x + 12.0f;
		const float below = studio->Pos.y + studio->Size.y + 12.0f;
		if (right + projectInitial.InitialSize.x <= workEnd.x)
			projectPosition = ImVec2(right, studio->Pos.y);
		else if (below + projectInitial.InitialSize.y <= workEnd.y)
			projectPosition = ImVec2(studio->Pos.x, below);
		else
			projectPosition = ImVec2(workEnd.x - projectInitial.InitialSize.x, workEnd.y - projectInitial.InitialSize.y);
	}
	const auto projectSizing = CalculateOverlayFloatingWindowSizing(
		projectViewport->WorkPos, projectViewport->WorkSize, projectPosition,
		projectPreferredSize, ImVec2(320.0f, 320.0f), ImVec2(20.0f, 20.0f));
	ImGui::SetNextWindowPos(projectSizing.Position, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(projectSizing.InitialSize, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSizeConstraints(projectSizing.MinSize, projectSizing.MaxSize);
	if (ImGui::Begin("HLAE Project", &g_ShowProjectWindow))
	{

			DrawCinematicFileButtons();
			ImGui::TextWrapped("Camera projects include paths, cameras, clips and command markers. "
							   "Loading leaves playback and command execution disabled.");
			if (g_FocusCampathFiles)
			{
				ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				g_FocusCampathFiles = false;
			}
			if (ImGui::CollapsingHeader("Campath files"))
			{
				auto &path = g_Hook_VClient_RenderView.m_CamPath;
				if (ImGui::Button("Open path"))
				{
					g_OpenAll = false;
					s_campathOpenDialog.SetTitle("Open path");
					s_campathOpenDialog.Open();
				}
				ImGui::SameLine();
				if (ImGui::Button("Open collection"))
				{
					g_OpenAll = true;
					s_campathOpenDialog.SetTitle("Open collection");
					s_campathOpenDialog.Open();
				}
				if (ImGui::Button("Choose path folder..."))
				{
					s_campathFolderDialog.SetTitle("Choose path save folder");
					s_campathFolderDialog.SetDirectory(s_campathSaveDialog.GetDirectory());
					s_campathFolderDialog.Open();
				}
				ImGui::TextWrapped("Path save folder: %s",
								   s_campathSaveDialog.GetDirectory().u8string().c_str());
				TextSecondary("Save as chooses a new file; Save updates the current file.");
				s_campathFolderDialog.Display();
				if (s_campathFolderDialog.HasSelected())
				{
					auto folder = s_campathFolderDialog.GetSelected();
					if (s_campathSaveDialog.SetDirectory(folder))
					{
						s_campathOpenDialog.SetDirectory(folder);
						g_OverlayPaths.campathDir = folder.string();
						ImGui::MarkIniSettingsDirty();
					}
					s_campathFolderDialog.ClearSelected();
				}
				if (ImGui::Button("Save path"))
				{
					const auto &file = g_Hook_VClient_RenderView.m_CamPaths.GetFileName();
					if (file.empty())
					{
						g_SaveAll = false;
						g_ExportClassic = false;
						s_campathSaveDialog.Open();
					}
					else
						SaveDocument(file.c_str(), false);
				}
				ImGui::SameLine();
				if (ImGui::Button("Save path as"))
				{
					g_SaveAll = false;
					g_ExportClassic = false;
					s_campathSaveDialog.SetTitle("Save path as");
					s_campathSaveDialog.Open();
				}
				ImGui::SameLine();
				if (ImGui::Button("Save all"))
				{
					const auto &file = g_Hook_VClient_RenderView.m_CamPaths.GetCollectionFileName();
					if (file.empty())
					{
						g_SaveAll = true;
						g_ExportClassic = false;
						s_campathSaveDialog.SetTitle("Save collection");
						s_campathSaveDialog.Open();
					}
					else
						SaveDocument(file.c_str(), true);
				}
				ImGui::SameLine();
				if (ImGui::Button("Save all as"))
				{
					g_SaveAll = true;
					g_ExportClassic = false;
					s_campathSaveDialog.SetTitle("Save collection as");
					s_campathSaveDialog.Open();
				}
				if (ImGui::Button("Export classic XML"))
				{
					g_ExportClassic = true;
					s_campathSaveDialog.SetInputName("campath-classic.xml");
					s_campathSaveDialog.SetTitle("Export classic sampled path");
					s_campathSaveDialog.Open();
				}
				ImGui::SameLine();
				ImGui::SetNextItemWidth(100);
				ImGui::InputDouble("Sample FPS", &g_ExportFps, 0, 0, "%.0f");
				g_ExportFps = std::isfinite(g_ExportFps) ? std::clamp(g_ExportFps, 1.0, 1000.0) : 120;
				s_campathOpenDialog.Display();
				s_campathSaveDialog.Display();
				if (s_campathOpenDialog.HasSelected())
				{
					LoadDocument(s_campathOpenDialog.GetSelected().wstring().c_str(), g_OpenAll);
					g_OverlayPaths.campathDir = s_campathOpenDialog.GetSelected().parent_path().string();
					s_campathSaveDialog.SetDirectory(s_campathOpenDialog.GetSelected().parent_path());
					ImGui::MarkIniSettingsDirty();
					s_campathOpenDialog.ClearSelected();
				}
				if (s_campathSaveDialog.HasSelected())
				{
					auto file = s_campathSaveDialog.GetSelected();
					if (!file.has_extension())
						file += ".xml";
					if (g_ExportClassic)
						g_DocumentStatus =
							MirvCam_Bake(file.wstring().c_str(), "campath",
										 path.GetLowerBound() + path.GetOffset(),
										 path.GetUpperBound() + path.GetOffset(), 1 / g_ExportFps)
								? "Exported sampled classic XML. Editing data and savepoint retained."
								: "Classic export failed (unplayable path, excessive sample count or "
								  "unwritable "
								  "file).";
					else
						SaveDocument(file.wstring().c_str(), g_SaveAll);
					g_OverlayPaths.campathDir = file.parent_path().string();
					s_campathOpenDialog.SetDirectory(file.parent_path());
					ImGui::MarkIniSettingsDirty();
					s_campathSaveDialog.ClearSelected();
				}
			}
			if (ImGui::CollapsingHeader("Command track files"))
				DrawCommandFiles();
			DrawCinematicBakeControls("sequence");
			for (const auto &camera : MirvCam_Cameras())
				if (camera.Selected)
				{
					DrawCinematicBakeControls(std::to_string(camera.Id));
					break;
				}
	}
	ImGui::End();
}

static void DrawClearProjectContentsPopup()
{
	static bool campaths = true;
	static bool cameras = true;
	static bool effects = true;
	static bool cameraClips = true;
	static bool sequenceAdjustments = true;
	static bool commandMarkers = false;

	if (!ImGui::BeginPopupModal("Clear project contents", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		return;

	ImGui::TextWrapped("Remove selected content from the current project. This does not delete source files or saved project files from disk.");
	const auto &projectPaths = g_Hook_VClient_RenderView.m_CamPaths;
	const auto projectClips = MirvCam_Clips();
	const auto projectAdjustments = MirvCam_SequenceModifiers();
	const auto projectEffects = MirvCam_Modifiers();
	std::vector<std::uint64_t> previewPathIds;
	if (campaths)
		for (size_t i = 0; i < projectPaths.GetCount(); ++i)
			if (!projectPaths.IsImplicitEmptyPlaceholder(i))
				previewPathIds.push_back(projectPaths.GetId(i));
	std::size_t previewClipCount = 0;
	for (const auto &clip : projectClips)
		if (cameraClips || (cameras && !clip.Campath) ||
			(campaths && clip.Campath &&
			 std::find(previewPathIds.begin(), previewPathIds.end(), clip.Target) != previewPathIds.end()))
			++previewClipCount;
	const auto projectCameras = MirvCam_Cameras();
	std::size_t previewEffectAssignmentCount = 0;
	if (effects)
	{
		for (const auto &camera : projectCameras)
			previewEffectAssignmentCount += camera.Modifiers.size();
		for (const auto &clip : projectClips)
			previewEffectAssignmentCount += clip.Modifiers.size();
	}
	const std::size_t previewAdjustmentCount = (effects || sequenceAdjustments)
		? projectAdjustments.size() : 0;
	const std::size_t previewPathCount = campaths ? projectPaths.GetUserPathCount() : 0;
	const std::size_t previewCameraCount = cameras ? projectCameras.size() : 0;
	const std::size_t previewEffectCount = effects ? projectEffects.size() : 0;
	const std::size_t previewCommandCount = commandMarkers ? g_CommandSystem.GetTickMarkers().size() : 0;
	const std::size_t previewTotal = previewPathCount + previewCameraCount + previewEffectCount +
		previewEffectAssignmentCount + previewClipCount + previewAdjustmentCount + previewCommandCount;
	ImGui::Separator();
	ImGui::Checkbox(("Campaths (" + std::to_string(projectPaths.GetUserPathCount()) + ")").c_str(), &campaths);
	ImGui::Checkbox(("Cameras (" + std::to_string(MirvCam_Cameras().size()) + ")").c_str(), &cameras);
	ImGui::Checkbox(("Effects and their assignments (" + std::to_string(projectEffects.size()) + ")").c_str(), &effects);
	ImGui::Checkbox(("Camera clips (" + std::to_string(projectClips.size()) + ")").c_str(), &cameraClips);
	ImGui::Checkbox(("Sequence adjustments (" + std::to_string(projectAdjustments.size()) + ")").c_str(), &sequenceAdjustments);
	ImGui::Checkbox(("Command markers (not undoable, " + std::to_string(g_CommandSystem.GetTickMarkers().size()) + ")").c_str(), &commandMarkers);
	TextSecondary("Removing cameras also removes camera-source clips. Removing campaths removes clips that reference those paths. Removing effects also removes their assignments and effect-based sequence adjustments.");
	if (commandMarkers)
		TextSecondary("Command markers currently have no Undo history. This option is separate and disabled by default.");
	TextSecondary("%zu project items will be cleared, including %zu effect assignments, %zu camera clips and %zu sequence adjustments.",
		previewTotal, previewEffectAssignmentCount, previewClipCount, previewAdjustmentCount);

	const bool any = campaths || cameras || effects || cameraClips || sequenceAdjustments || commandMarkers;
	ImGui::Separator();
	ImGui::BeginDisabled(!any);
	if (ImGui::Button("Clear selected"))
	{
		auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
		std::vector<std::uint64_t> removedPathIds;
		if (campaths)
		{
			removedPathIds.reserve(paths.GetUserPathCount());
			for (size_t i = 0; i < paths.GetCount(); ++i)
				if (!paths.IsImplicitEmptyPlaceholder(i))
					removedPathIds.push_back(paths.GetId(i));
			if (!removedPathIds.empty())
			{
				paths.BeginEdit();
				for (size_t i = paths.GetCount(); i > 0; --i)
					if (!paths.IsImplicitEmptyPlaceholder(i - 1))
						paths.Remove(i - 1);
				paths.FinishEdit();
			}
		}

		const bool cameraContentChanged = MirvCam_ClearProjectContent(
			cameras, effects, cameraClips, sequenceAdjustments, removedPathIds);
		const bool markersChanged = commandMarkers && !g_CommandSystem.GetTickMarkers().empty();
		if (markersChanged)
			g_CommandSystem.ClearTickMarkers();

		if (cameras)
		{
			g_SelectedCameraIds.clear();
			g_ObservedCameraSelection = ~std::uint64_t(0);
			g_CameraSelectionRangeAnchor = ~std::uint64_t(0);
		}
		if (cameraClips || cameras || !removedPathIds.empty())
			g_SelectedCameraClip = ~std::uint64_t(0);
		if (sequenceAdjustments || effects)
			g_SelectedSequenceModifier = ~std::uint64_t(0);
		if (effects)
			g_SelectedModifierDefinition = 0;

		g_FocusCameraClipsResources = false;
		g_FocusSequenceModifierInspector = false;
		g_SequencerNeedsRefresh = true;
		g_CurveCache.valid = false;
		g_GraphChannels.clear();
		SetEditorInspectorContext(0);

		if (cameraContentChanged || !removedPathIds.empty() || markersChanged)
		{
			g_DocumentStatus = markersChanged
				? "Project contents cleared. Undo restores campaths and camera-side content; command markers cannot be undone."
				: "Project contents cleared. Undo restores campaths and camera-side content in their respective history steps.";
		}
		else
			g_DocumentStatus = "Nothing to clear in the selected categories.";

		ImGui::MarkIniSettingsDirty();
		SaveOverlayPreferences();
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Cancel"))
		ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

static void DrawSettingsWindow()
{
	if (!g_ShowSettingsWindow) return;
	const ImGuiViewport *settingsViewport = ImGui::GetMainViewport();
	const ImVec2 settingsPreferredSize(420.0f, 360.0f);
	const auto settingsInitial = CalculateOverlayFloatingWindowSizing(
		settingsViewport->WorkPos, settingsViewport->WorkSize,
		ImVec2(settingsViewport->WorkPos.x + 20.0f, settingsViewport->WorkPos.y + 30.0f), settingsPreferredSize,
		ImVec2(320.0f, 260.0f), ImVec2(20.0f, 20.0f));
	const ImVec2 workPos = settingsViewport->WorkPos;
	const ImVec2 workEnd = ImVec2(workPos.x + settingsViewport->WorkSize.x, workPos.y + settingsViewport->WorkSize.y);
	ImVec2 settingsPosition = settingsInitial.Position;
	if (auto *project = ImGui::FindWindowByName("HLAE Project");
		project && project->Active &&
		project->Pos.y + project->Size.y + 12.0f + settingsInitial.InitialSize.y <= workEnd.y)
		settingsPosition = ImVec2(project->Pos.x, project->Pos.y + project->Size.y + 12.0f);
	else if (auto *studio = ImGui::FindWindowByName("HLAE Studio"))
	{
		const float right = studio->Pos.x + studio->Size.x + 12.0f;
		const float below = studio->Pos.y + studio->Size.y + 12.0f;
		if (right + settingsInitial.InitialSize.x <= workEnd.x)
			settingsPosition = ImVec2(right, studio->Pos.y);
		else if (below + settingsInitial.InitialSize.y <= workEnd.y)
			settingsPosition = ImVec2(studio->Pos.x, below);
		else
			settingsPosition = ImVec2(workEnd.x - settingsInitial.InitialSize.x, workEnd.y - settingsInitial.InitialSize.y);
	}
	const auto settingsSizing = CalculateOverlayFloatingWindowSizing(
		settingsViewport->WorkPos, settingsViewport->WorkSize, settingsPosition,
		settingsPreferredSize, ImVec2(320.0f, 260.0f), ImVec2(20.0f, 20.0f));
	ImGui::SetNextWindowPos(settingsSizing.Position, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(settingsSizing.InitialSize, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSizeConstraints(settingsSizing.MinSize, settingsSizing.MaxSize);
	if (ImGui::Begin("HLAE Settings", &g_ShowSettingsWindow))
	{

			if (ImGui::Checkbox("Periodic recovery autosave", &g_Autosave))
				ImGui::MarkIniSettingsDirty();
			TextSecondary(
				"Unsaved work is also backed up on closing the overlay or loading another file.");
			if (ImGui::InputDouble("Autosave interval (seconds)", &g_AutosaveSeconds))
				ImGui::MarkIniSettingsDirty();
			g_AutosaveSeconds =
				std::isfinite(g_AutosaveSeconds) ? std::clamp(g_AutosaveSeconds, 5.0, 3600.0) : 30;
			if (ImGui::Button("Refresh recovery backups"))
				ScanRecovery();
			if (ImGui::Checkbox("Docking workspace", &g_Docking))
				ImGui::MarkIniSettingsDirty();
			ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
			// UI scale (DPI) controls
			float uiScaleTmp = g_UiScale;
			ImGui::SetNextItemWidth(ImGui::CalcTextSize("000.00x").x +
									ImGui::GetStyle().FramePadding.x * 6.0f);
			if (ImGui::SliderFloat("UI scale", &uiScaleTmp, 0.50f, 2.00f, "%.2fx",
								   ImGuiSliderFlags_AlwaysClamp))
				g_UiScale = uiScaleTmp;
			ImGui::SameLine();
			if (ImGui::SmallButton("90%"))
				g_UiScale = 0.90f;
			ImGui::SameLine();
			if (ImGui::SmallButton("100%"))
				g_UiScale = 1.00f;
			ImGui::SameLine();
			if (ImGui::SmallButton("125%"))
				g_UiScale = 1.25f;
			ImGui::SameLine();
			if (ImGui::SmallButton("150%"))
				g_UiScale = 1.50f;
			ImGui::SameLine();
			if (ImGui::SmallButton("200%"))
				g_UiScale = 2.00f;
			static float savedScale = g_UiScale;
			if (savedScale != g_UiScale)
			{
				savedScale = g_UiScale;
				ImGui::MarkIniSettingsDirty();
			}


			if (ImGui::Button("Open demo"))
				OpenDemoPicker();

			// UI Font picker
			ImGui::SameLine();
			{
				const char *items[] = {"Default (ImGui)", "Monospace", "Sans Serif", "Silly"};
				int prevChoice = g_FontChoice;

				ImGui::SetNextItemWidth(ImGui::CalcTextSize("Default (ImGui)   ").x +
										ImGui::GetStyle().FramePadding.x * 8.0f);
				if (ImGui::Combo("UI Font", &g_FontChoice, items, (int)(sizeof(items) / sizeof(items[0]))))
				{
					ImFont *chosen = g_FontDefault;

					if (g_FontChoice == 1)
						chosen = g_FontMono ? g_FontMono : g_FontDefault; // Monospace
					else if (g_FontChoice == 2)
						chosen = g_FontSans ? g_FontSans : g_FontDefault; // Sans Serif
					else if (g_FontChoice == 3)
						chosen = g_FontSilly ? g_FontSilly : g_FontDefault; // Silly

					ImGui::GetIO().FontDefault = chosen ? chosen : g_FontDefault;
					ImGui::MarkIniSettingsDirty();
				}

				// If the user picked a font that wasn't found, inform them (non-intrusively).
				if ((g_FontChoice == 1 && !g_FontMono) || (g_FontChoice == 2 && !g_FontSans) ||
					(g_FontChoice == 3 && !g_FontSilly))
				{
					ImGui::SameLine();
					TextSecondary("(font not found, using Default)");
				}
			}
			if (ImGui::CollapsingHeader("Appearance"))
			{
				TextSecondary("Affects overlay controls and selections; Demo Library category colors are unchanged.");
				bool changed = false;
				if (ImGui::ColorEdit3("Accent color", &g_OverlayAppearance.Accent.x))
					changed = true;
				ImGui::SameLine();
				if (ImGui::SmallButton("Reset accent"))
				{
					g_OverlayAppearance.Accent = ImVec4(0.62f, 0.65f, 0.69f, 1.0f);
					changed = true;
				}
				changed |= ImGui::Checkbox("Section backgrounds", &g_OverlayAppearance.SectionBackgrounds);
				const char *contrastOptions[] = {"Normal", "Higher"};
				changed |= ImGui::Combo("Contrast", &g_OverlayAppearance.Contrast,
					contrastOptions, IM_ARRAYSIZE(contrastOptions));
				const char *spacingOptions[] = {"Compact", "Relaxed"};
				changed |= ImGui::Combo("Spacing", &g_OverlayAppearance.Spacing,
					spacingOptions, IM_ARRAYSIZE(spacingOptions));
				if (changed)
					ImGui::MarkIniSettingsDirty();
			}

	}
	ImGui::End();
}

static void ApplyOverlayFontScale()
{
	static ImGuiContext *scaledContext = nullptr;
	static ImGuiStyle unscaledStyle;
	ImGuiContext *context = ImGui::GetCurrentContext();
	if (context != scaledContext)
	{
		unscaledStyle = ImGui::GetStyle();
		scaledContext = context;
	}
	// Scale every layout dimension from the unmodified style. Scaling the
	// current style repeatedly would compound padding and spacing each frame.
	ImGui::GetStyle() = unscaledStyle;
	ImGui::GetStyle().ScaleAllSizes(g_UiScale);

	float fontScale = g_UiScale;
	if (g_FontChoice == 2 || g_FontChoice == 3) fontScale *= 1.2f;
	const float snapped = floorf(fontScale * 16.0f + 0.5f) / 16.0f;
	ImGui::GetIO().FontGlobalScale = snapped;
}

static void ApplyOverlayVisualStyle()
{
	ImGuiStyle &style = ImGui::GetStyle();
	const ImVec4 accent(
		std::clamp(g_OverlayAppearance.Accent.x, 0.0f, 1.0f),
		std::clamp(g_OverlayAppearance.Accent.y, 0.0f, 1.0f),
		std::clamp(g_OverlayAppearance.Accent.z, 0.0f, 1.0f), 1.0f);
	const bool highContrast = g_OverlayAppearance.Contrast != 0;
	const ImVec4 panel(0.105f, 0.113f, 0.128f, 1.0f);
	const ImVec4 frame(0.135f, 0.145f, 0.162f, 1.0f);
	auto accentTint = [&accent](const ImVec4 &base, float amount, float alpha = 1.0f)
	{
		return ImVec4(
			base.x * (1.0f - amount) + accent.x * amount,
			base.y * (1.0f - amount) + accent.y * amount,
			base.z * (1.0f - amount) + accent.z * amount,
			alpha);
	};

	style.Colors[ImGuiCol_Text] = highContrast
		? ImVec4(0.96f, 0.97f, 0.98f, 1.0f) : ImVec4(0.90f, 0.91f, 0.93f, 1.0f);
	style.Colors[ImGuiCol_TextDisabled] = highContrast
		? ImVec4(0.82f, 0.84f, 0.87f, 1.0f) : ImVec4(0.70f, 0.72f, 0.76f, 1.0f);
	style.Colors[ImGuiCol_WindowBg] = ImVec4(0.075f, 0.081f, 0.093f, 1.0f);
	style.Colors[ImGuiCol_ChildBg] = g_OverlayAppearance.SectionBackgrounds
		? ImVec4(0.105f, 0.115f, 0.132f, 0.34f) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
	style.Colors[ImGuiCol_PopupBg] = ImVec4(0.095f, 0.103f, 0.118f, 0.98f);
	style.Colors[ImGuiCol_Border] = ImVec4(0.31f, 0.33f, 0.37f, highContrast ? 0.82f : 0.58f);
	style.Colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
	style.Colors[ImGuiCol_FrameBg] = frame;
	style.Colors[ImGuiCol_FrameBgHovered] = accentTint(frame, 0.14f);
	style.Colors[ImGuiCol_FrameBgActive] = accentTint(frame, 0.24f);
	style.Colors[ImGuiCol_TitleBg] = ImVec4(0.085f, 0.091f, 0.105f, 1.0f);
	style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.115f, 0.122f, 0.139f, 1.0f);
	style.Colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.075f, 0.081f, 0.093f, 1.0f);
	style.Colors[ImGuiCol_MenuBarBg] = panel;
	style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.065f, 0.071f, 0.083f, 0.65f);
	style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.27f, 0.29f, 0.33f, 0.72f);
	style.Colors[ImGuiCol_ScrollbarGrabHovered] = accentTint(ImVec4(0.27f, 0.29f, 0.33f, 1.0f), 0.24f, 0.9f);
	style.Colors[ImGuiCol_ScrollbarGrabActive] = accentTint(ImVec4(0.27f, 0.29f, 0.33f, 1.0f), 0.38f);
	style.Colors[ImGuiCol_CheckMark] = accent;
	style.Colors[ImGuiCol_SliderGrab] = accentTint(frame, 0.68f);
	style.Colors[ImGuiCol_SliderGrabActive] = accentTint(frame, 0.95f);
	style.Colors[ImGuiCol_Button] = accentTint(frame, 0.10f);
	style.Colors[ImGuiCol_ButtonHovered] = accentTint(frame, 0.22f);
	style.Colors[ImGuiCol_ButtonActive] = accentTint(frame, 0.34f);
	style.Colors[ImGuiCol_Header] = g_OverlayAppearance.SectionBackgrounds
		? accentTint(panel, 0.14f, 0.82f) : accentTint(panel, 0.10f, 0.20f);
	style.Colors[ImGuiCol_HeaderHovered] = accentTint(panel, 0.23f, 0.95f);
	style.Colors[ImGuiCol_HeaderActive] = accentTint(panel, 0.34f);
	style.Colors[ImGuiCol_Separator] = ImVec4(0.30f, 0.32f, 0.36f, highContrast ? 0.76f : 0.48f);
	style.Colors[ImGuiCol_SeparatorHovered] = accentTint(panel, 0.78f);
	style.Colors[ImGuiCol_SeparatorActive] = accent;
	style.Colors[ImGuiCol_ResizeGrip] = accentTint(panel, 0.35f, 0.22f);
	style.Colors[ImGuiCol_ResizeGripHovered] = accentTint(panel, 0.58f, 0.72f);
	style.Colors[ImGuiCol_ResizeGripActive] = accentTint(panel, 0.82f);
	style.Colors[ImGuiCol_Tab] = ImVec4(0.105f, 0.113f, 0.130f, 1.0f);
	style.Colors[ImGuiCol_TabHovered] = accentTint(panel, 0.28f);
	style.Colors[ImGuiCol_TabActive] = accentTint(panel, 0.22f);
	style.Colors[ImGuiCol_TabUnfocused] = ImVec4(0.085f, 0.092f, 0.107f, 1.0f);
	style.Colors[ImGuiCol_TabUnfocusedActive] = accentTint(panel, 0.12f);
	style.Colors[ImGuiCol_DockingPreview] = accentTint(panel, 0.62f, 0.70f);
	style.Colors[ImGuiCol_DockingEmptyBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
	style.Colors[ImGuiCol_TableHeaderBg] = ImVec4(0.15f, 0.16f, 0.18f, 1.0f);
	style.Colors[ImGuiCol_TableBorderStrong] = ImVec4(0.31f, 0.33f, 0.37f, highContrast ? 0.72f : 0.48f);
	style.Colors[ImGuiCol_TableBorderLight] = ImVec4(0.25f, 0.27f, 0.30f, highContrast ? 0.52f : 0.32f);
	style.Colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
	style.Colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.60f, 0.62f, 0.66f, 0.035f);
	style.Colors[ImGuiCol_NavHighlight] = ImVec4(accent.x, accent.y, accent.z, 0.82f);

	const float rounding = 2.0f * g_UiScale;
	style.WindowRounding = rounding;
	style.ChildRounding = rounding;
	style.PopupRounding = rounding + g_UiScale;
	style.FrameRounding = rounding;
	style.ScrollbarRounding = rounding;
	style.GrabRounding = rounding;
	style.TabRounding = rounding;
	style.WindowBorderSize = g_UiScale;
	style.FrameBorderSize = g_UiScale;
	style.PopupBorderSize = g_UiScale;
	style.ChildBorderSize = 0.0f;

	if (g_OverlayAppearance.Spacing != 0)
	{
		const float extra = g_UiScale;
		style.WindowPadding.x += extra;
		style.WindowPadding.y += extra;
		style.FramePadding.x += extra;
		style.FramePadding.y += 0.5f * extra;
		style.ItemSpacing.x += extra;
		style.ItemSpacing.y += extra;
		style.ItemInnerSpacing.x += 0.5f * extra;
		style.ItemInnerSpacing.y += 0.5f * extra;
		style.CellPadding.x += 0.5f * extra;
		style.CellPadding.y += 0.5f * extra;
	}
}

static void InitializeStudioDockLayout(ImGuiID dockspaceId, ImGuiViewport *viewport)
{
	if (!g_Docking || g_OverlayPaths.studioDockLayoutVersion >= kStudioDockLayoutVersion)
		return;
	// Leave smaller game windows floating; forcing three panes there would make
	// both the Studio inspector and the timeline unnecessarily cramped.
	if (!viewport || viewport->WorkSize.x < 1100.0f || viewport->WorkSize.y < 680.0f)
		return;

	ImGuiDockNode *root = ImGui::DockBuilderGetNode(dockspaceId);
	if (root && (root->ChildNodes[0] || root->ChildNodes[1] || root->Windows.Size > 0))
	{
		// Never rebuild an existing layout. Upgrade the selected-tab behavior once
		// for existing layouts created before we explicitly selected the Studio tab.
		g_StudioDockTabMigrationPending = true;
		g_OverlayPaths.studioDockLayoutVersion = kStudioDockLayoutVersion;
		SaveOverlayPreferences();
		return;
	}

	ImGui::DockBuilderRemoveNode(dockspaceId);
	ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
	ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);

	ImGuiID sequencerNode = 0, inspectorNode = 0, editorNode = 0;
	const float sequencerHeight = viewport->WorkSize.y < 760.0f ? 0.38f : 0.30f;
	ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.30f, &inspectorNode, &editorNode);
	ImGui::DockBuilderSplitNode(editorNode, ImGuiDir_Down, sequencerHeight, &sequencerNode, &editorNode);
	// Studio and Graph are alternate editors in the central workspace. The
	// Inspector remains visible in its own column, with Sequencer below.
	// Dock Studio first so it is the default selected tab on a fresh layout.
	ImGui::DockBuilderDockWindow("HLAE Studio", editorNode);
	ImGui::DockBuilderDockWindow("Campath Graph", editorNode);
	ImGui::DockBuilderDockWindow("HLAE Sequencer", sequencerNode);
	ImGui::DockBuilderDockWindow("HLAE Inspector", inspectorNode);
	ImGui::DockBuilderFinish(dockspaceId);

	// Dear ImGui 1.89 selects the last newly-added tab when a tab bar is first
	// created. Set the intended tab explicitly; DockBuilderDockWindow call order
	// alone does not determine the selected tab.
	if (ImGuiDockNode *editor = ImGui::DockBuilderGetNode(editorNode))
		// Dock nodes store ImGuiWindow::TabId, not ImGuiWindow::ID.
		editor->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr("HLAE Studio"));
	g_FocusStudioOnFirstDockLayout = true;
	// Docked windows are submitted later in this frame. Dear ImGui may select
	// a newly-added tab during that submission, so enforce the default only
	// after all docked windows have been submitted (at the end of Draw()).
	g_StudioDockInitialTabSelectionPending = true;

	g_ShowSequencer = true;
	g_ShowCurveEditor = true;
	g_ShowEditorInspector = true;
	g_OverlayPaths.studioDockLayoutVersion = kStudioDockLayoutVersion;
	ImGui::MarkIniSettingsDirty();
	SaveOverlayPreferences();
}

struct StudioWindowSizing
{
	ImVec2 Position;
	ImVec2 InitialSize;
	ImVec2 MinSize;
	ImVec2 MaxSize;
};

static StudioWindowSizing CalculateStudioWindowSizing(const ImVec2 &workPos, const ImVec2 &workSize)
{
	const float width = (std::max)(1.0f, workSize.x);
	const float height = (std::max)(1.0f, workSize.y);
	const ImVec2 initialSize(
		(std::max)(1.0f, (std::min)(1120.0f, width - 40.0f)),
		(std::max)(1.0f, (std::min)(740.0f, height - 60.0f)));
	const ImVec2 minSize((std::min)(680.0f, initialSize.x), (std::min)(420.0f, initialSize.y));
	const ImVec2 position(
		workPos.x + (std::min)(20.0f, (width - initialSize.x) * 0.5f),
		workPos.y + (std::min)(30.0f, (height - initialSize.y) * 0.5f));
	const ImVec2 maxSize(
		(std::max)(1.0f, width - (position.x - workPos.x)),
		(std::max)(1.0f, height - (position.y - workPos.y)));
	return {position, initialSize, minSize, maxSize};
}

static ImGuiDockNodeFlags StudioDockspaceFlagsForInteraction(bool draggingWindow, bool mouseReleased)
{
	// The central node normally passes input through to the game. It must become
	// a real target while dragging, and remain active on the release frame so
	// ImGui can complete a drop into an otherwise-empty region.
	return draggingWindow || mouseReleased
		? ImGuiDockNodeFlags_None
		: ImGuiDockNodeFlags_PassthruCentralNode;
}

static void DrawStudioDockSpace(bool keepAliveOnly = false)
{
	if (!g_Docking)
		return;

	ImGuiViewport *viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(viewport->WorkPos);
	ImGui::SetNextWindowSize(viewport->WorkSize);
	ImGui::SetNextWindowViewport(viewport->ID);

	// Keep the empty center transparent and pass input through during normal
	// gameplay. Activate it as a drop target only during the drag/release frames.
	const ImGuiContext *context = ImGui::GetCurrentContext();
	const ImGuiDockNodeFlags dockspaceFlags = keepAliveOnly
		? ImGuiDockNodeFlags_KeepAliveOnly
		: StudioDockspaceFlagsForInteraction(
			context && context->MovingWindow != nullptr, ImGui::GetIO().MouseReleased[0]);
	ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
		ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
		ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
		ImGuiWindowFlags_NoBackground;
	// KeepAliveOnly must not leave the full-viewport host window consuming game input.
	if (keepAliveOnly)
		hostFlags |= ImGuiWindowFlags_NoInputs;

	char label[32];
	ImFormatString(label, IM_ARRAYSIZE(label), "DockSpaceViewport_%08X", viewport->ID);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::Begin(label, nullptr, hostFlags);
	ImGui::PopStyleVar(3);

	// Use the same ID as DockSpaceOverViewport(), and build before submitting the node.
	const ImGuiID dockspaceId = ImGui::GetID("DockSpace");
	// KeepAliveOnly prevents ImGui from pruning docked windows while the overlay
	// is hidden. Do not build a first-use layout until the user actually opens it.
	if (!keepAliveOnly)
		InitializeStudioDockLayout(dockspaceId, viewport);

	// A tab bar may be rebuilt when docked windows reappear. Dear ImGui 1.89.9
	// auto-selects the last newly-added tab in that case. Snapshot the user's
	// selected tab IDs before DockSpace() updates the nodes, then restore those
	// IDs after every docked window has been submitted (without restoring focus).
	if (!keepAliveOnly && g_OverlayDockTabCaptureRequested)
	{
		g_OverlayDockTabCaptureRequested = false;
		g_OverlayDockTabsToRestore.clear();
		if (!g_StudioDockInitialTabSelectionPending && !g_StudioDockTabMigrationPending)
		{
			auto captureNode = [&](auto &&self, ImGuiDockNode *node) -> void
			{
				if (!node)
					return;
				// A tab click can leave a selection request queued until the next tab-bar
				// layout. Prefer that request over the previous frame's selected ID.
				const ImGuiID selectedTab = node->TabBar && node->TabBar->NextSelectedTabId
					? node->TabBar->NextSelectedTabId
					: node->TabBar && node->TabBar->SelectedTabId
						? node->TabBar->SelectedTabId : node->SelectedTabId;
				if (selectedTab)
				{
					g_OverlayDockTabsToRestore.push_back({node->ID, selectedTab});
					// Seed the persistent node before DockSpace() can rebuild its
					// tab bar and auto-select the last newly-added tab.
					node->SelectedTabId = selectedTab;
					if (node->TabBar)
					{
						node->TabBar->SelectedTabId = selectedTab;
						node->TabBar->NextSelectedTabId = 0;
					}
				}
				self(self, node->ChildNodes[0]);
				self(self, node->ChildNodes[1]);
			};
			captureNode(captureNode, ImGui::DockBuilderGetNode(dockspaceId));
			g_OverlayDockTabRestorePending = !g_OverlayDockTabsToRestore.empty();
		}
	}

	ImGui::PushStyleColor(ImGuiCol_DockingEmptyBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
	ImGui::DockSpace(dockspaceId, ImVec2(0.0f, 0.0f), dockspaceFlags);
	ImGui::PopStyleColor();
	ImGui::End();
}

void Draw()
{
	ApplyOverlayFontScale();
	ApplyOverlayVisualStyle();
	ApplyDemoLibraryOverlaySettings(MakeDemoLibraryOverlayContext());
	PollDemoLibrary();
	CheckOverlayPreferences();
	g_CameraGuidesPublished.store(g_ShowCameraGuides);
	g_TransitionGuidePublished.store(g_SelectedCameraClip);
	g_TransitionGuidesPublished.store(g_ShowTransitionGuide);
	g_CameraFrustumsPublished.store(g_CameraFrustums);
	DrawPreviewHud();
	PollTimelineIndex();
	AutoIndexRequestedDemo(MakeDemoLibraryOverlayContext());
    PollDemoLibraryPendingSeek(MakeDemoLibraryOverlayContext());
	if (!g_Open)
	{
		// Continue submitting the dockspace in keep-alive mode so ImGui retains
		// each node's selected tab while the overlay windows are not visible.
		DrawStudioDockSpace(true);
		return;
	}
	DrawCinematicFiles();
	static bool subscribed = false;
	if (!subscribed)
	{
		g_Hook_VClient_RenderView.m_CamPath.OnChangedAdd(PathChanged, nullptr);
		subscribed = true;
	}
	HistoryObserve();
	auto &document = g_Hook_VClient_RenderView.m_CamPaths;
	if (g_GestureStart &&
		(g_GestureOwner != document.GetId(document.GetActive()) ||
		 g_GestureRevision != g_Hook_VClient_RenderView.m_CamPath.GetRevision() || IsMouseLook()))
		CancelEditGesture();
	if (ImGui::IsMouseClicked(0) && !ImGui::GetIO().WantTextInput)
	{
		g_GestureStart =
			std::make_unique<CamPathCollection::State>(g_Hook_VClient_RenderView.m_CamPaths.CaptureState());
		g_GestureOwner = document.GetId(document.GetActive());
		g_GestureRevision = g_Hook_VClient_RenderView.m_CamPath.GetRevision();
		g_CancelGesture = false;
	}
	if (g_GestureStart && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && ImGui::IsMouseDown(0))
	{
		g_Hook_VClient_RenderView.m_CamPaths.RestoreState(*g_GestureStart);
		g_CurveKeyDrag = false;
		g_CancelGesture = true;
		ImGui::ClearActiveID();
		g_DocumentStatus = "Drag cancelled.";
	}
	if (ImGui::IsKeyPressed(ImGuiKey_RightCtrl, false))
	{
		g_GraphRightCtrlHeld = true;
		g_GraphRightCtrlChord = false;
	}
	if (g_GraphRightCtrlHeld)
		for (int key = ImGuiKey_Tab; key < ImGuiKey_GamepadStart; ++key)
			if (key != ImGuiKey_RightCtrl && ImGui::IsKeyPressed((ImGuiKey)key, false))
				g_GraphRightCtrlChord = true;
	if (g_GraphRightCtrlHeld &&
		(ImGui::GetIO().MouseWheel != 0 || ImGui::GetIO().MouseWheelH != 0 || ImGui::IsMouseClicked(0) ||
		 ImGui::IsMouseClicked(1) || ImGui::IsMouseClicked(2)))
		g_GraphRightCtrlChord = true;
	if (g_GraphRightCtrlHeld && ImGui::IsKeyReleased(ImGuiKey_RightCtrl))
	{
		g_GraphRightCtrlHeld = false;
		if (!g_GraphRightCtrlChord && !ImGui::GetIO().WantTextInput &&
			(MirvCam_SequencePreviewActive() || !MirvCam_RigNavigation()) && !g_CamerasTabActive)
			MirvCampathPreview_Seek();
	}
	if (MirvCam_SequencePreviewActive() &&
		(ImGui::GetIO().WantTextInput || g_CancelGesture ||
		 ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)))
	{
		MirvCam_PreviewKey(VK_LEFT, false, false);
		MirvCam_PreviewKey(VK_RIGHT, false, false);
	}
	if (!ImGui::GetIO().WantTextInput && !g_CancelGesture &&
		!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
	{
		if (MirvCampathPreview_IsActive() && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyAlt &&
			ImGui::IsKeyPressed(ImGuiKey_Tab, false)) MirvCam_TogglePreviewNavigation();
		if (MirvCam_SequencePreviewActive())
		{
			const bool navigate =
				!ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyAlt;
			MirvCam_PreviewKey(VK_LEFT, navigate && ImGui::IsKeyDown(ImGuiKey_LeftArrow), false);
			MirvCam_PreviewKey(VK_RIGHT, navigate && ImGui::IsKeyDown(ImGuiKey_RightArrow), false);
		}
		if(MirvCam_RigPreviewActive() && !ImGui::GetIO().KeyCtrl)
		{
			const ImGuiKey keys[]={ImGuiKey_UpArrow,ImGuiKey_DownArrow,ImGuiKey_Home,ImGuiKey_End,ImGuiKey_Escape};
			const unsigned int codes[]={VK_UP,VK_DOWN,VK_HOME,VK_END,VK_ESCAPE};
			for(int i=0;i<5;++i)if(ImGui::IsKeyPressed(keys[i],false))MirvCam_PreviewKey(codes[i],true,false);
		}

		if (g_GraphRightCtrlHeld && !IsMouseLook() && !g_Hook_VClient_RenderView.IsSourceUiActive())
		{
			const ImGuiKey arrows[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow,
			                           ImGuiKey_DownArrow, ImGuiKey_Home,       ImGuiKey_End};
			const unsigned int keys[] = {VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_HOME, VK_END};
			for (size_t i = 0; i < 6; ++i)
			{
				if (ImGui::IsKeyPressed(arrows[i], false))
					SceneCacheNavigationKey(keys[i], true);
				if (i < 4 && ImGui::IsKeyDown(arrows[i]) && !ImGui::IsKeyDown(arrows[i ^ 1]))
				{
					const double held = ImGui::GetKeyData(arrows[i])->DownDuration - .3;
					if (held > 0)
						SceneCacheScrubKey(keys[i], (std::min)(double(ImGui::GetIO().DeltaTime), held));
				}
			}
		}
		if (!g_CamerasTabActive && !MirvCam_RigNavigation() && ImGui::IsKeyPressed(ImGuiKey_E, false))
		{
			if (ImGui::GetIO().KeyCtrl)
			{
				if (!ImGui::GetIO().KeyShift)
					PreviewInsert();
			}
			else
				PreviewCapture(ImGui::GetIO().KeyShift);
		}
		if (!g_CamerasTabActive && !MirvCam_RigNavigation() && ImGui::IsKeyPressed(ImGuiKey_Delete, false))
		{
			CancelEditGesture();
			g_Hook_VClient_RenderView.m_CamPath.DeleteSelected();
		}
		if (!g_CamerasTabActive && !MirvCam_RigNavigation() && ImGui::IsKeyPressed(ImGuiKey_Y, false))
			PreviewHold(ImGui::GetIO().KeyShift);

		if (!g_CamerasTabActive && !MirvCam_RigNavigation() && ImGui::GetIO().KeyCtrl &&
			ImGui::IsKeyPressed(ImGuiKey_A, false))
		{
			if (ImGui::GetIO().KeyShift)
				PreviewAnchor();
			else
				PreviewSelectAll();
		}
	}
	if (ImGui::GetIO().KeyCtrl && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Z, false))
		HistoryUndo(ImGui::GetIO().KeyShift);

	DrawStudioDockSpace();
	if (!s_campathDialogsInit)
	{
		s_campathOpenDialog.SetTitle("Open Campath");
		s_campathOpenDialog.SetTypeFilters({".xml"});
		s_campathSaveDialog.SetTitle("Save Campath");
		s_campathSaveDialog.SetTypeFilters({".xml"});
		s_campathDialogsInit = true;
	}

	ImGuizmo::BeginFrame();
	g_CamerasTabActive = false;
	const ImGuiViewport *studioViewport = ImGui::GetMainViewport();
	const StudioWindowSizing studioSizing =
		CalculateStudioWindowSizing(studioViewport->WorkPos, studioViewport->WorkSize);
	ImGui::SetNextWindowPos(studioSizing.Position, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(studioSizing.InitialSize, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSizeConstraints(studioSizing.MinSize, studioSizing.MaxSize);
	if (g_FocusStudioOnFirstDockLayout)
	{
		ImGui::SetNextWindowFocus();
		g_FocusStudioOnFirstDockLayout = false;
	}
	if (ImGui::Begin("HLAE Studio", nullptr,
		ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoFocusOnAppearing))
	{
	if (ImGui::BeginMenuBar())
	{
		if (ImGui::BeginMenu("Project"))
		{
			if (ImGui::MenuItem("Open camera project..."))
				g_CinematicFileAction = 2;
			if (ImGui::MenuItem("Save camera project..."))
				g_CinematicFileAction = 1;
			ImGui::Separator();
			if (ImGui::BeginMenu("Campath files"))
			{
				if (ImGui::MenuItem("Open path...")) RequestOpenCampath(false);
				if (ImGui::MenuItem("Open collection...")) RequestOpenCampath(true);
				ImGui::Separator();
				if (ImGui::MenuItem("Save path")) RequestSaveCampath(false, false);
				if (ImGui::MenuItem("Save path as...")) RequestSaveCampath(false, true);
				if (ImGui::MenuItem("Save all paths")) RequestSaveCampath(true, false);
				if (ImGui::MenuItem("Save all paths as...")) RequestSaveCampath(true, true);
				ImGui::Separator();
				if (ImGui::MenuItem("Export classic campath XML...")) RequestExportClassicCampath();
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu("Bake"))
			{
				if (ImGui::MenuItem("Bake camera sequence..."))
				{
					g_ShowProjectWindow = true;
					g_FocusCinematicBakePanel = "sequence";
				}
				auto camerasForMenu = MirvCam_Cameras();
				auto selectedCameraForMenu = std::find_if(camerasForMenu.begin(), camerasForMenu.end(),
					[](const auto &camera) { return camera.Selected; });
				const bool haveSelectedCamera = selectedCameraForMenu != camerasForMenu.end();
				if (ImGui::MenuItem("Bake selected camera...", nullptr, false, haveSelectedCamera))
				{
					g_ShowProjectWindow = true;
					g_FocusCinematicBakePanel = std::to_string(selectedCameraForMenu->Id);
				}
				ImGui::EndMenu();
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Project tools...")) g_ShowProjectWindow = true;
			ImGui::Separator();
			if (ImGui::MenuItem("Clear project contents..."))
				g_RequestClearProjectContentsPopup = true;
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Window"))
		{
			ImGui::MenuItem("Project", nullptr, &g_ShowProjectWindow);
			ImGui::MenuItem("Settings", nullptr, &g_ShowSettingsWindow);
			ImGui::Separator();
			ImGui::MenuItem("Sequencer", nullptr, &g_ShowSequencer);
			ImGui::MenuItem("Campath Graph", nullptr, &g_ShowCurveEditor);
			ImGui::MenuItem("Inspector", nullptr, &g_ShowEditorInspector);
			ImGui::MenuItem("Mirv Camera", nullptr, &g_ShowCameraControl);
			ImGui::MenuItem("Gizmo", nullptr, &g_ShowGizmo);
			ImGui::EndMenu();
		}
		ImGui::EndMenuBar();
	}
	// Open at the Studio window's popup level, not inside the Project menu's
	// popup stack. The modal is submitted later in this same window.
	if (g_RequestClearProjectContentsPopup)
	{
		g_RequestClearProjectContentsPopup = false;
		ImGui::OpenPopup("Clear project contents");
	}
	const bool projectDirty = MirvCam_ProjectDirty();
	const char *studioProjectState = projectDirty ? "Unsaved changes" : "Saved";
	const float studioToolbarRequiredWidth =
		ImGui::CalcTextSize("Undo").x + ImGui::CalcTextSize("Redo").x +
		ImGui::CalcTextSize("Project tools").x + ImGui::CalcTextSize("Preferences").x +
		8.0f * ImGui::GetStyle().FramePadding.x + 4.0f * ImGui::GetStyle().ItemSpacing.x +
		ImGui::CalcTextSize(studioProjectState).x;
	if (ImGui::GetContentRegionAvail().x >= studioToolbarRequiredWidth)
	{
		if (ImGui::Button("Undo")) HistoryUndo(false);
		ImGui::SameLine();
		if (ImGui::Button("Redo")) HistoryUndo(true);
		ImGui::SameLine();
		if (projectDirty)
			ImGui::TextColored(ImVec4(0.88f, 0.76f, 0.52f, 1.0f), "%s", studioProjectState);
		else
			TextSecondary("%s", studioProjectState);
		ImGui::SameLine();
		if (ImGui::Button("Project tools")) g_ShowProjectWindow = true;
		ImGui::SameLine();
		if (ImGui::Button("Preferences")) g_ShowSettingsWindow = true;
	}
	else
	{
		const char *historyActions[] = {"Undo", "Redo"};
		const bool historyActionsInline = OverlayButtonRowFits(historyActions, IM_ARRAYSIZE(historyActions));
		const ImVec2 historyButtonSize = historyActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
		if (ImGui::Button("Undo", historyButtonSize)) HistoryUndo(false);
		if (historyActionsInline) ImGui::SameLine();
		if (ImGui::Button("Redo", historyButtonSize)) HistoryUndo(true);
		if (projectDirty)
			ImGui::TextColored(ImVec4(0.88f, 0.76f, 0.52f, 1.0f), "%s", studioProjectState);
		else
			TextSecondary("%s", studioProjectState);
		const char *windowActions[] = {"Project tools", "Preferences"};
		const bool windowActionsInline = OverlayButtonRowFits(windowActions, IM_ARRAYSIZE(windowActions));
		const ImVec2 windowButtonSize = windowActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
		if (ImGui::Button("Project tools", windowButtonSize)) g_ShowProjectWindow = true;
		if (windowActionsInline) ImGui::SameLine();
		if (ImGui::Button("Preferences", windowButtonSize)) g_ShowSettingsWindow = true;
	}
	if (g_ShowProjectImportNotification)
	{
		ImGui::Separator();
		ImGui::TextUnformatted("Project imported successfully");
		TextSecondary("%s", g_ProjectImportSummary.c_str());
		if (ImGui::SmallButton("Open Project Tools"))
			g_ShowProjectWindow = true;
		ImGui::SameLine();
		if (ImGui::SmallButton("Dismiss import notice"))
		{
			g_ShowProjectImportNotification = false;
			g_ProjectImportSummary.clear();
		}
	}
	if (!g_DocumentStatus.empty() || g_RecoveryWritten)
	{
		if (!g_DocumentStatus.empty())
		{
			TextSecondary("Status (hover)");
			if (ImGui::IsItemHovered())
				DrawOverlayTooltip(g_DocumentStatus.c_str());
		}
		if (g_RecoveryWritten)
		{
			if (!g_DocumentStatus.empty()) ImGui::SameLine();
			TextSecondary("Recovery backup available");
			if (ImGui::IsItemHovered())
				DrawOverlayTooltip("An automatic recovery copy of unsaved campath work is available. Use Project tools to inspect or restore it.");
		}
	}
	if (ImGui::BeginChild("##studio_workspace_scroll", ImVec2(0, 0), false))
	{
	if (BeginMainTabBar("##hlae_tabs"))
	{
		if (ImGui::BeginTabItem("Editor", nullptr,
			(g_FocusCameras || g_FocusModifierLibrary || g_FocusCameraClipsResources ||
			 g_FocusSequenceModifierResources || g_FocusCommandMarkersResources ||
			 g_FocusResourcesEditor)
				? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None))
		{
			if (g_FocusResourcesEditor)
				g_FocusResourcesEditor = false;
			if (g_FocusCameras)
			{
				g_OverlayPaths.editorWorkspaceTab = 1;
				g_FocusCameras = false;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
				SetEditorInspectorContext(1);
			}
			if (g_FocusModifierLibrary)
			{
				g_OverlayPaths.editorWorkspaceTab = 2;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
				SetEditorInspectorContext(5);
			}
			if (g_FocusCameraClipsResources)
			{
				g_OverlayPaths.editorWorkspaceTab = 3;
				g_FocusCameraClipsResources = false;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
				SetEditorInspectorContext(3);
			}
			if (g_FocusSequenceModifierResources)
			{
				g_OverlayPaths.editorWorkspaceTab = 4;
				g_FocusSequenceModifierResources = false;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
				SetEditorInspectorContext(4);
			}
			if (g_FocusCommandMarkersResources)
			{
				g_OverlayPaths.editorWorkspaceTab = 5;
				g_FocusCommandMarkersResources = false;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
				SetEditorInspectorContext(2);
			}

			const float editorContentWidth = ImGui::GetContentRegionAvail().x;
			const float editorAvailableHeight = ImGui::GetContentRegionAvail().y;
			const ImGuiStyle &editorStyle = ImGui::GetStyle();
			const std::size_t resourceCameraCount = MirvCam_Cameras().size();
			const std::size_t resourceEffectCount = MirvCam_Modifiers().size();
			const std::size_t resourceClipCount = MirvCam_Clips().size();
			const std::size_t resourceAdjustmentCount = MirvCam_SequenceModifiers().size();
			const std::size_t resourceCommandCount = g_CommandSystem.GetTickMarkers().size();
			auto &resourcePaths = g_Hook_VClient_RenderView.m_CamPaths;
			const std::string resourcePathCountLabel =
				std::to_string(resourcePaths.GetUserPathCount()) + " paths";
			const std::string resourceCameraCountLabel =
				std::to_string(resourceCameraCount) + " cameras";
			const std::string resourceEffectCountLabel =
				std::to_string(resourceEffectCount) + " definitions";
			const std::string resourceClipCountLabel =
				std::to_string(resourceClipCount) + " clips";
			const std::string resourceAdjustmentCountLabel =
				std::to_string(resourceAdjustmentCount) + " adjustments";
			const std::string resourceCommandCountLabel =
				std::to_string(resourceCommandCount) + " markers";
			const char *resourceItemLabels[] = {"Resources", "Campath", "Cameras", "Effects", "Clips", "Adjustments", "Commands"};
			float resourceLabelWidth = 0.0f;
			for (const char *label : resourceItemLabels)
				resourceLabelWidth = (std::max)(resourceLabelWidth, ImGui::CalcTextSize(label).x);
			resourceLabelWidth = (std::max)(resourceLabelWidth,
				ImGui::CalcTextSize(resourcePathCountLabel.c_str()).x);
			resourceLabelWidth = (std::max)(resourceLabelWidth,
				ImGui::CalcTextSize(resourceCameraCountLabel.c_str()).x);
			resourceLabelWidth = (std::max)(resourceLabelWidth,
				ImGui::CalcTextSize(resourceEffectCountLabel.c_str()).x);
			resourceLabelWidth = (std::max)(resourceLabelWidth,
				ImGui::CalcTextSize(resourceClipCountLabel.c_str()).x);
			resourceLabelWidth = (std::max)(resourceLabelWidth,
				ImGui::CalcTextSize(resourceAdjustmentCountLabel.c_str()).x);
			resourceLabelWidth = (std::max)(resourceLabelWidth,
				ImGui::CalcTextSize(resourceCommandCountLabel.c_str()).x);
			// This is the minimum column width needed by the outer Resources child.
			// Path-name rows handle longer names with their own horizontal scrollbar.
			const float resourceActionWidth = resourceLabelWidth +
				2.0f * editorStyle.FramePadding.x + 2.0f * editorStyle.CellPadding.x +
				2.0f * editorStyle.WindowPadding.x + editorStyle.ScrollbarSize + 12.0f;
			const float minimumEditorWidth = 300.0f * g_UiScale;
			// Stack the resource rail before it can starve the editor pane.
			const bool stackResources = editorContentWidth <
				resourceActionWidth + minimumEditorWidth + editorStyle.ItemSpacing.x;
			const float resourcesRailWidth = (std::min)(
				(std::max)(resourceActionWidth, editorContentWidth * 0.30f),
				(std::max)(0.0f, editorContentWidth - minimumEditorWidth));
			const float stackedResourcesHeight = (std::min)(
				editorAvailableHeight * 0.46f,
				(std::max)(140.0f * g_UiScale, editorAvailableHeight * 0.34f));
			// Give the Resources rail its own directly-sized child window. In a
			// table cell, full-width Selectables can inherit a collapsed inner
			// content width at elevated UI scales even when the column is wide.
			auto setEditorPage = [](int page)
			{
				if (g_OverlayPaths.editorWorkspaceTab != page)
				{
					g_OverlayPaths.editorWorkspaceTab = page;
					ImGui::MarkIniSettingsDirty();
					SaveOverlayPreferences();
				}
				SetEditorInspectorContext(page == 0 ? 0 : page == 1 ? 1 :
					page == 3 ? 3 : page == 4 ? 4 : page == 5 ? 2 : 5);
			};
			if (ImGui::BeginChild("##editor_resources_pane",
				ImVec2(stackResources ? 0.0f : resourcesRailWidth,
					stackResources ? stackedResourcesHeight : 0.0f), false))
				{
				static char resourceSearch[128] = {};
				static bool resourceCategoryOpen[6] = {};
				static bool resourceCategoryOpenInitialized = false;
				if (!resourceCategoryOpenInitialized)
				{
					resourceCategoryOpen[std::clamp(g_OverlayPaths.editorWorkspaceTab, 0, 5)] = true;
					resourceCategoryOpenInitialized = true;
				}
				ImGui::TextUnformatted("Resources");
				ImGui::SetNextItemWidth(-1.0f);
				ImGui::InputTextWithHint("##resource_project_search", "Search project...", resourceSearch, sizeof(resourceSearch));
				ImGui::Separator();

				auto matchesResourceSearch = [&](const std::string &value)
				{
					if (!resourceSearch[0]) return true;
					const std::string needle(resourceSearch);
					return std::search(value.begin(), value.end(), needle.begin(), needle.end(),
						[](unsigned char a, unsigned char b)
						{
							return std::tolower(a) == std::tolower(b);
						}) != value.end();
				};
				int resourceSearchMatches = 0;
				auto browserCategory = [&](const std::string &label, int page, const std::string &count)
				{
					const float arrowWidth = ImGui::GetFrameHeight();
					const float labelWidth = (std::max)(1.0f,
						ImGui::GetContentRegionAvail().x - arrowWidth - ImGui::GetStyle().ItemSpacing.x);
					if (ImGui::Selectable(label.c_str(), g_OverlayPaths.editorWorkspaceTab == page,
						ImGuiSelectableFlags_None, ImVec2(labelWidth, 0.0f)))
					{
						setEditorPage(page);
					}
					ImGui::SameLine();
					ImGui::PushID(page);
					ImGui::BeginDisabled(resourceSearch[0] != 0);
					if (ImGui::ArrowButton("##resource_category_toggle",
						resourceCategoryOpen[page] ? ImGuiDir_Down : ImGuiDir_Right))
						resourceCategoryOpen[page] = !resourceCategoryOpen[page];
					ImGui::EndDisabled();
					ImGui::PopID();
					TextSecondary("%s", count.c_str());
					return resourceSearch[0] != 0 || resourceCategoryOpen[page];
				};
				if (ImGui::BeginChild("##resource_project_browser_list", ImVec2(0.0f, 0.0f), false,
					ImGuiWindowFlags_AlwaysVerticalScrollbar))
				{
					const std::string assetsLabel = "Project assets (" +
						std::to_string(resourcePaths.GetUserPathCount() + resourceCameraCount + resourceEffectCount) + ")";
					if (resourceSearch[0]) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
					if (ImGui::CollapsingHeader(assetsLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
					{
						const std::string pathsLabel = "Campath";
						if (browserCategory(pathsLabel, 0, resourcePathCountLabel))
						{
							bool any = false;
							for (size_t i = 0; i < resourcePaths.GetCount(); ++i)
							{
								if (resourcePaths.IsImplicitEmptyPlaceholder(i)) continue;
								const std::string name = resourcePaths.GetName(i);
							if (!matchesResourceSearch(name)) continue;
							any = true;
							ImGui::PushID(("resource_path_" + std::to_string(resourcePaths.GetId(i))).c_str());
							if (ImGui::Selectable(name.c_str(), i == resourcePaths.GetActive()))
							{
								resourcePaths.Select(i);
								setEditorPage(0);
						}
							bool duplicate = false, remove = false;
							if (ImGui::BeginPopupContextItem("resource_path_context"))
							{
								if (ImGui::MenuItem("Make active")) { resourcePaths.Select(i); setEditorPage(0); }
								duplicate = ImGui::MenuItem("Duplicate");
								remove = ImGui::MenuItem("Remove");
								ImGui::EndPopup();
							}
							if (duplicate) { resourcePaths.Select(i); resourcePaths.NewPath({}, true); setEditorPage(0); }
							if (remove) { resourcePaths.Remove(i); setEditorPage(0); }
							if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());
							ImGui::PopID();
							++resourceSearchMatches;
							}
							if (!any) TextSecondary(resourceSearch[0] ? "No matching campaths." : "No campaths yet.");
						}
						const std::string camerasLabel = "Cameras";
						if (browserCategory(camerasLabel, 1, resourceCameraCountLabel))
						{
							bool any = false;
							for (const auto &camera : MirvCam_Cameras())
							{
								if (!matchesResourceSearch(camera.Name)) continue;
								any = true;
								ImGui::PushID(("resource_camera_" + std::to_string(camera.Id)).c_str());
								if (ImGui::Selectable(camera.Name.c_str(), camera.Selected))
								{
									g_SelectedCameraIds.assign(1, camera.Id);
									g_ObservedCameraSelection = camera.Id;
									g_CameraSelectionRangeAnchor = camera.Id;
									MirvCam_SelectCamera(camera.Id);
									setEditorPage(1);
									SetEditorInspectorContext(1);
								}
								if (ImGui::BeginPopupContextItem("resource_camera_context"))
								{
									if (ImGui::MenuItem("Select only this camera"))
									{
										g_SelectedCameraIds.assign(1, camera.Id);
										g_ObservedCameraSelection = camera.Id;
										g_CameraSelectionRangeAnchor = camera.Id;
										MirvCam_SelectCamera(camera.Id);
										setEditorPage(1);
										SetEditorInspectorContext(1);
									}
									if (ImGui::MenuItem("Open Cameras"))
										{ setEditorPage(1); SetEditorInspectorContext(1); }
									ImGui::EndPopup();
								}
								if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", camera.Name.c_str());
								ImGui::PopID();
								++resourceSearchMatches;
							}
							if (!any) TextSecondary(resourceSearch[0] ? "No matching cameras." : "No cameras yet.");
						}
						const std::string effectsLabel = "Effects";
						if (browserCategory(effectsLabel, 2, resourceEffectCountLabel))
						{
							bool any = false;
							for (const auto &effect : MirvCam_Modifiers())
							{
								if (!matchesResourceSearch(effect.Name)) continue;
								any = true;
								ImGui::PushID(("resource_effect_" + std::to_string(effect.Id)).c_str());
								if (ImGui::Selectable(effect.Name.c_str(), g_SelectedModifierDefinition == effect.Id))
								{
									g_SelectedModifierDefinition = effect.Id;
									setEditorPage(2);
									SetEditorInspectorContext(5);
								}
								bool duplicate = false, remove = false;
								if (ImGui::BeginPopupContextItem("resource_effect_context"))
								{
									if (ImGui::MenuItem("Open Effects")) { setEditorPage(2); SetEditorInspectorContext(5); }
									duplicate = ImGui::MenuItem("Duplicate");
									remove = ImGui::MenuItem("Remove");
									ImGui::EndPopup();
								}
								if (duplicate)
								{
									auto copy = effect; copy.Id = 0; copy.Name += " copy";
									if (MirvCam_SetModifier(copy)) g_SelectedModifierDefinition = copy.Id;
								}
								if (remove)
								{
									if (MirvCam_RemoveModifier(effect.Id) && g_SelectedModifierDefinition == effect.Id)
									g_SelectedModifierDefinition = 0;
								}
								if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", effect.Name.c_str());
								ImGui::PopID();
								++resourceSearchMatches;
							}
							if (!any) TextSecondary(resourceSearch[0] ? "No matching effects." : "No reusable effects yet.");
						}
					}
					const std::string sequenceLabel = "Sequence items (" +
						std::to_string(resourceClipCount + resourceAdjustmentCount + resourceCommandCount) + ")";
					if (resourceSearch[0]) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
					if (ImGui::CollapsingHeader(sequenceLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
					{
						const std::string clipsLabel = "Clips";
						if (browserCategory(clipsLabel, 3, resourceClipCountLabel))
						{
							bool any = false;
							for (const auto &clip : MirvCam_Clips())
							{
								const std::string name = CameraClipSourceName(clip.Campath, clip.Target);
								if (!matchesResourceSearch(name)) continue;
								any = true;
								ImGui::PushID(("resource_clip_" + std::to_string(clip.Id)).c_str());
								const std::string label = name + "##clip";
								if (ImGui::Selectable(label.c_str(), g_SelectedCameraClip == clip.Id))
								{
									g_SelectedCameraClip = clip.Id;
									g_SelectedSequenceModifier = ~std::uint64_t(0);
									setEditorPage(3);
									SetEditorInspectorContext(3);
								}
								if (ImGui::BeginPopupContextItem("resource_clip_context"))
								{
									if (ImGui::MenuItem("Open Camera clips")) { setEditorPage(3); SetEditorInspectorContext(3); }
										if (ImGui::MenuItem("Delete clip") && MirvCam_RemoveClip(clip.Id))
										if (g_SelectedCameraClip == clip.Id) g_SelectedCameraClip = ~std::uint64_t(0);
									ImGui::EndPopup();
								}
								if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());
								ImGui::PopID();
								++resourceSearchMatches;
							}
							if (!any) TextSecondary(resourceSearch[0] ? "No matching camera clips." : "No camera clips yet.");
						}
						const auto resourceEffects = MirvCam_Modifiers();
						const auto resourceAdjustments = MirvCam_SequenceModifiers();
						const std::string adjustmentsLabel = "Adjustments";
						if (browserCategory(adjustmentsLabel, 4, resourceAdjustmentCountLabel))
						{
							bool any = false;
							for (const auto &adjustment : resourceAdjustments)
							{
								const auto effect = std::find_if(resourceEffects.begin(), resourceEffects.end(),
									[&](const auto &item) { return item.Id == adjustment.Definition; });
								const std::string name = effect == resourceEffects.end()
									? "Missing effect" : effect->Name;
								if (!matchesResourceSearch(name)) continue;
								any = true;
								ImGui::PushID(("resource_adjustment_" + std::to_string(adjustment.Id)).c_str());
								const std::string label = "Track " + std::to_string(adjustment.Track + 1) + ": " + name + "##adjustment";
								if (ImGui::Selectable(label.c_str(), g_SelectedSequenceModifier == adjustment.Id))
							{
								SelectSequenceModifier(adjustment);
								setEditorPage(4);
							}
								if (ImGui::BeginPopupContextItem("resource_adjustment_context"))
								{
									if (ImGui::MenuItem("Open Adjustments")) { SelectSequenceModifier(adjustment); setEditorPage(4); }
										if (ImGui::MenuItem("Delete adjustment") && MirvCam_RemoveSequenceModifier(adjustment.Id))
										if (g_SelectedSequenceModifier == adjustment.Id) g_SelectedSequenceModifier = ~std::uint64_t(0);
									ImGui::EndPopup();
								}
								if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());
								ImGui::PopID();
								++resourceSearchMatches;
							}
							if (!any) TextSecondary(resourceSearch[0] ? "No matching adjustments." : "No sequence adjustments yet.");
						}
						const auto &resourceCommands = g_CommandSystem.GetTickMarkers();
						const std::string commandsLabel = "Commands";
						if (browserCategory(commandsLabel, 5, resourceCommandCountLabel))
						{
							bool any = false;
							for (const auto &marker : resourceCommands)
							{
								if (!matchesResourceSearch(marker.Name)) continue;
								any = true;
								ImGui::PushID(("resource_command_" + std::to_string(marker.Id)).c_str());
								const std::string label = std::to_string(marker.Tick) + ": " + marker.Name;
								if (ImGui::Selectable(label.c_str(), GetSequencerTimeline().SelectedCommand == marker.Id))
								{
									GetSequencerTimeline().SelectedCommand = marker.Id;
									setEditorPage(5);
									SetEditorInspectorContext(2);
								}
								if (ImGui::BeginPopupContextItem("resource_command_context"))
								{
									if (ImGui::MenuItem("Open Commands")) { setEditorPage(5); SetEditorInspectorContext(2); }
										if (ImGui::MenuItem("Seek to marker")) Afx_GotoDemoTick(marker.Tick);
										if (ImGui::MenuItem("Delete marker")) g_CommandSystem.RemoveTickMarker(marker.Id);
										ImGui::EndPopup();
								}
								if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", marker.Name.c_str());
								ImGui::PopID();
								++resourceSearchMatches;
							}
							if (!any) TextSecondary(resourceSearch[0] ? "No matching command markers." : "No command markers yet.");
						}
					}
					if (resourceSearch[0] && resourceSearchMatches == 0)
						TextSecondary("No project resources match this search.");
				}
				ImGui::EndChild();

				}
				ImGui::EndChild();
				if (!stackResources)
					ImGui::SameLine();

				if (ImGui::BeginChild("##editor_workspace_pane", ImVec2(0, 0), false))
				{
				if (g_OverlayPaths.editorWorkspaceTab == 0)
				{
					ImGui::TextUnformatted("Paths");
					ImGui::SameLine();
					TextSecondary("%s", resourcePathCountLabel.c_str());
					const float pathRowHeight = ImGui::GetTextLineHeightWithSpacing();
					const float pathListHeight = (std::max)(2.0f * pathRowHeight,
						(std::min)(4.0f * pathRowHeight, ImGui::GetContentRegionAvail().y * 0.24f));
					if (ImGui::BeginChild("##campath_path_manager", ImVec2(0.0f, pathListHeight), true,
						ImGuiWindowFlags_HorizontalScrollbar))
					{
						if (resourcePaths.GetUserPathCount() == 0)
							TextSecondary("No paths yet. Create a path to begin editing.");
						for (size_t i = 0; i < resourcePaths.GetCount(); ++i)
						{
							if (resourcePaths.IsImplicitEmptyPlaceholder(i))
								continue;
							ImGui::PushID(static_cast<int>(i));
							const std::string label = resourcePaths.GetName(i) + (resourcePaths.IsDirty(i) ? " *" : "");
							const float pathItemWidth = (std::max)(ImGui::GetContentRegionAvail().x,
								ImGui::CalcTextSize(label.c_str()).x + 2.0f * editorStyle.FramePadding.x);
							if (ImGui::Selectable(label.c_str(), i == resourcePaths.GetActive(),
								ImGuiSelectableFlags_None, ImVec2(pathItemWidth, 0.0f)))
							{
								const double clientTime = MirvCampathPreview_GetTime() +
									g_Hook_VClient_RenderView.m_CamPath.GetOffset();
								g_CurveKeyDrag = false;
								resourcePaths.Select(i);
								if (MirvCampathPreview_IsActive())
									MirvCampathPreview_SetTime(clientTime -
										g_Hook_VClient_RenderView.m_CamPath.GetOffset());
							}
							bool duplicatePath = false;
							bool removePath = false;
							if (ImGui::BeginPopupContextItem("path_context"))
							{
								if (ImGui::MenuItem("Make active"))
									resourcePaths.Select(i);
								duplicatePath = ImGui::MenuItem("Duplicate");
								removePath = ImGui::MenuItem("Remove");
								ImGui::EndPopup();
							}
							if (ImGui::IsItemHovered())
								ImGui::SetTooltip("%s", label.c_str());
							ImGui::PopID();
							if (duplicatePath)
							{
								resourcePaths.Select(i);
								resourcePaths.NewPath({}, true);
								setEditorPage(0);
								break;
							}
							if (removePath)
							{
								resourcePaths.Remove(i);
								setEditorPage(0);
								break;
							}
						}
					}
					ImGui::EndChild();
					const char *pathActions[] = {"New path", "Duplicate path", "Remove path"};
					const bool pathActionsFit = OverlayButtonRowFits(pathActions, IM_ARRAYSIZE(pathActions));
					if (ImGui::Button("New path"))
					{
						resourcePaths.NewPath();
						setEditorPage(0);
					}
					if (pathActionsFit) ImGui::SameLine();
					ImGui::BeginDisabled(resourcePaths.GetUserPathCount() == 0);
					if (ImGui::Button("Duplicate path"))
					{
						resourcePaths.NewPath({}, true);
						setEditorPage(0);
					}
					if (pathActionsFit) ImGui::SameLine();
					if (ImGui::Button("Remove path"))
					{
						resourcePaths.Remove(resourcePaths.GetActive());
						setEditorPage(0);
					}
					ImGui::EndDisabled();
					ImGui::Separator();
				DrawDocumentControls();
			TextSecondary("Path interpolation, speed and path effects are edited in HLAE Inspector > Path.");
			ImGui::Separator();
			if (BeginSubTabBar("##campath_editor_sections"))
			{
				static bool restoreCampathEditorTab = true;
				auto beginCampathTab = [](const char *label, int tab)
				{
					const bool restore = restoreCampathEditorTab && g_OverlayPaths.campathEditorTab == tab;
					const bool active = ImGui::BeginTabItem(label, nullptr,
						restore ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
					if (active)
					{
						restoreCampathEditorTab = false;
						if (g_OverlayPaths.campathEditorTab != tab)
						{
							g_OverlayPaths.campathEditorTab = tab;
							ImGui::MarkIniSettingsDirty();
							SaveOverlayPreferences();
						}
					}
					return active;
				};
				if (beginCampathTab("Path", 0))
				{

			bool showPath = g_CampathDrawer.Draw_get();
			if (ImGui::Checkbox("Show path", &showPath))
				g_CampathDrawer.Draw_set(showPath);
			bool preview = MirvCampathPreview_IsActive();
			if (ImGui::Checkbox("Preview", &preview))
				MirvCampathPreview_SetActive(preview);
			TextSecondary(MirvCam_SequenceEnabled() ? "Preview: sequence"
								: MirvCam_RigNavigation() && MirvCam_CameraCount()
									? "Preview: cameras (Tab: keys, when available)"
								: g_Hook_VClient_RenderView.m_CamPath.GetSize()
									? "Preview: keys (Tab: cameras, when available)"
									: "Preview: cameras");
			if(ImGui::Button("Manage cameras", ImVec2(-FLT_MIN, 0)))g_FocusCameras=true;
// Info
			size_t cpCount = g_Hook_VClient_RenderView.m_CamPath.GetSize();
			if (cpCount > 0)
			{
				double seconds = g_Hook_VClient_RenderView.m_CamPath.GetDuration();
				int ticks = 0;
				double demoNow = 0.0;
				if (GetCurrentDemoTime(demoNow) && seconds > 0.0)
				{
					int curTick = 0, endTick = 0;
					double curTime = S1_ClientTime();
					double startClient = g_Hook_VClient_RenderView.m_CamPath.GetOffset() +
										 g_Hook_VClient_RenderView.m_CamPath.GetBegin().GetTime();
					double endClient = startClient + seconds;
					if (GetDemoTickFromClientTime(curTime, startClient, curTick) &&
						GetDemoTickFromClientTime(curTime, endClient, endTick))
						ticks = endTick - curTick;
				}
				ImGui::Separator();
				ImGui::Text("Campath: points=%u, length=%d ticks (%.2f s)", (unsigned)cpCount, ticks,
							seconds);
			}

			// Basic controls
			bool campathEnabled = g_Hook_VClient_RenderView.m_CamPath.Enabled_get();
			if (ImGui::Checkbox("Campath enabled", &campathEnabled))
			{
				g_Hook_VClient_RenderView.m_CamPath.Enabled_set(campathEnabled);
			}
			const char *pointActions[] = {"Add point", "Clear", "Goto Start"};
			const bool pointActionsInline = OverlayButtonRowFits(pointActions, IM_ARRAYSIZE(pointActions));
			const ImVec2 pointActionSize = pointActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
			if (ImGui::Button("Add point", pointActionSize))
				PreviewCapture(false);
			if (pointActionsInline) ImGui::SameLine();
			if (ImGui::Button("Clear", pointActionSize))
			{
				g_Hook_VClient_RenderView.m_CamPath.SelectNone();
				g_Hook_VClient_RenderView.m_CamPath.Clear();
			}
			if (pointActionsInline) ImGui::SameLine();
			if (ImGui::Button("Goto Start", pointActionSize))
			{
				if (g_Hook_VClient_RenderView.m_CamPath.GetSize() > 0)
				{
					double firstT = g_Hook_VClient_RenderView.m_CamPath.GetBegin().GetTime();
					double targetClientTime = g_Hook_VClient_RenderView.m_CamPath.GetOffset() + firstT;
					int targetTick = 0;
					if (GetDemoTickFromClientTime(S1_ClientTime(), targetClientTime, targetTick))
						Afx_GotoDemoTick(targetTick);
					else
						advancedfx::Warning("Overlay: Failed to compute demo tick for campath start.\n");
				}
			}

			const char *keyActions[] = {"Replace selected", "Select all keys", "Anchor selection here"};
			const bool keyActionsInline = OverlayButtonRowFits(keyActions, IM_ARRAYSIZE(keyActions));
			const ImVec2 keyActionSize = keyActionsInline ? ImVec2(0, 0) : ImVec2(-FLT_MIN, 0);
			if (ImGui::Button("Replace selected", keyActionSize))
				PreviewCapture(true);
			if (keyActionsInline) ImGui::SameLine();
			if (ImGui::Button("Select all keys", keyActionSize))
				PreviewSelectAll();
			if (keyActionsInline) ImGui::SameLine();
			if (ImGui::Button("Anchor selection here", keyActionSize))
				PreviewAnchor();
			DrawSeekSettings();
TextSecondary("Demo playback preferences are available under Playback Tools.");
					ImGui::EndTabItem();
				}
				if (beginCampathTab("Path display", 1))
				{
float labelHeight = g_CampathDrawer.GetDrawKeyframeIndex();
				if (ImGui::SliderFloat("Key label size", &labelHeight, 0, 100, "%.0f",
									   ImGuiSliderFlags_AlwaysClamp))
					g_CampathDrawer.SetDrawKeyframeIndex(labelHeight);
				bool names = g_CampathDrawer.GetDrawNames(), holds = g_CampathDrawer.GetDrawHolds(),
					 durations = g_CampathDrawer.GetDrawDurations();
				if (ImGui::Checkbox("Path names", &names))
				{
					g_CampathDrawer.SetDrawNames(names);
					ImGui::MarkIniSettingsDirty();
				}
				if (ImGui::Checkbox("Hold labels", &holds))
				{
					g_CampathDrawer.SetDrawHolds(holds);
					ImGui::MarkIniSettingsDirty();
				}
				if (ImGui::Checkbox("Segment durations", &durations))
				{
					g_CampathDrawer.SetDrawDurations(durations);
					ImGui::MarkIniSettingsDirty();
				}
					ImGui::EndTabItem();
				}
				if (beginCampathTab("Camera collision", 2))
				{
auto collision = MirvCameraCollisionGet();
				if (ImGui::Checkbox("Free camera collision", &collision.Free))
					Afx_ExecClientCmd(collision.Free ? "mirv_cam collision free 1" : "mirv_cam collision free 0");
				if (ImGui::Checkbox("Campath collision", &collision.Campath))
					Afx_ExecClientCmd(collision.Campath ? "mirv_cam collision campath 1" : "mirv_cam collision campath 0");
				DrawSharedCollisionOptions();
				if (ImGui::Button("Reset collision history"))
					Afx_ExecClientCmd("mirv_cam collision reset");
				TextSecondary("TF2/TF2C only; solid map/prop geometry; optional player hulls.");
				DrawOverlayHint("All collision switches default off. Collision uses solid map/prop geometry, not visible meshes or particles. The local player can be included independently. Campaths return gradually after blocking; speed 0 removes the cap and half-life 0 removes damping. Campath correction changes framing without editing the path. Start in clear space; deeply embedded cameras may need collision disabled to escape. Clearance is a cube around the camera, not a guarantee against near-plane clipping.");
					ImGui::EndTabItem();
				}
				EndSubTabBar();
			}
				ImGui::Separator();
				TextSecondary("Sequencer, graph and camera tools are available from the Window menu.");
			}
				else if (g_OverlayPaths.editorWorkspaceTab == 1)
					DrawCamerasTab();
				else if (g_OverlayPaths.editorWorkspaceTab == 2)
					DrawCameraModifierLibrary(false);
				else if (g_OverlayPaths.editorWorkspaceTab == 3)
					DrawCameraClipsPanel();
				else if (g_OverlayPaths.editorWorkspaceTab == 4)
				{
					bool mapping = false;
					double demo = 0.0, interval = 0.0;
					GetSequenceResourceClock(mapping, demo, interval);
					DrawSequenceModifierPanel(mapping, demo, interval, false);
				}
				else
					DrawCommandMarkersPanel(int(g_SequencerFrame));
				}
				ImGui::EndChild();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Demo Library"))
		{
			DrawDemoLibraryTab(MakeDemoLibraryOverlayContext());
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Playback Tools"))
		{
			int playbackPlayhead = int(g_SequencerFrame);
			int actualPlayhead = 0;
			if (!SceneCachePreviewActive() && GetCurrentDemoTick(actualPlayhead))
				playbackPlayhead = actualPlayhead;
			if (BeginSubTabBar("##playback_tools_tabs"))
			{
				DrawObserving();
				if (ImGui::BeginTabItem("Demo fixes"))
				{
					DrawDemoFixesPanel();
					ImGui::EndTabItem();
				}
				if (ImGui::BeginTabItem("Scene Cache"))
				{
					DrawSceneCacheMenu(playbackPlayhead);
					ImGui::EndTabItem();
				}
				DrawPlayerRepairEditor(playbackPlayhead);
				EndSubTabBar();
			}
			ImGui::EndTabItem();
		}
		

		// Recording tab (Source 1 specific)
		if (ImGui::BeginTabItem("Capture"))
		{ImGui::TextUnformatted(Recording::IsActive() ? "Recording is active" : "Recording is stopped");
			ImGui::SameLine();
			ImGui::BeginDisabled(Recording::IsActive() || !RecordingResolution::CanStart());
			if (ImGui::Button("Start Recording")) Recording::Toggle();
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!Recording::IsActive());
			if (ImGui::Button("Stop")) Recording::Toggle();
			ImGui::EndDisabled();
			const auto currentProfile = Recording::CurrentProfile();
			static int captureScrollTarget = -1;
			const char *captureNavigationLabels[] = {
				"Go to Output", "Go to Recording", "Go to Passes",
				"Go to Audio", "Go to Profiles", "Go to Diagnostics"
			};
			const bool captureNavigationFits =
				OverlayButtonRowFits(captureNavigationLabels, IM_ARRAYSIZE(captureNavigationLabels));
			for (int section = 0; section < IM_ARRAYSIZE(captureNavigationLabels); ++section)
			{
				if (captureNavigationFits && section)
					ImGui::SameLine();
				if (ImGui::SmallButton(captureNavigationLabels[section]))
					captureScrollTarget = section;
			}
			if (ImGui::BeginChild("##capture_settings_scroll", ImVec2(0.0f, 0.0f), false))
			{
				const bool jumpToOutput = captureScrollTarget == 0;
				if (jumpToOutput)
					ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				if (ImGui::CollapsingHeader("Output", ImGuiTreeNodeFlags_DefaultOpen))
				{
					if (jumpToOutput)
					{
						ImGui::SetScrollHereY(0.0f);
						captureScrollTarget = -1;
					}
// Shared: record path chooser
			static char s_recName[512] = {0};
			static bool recInit = false;
			static ImGui::FileBrowser dirDialog(
				ImGuiFileBrowserFlags_SelectDirectory | ImGuiFileBrowserFlags_CloseOnEsc |
				ImGuiFileBrowserFlags_EditPathString | ImGuiFileBrowserFlags_CreateNewDir);
			static bool dialogInit = false;
			if (!dialogInit)
			{
				dirDialog.SetTitle("Select record folder");
				dialogInit = true;
			}
			if (!recInit)
			{
				const char *rn = AfxStreams_GetRecordNameUtf8();
				if (rn)
					strncpy_s(s_recName, rn, _TRUNCATE);
				recInit = true;
			}

			ImGuiStyle &st = ImGui::GetStyle();
			ImGui::TextUnformatted("Record path");
			ImGui::SameLine(0.0f, st.ItemInnerSpacing.x);
			float avail = ImGui::GetContentRegionAvail().x;
			float btnBrowseW = ImGui::CalcTextSize("Browse...").x + st.FramePadding.x * 2.0f;
			float btnSetW = ImGui::CalcTextSize("Set").x + st.FramePadding.x * 2.0f;
			float gap1 = st.ItemInnerSpacing.x * 2.0f + 8.0f;
			float gap2 = st.ItemInnerSpacing.x;
			float boxW = avail - (btnBrowseW + btnSetW + gap1 + gap2);
			if (boxW < 50.0f)
				boxW = 50.0f;
			ImGui::SetNextItemWidth(boxW);
			ImGui::InputText("##recname", s_recName, sizeof(s_recName));
			ImGui::SameLine(0.0f, gap1);
			if (ImGui::Button("Browse...##recname"))
			{
				if (!g_OverlayPaths.recordBrowseDir.empty())
					dirDialog.SetDirectory(g_OverlayPaths.recordBrowseDir);
				dirDialog.Open();
			}
			ImGui::SameLine(0.0f, gap2);
			if (ImGui::Button("Set##recname"))
			{
				SetRecordingOutputDirectory(s_recName);
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
			}
			dirDialog.Display();
			if (dirDialog.HasSelected())
			{
				const std::string selected = dirDialog.GetSelected().string();
				strncpy_s(s_recName, selected.c_str(), _TRUNCATE);
				SetRecordingOutputDirectory(s_recName);
				g_OverlayPaths.recordBrowseDir = s_recName;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
				dirDialog.ClearSelected();
			}

			if (ImGui::Button("Open recordings folder"))
			{
				std::wstring wPath;
				if (s_recName[0])
				{
					int wlen = MultiByteToWideChar(CP_UTF8, 0, s_recName, -1, nullptr, 0);
					if (wlen > 0)
					{
						wPath.resize((size_t)wlen);
						MultiByteToWideChar(CP_UTF8, 0, s_recName, -1, &wPath[0], wlen);
						wPath.resize((size_t)wlen - 1);
					}
				}
				if (!wPath.empty())
					ShellExecuteW(nullptr, L"open", wPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
			}

			
if (RecordingPanelHeader("Output naming", 4, false))
			{
				ImGui::BeginDisabled(Recording::IsActive());
				bool changed = false;
				auto inputSetting = [&changed](const char *label, std::string &value, std::size_t maxLength = 512) {
					char buffer[513] = {};
					std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
					if (ImGui::InputText(label, buffer, (std::min)(sizeof(buffer), maxLength + 1))) {
						value = buffer;
						changed = true;
					}
				};
				inputSetting("Folder name", g_OverlayPaths.recordFolderTemplate);
				inputSetting("Video file name", g_OverlayPaths.recordVideoFileTemplate);
				if (changed)
				{
					Recording::SetOutputTemplates(g_OverlayPaths.recordFolderTemplate.c_str(),
						g_OverlayPaths.recordVideoFileTemplate.c_str());
					ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
				}
				DrawOverlayHint("Leave Folder name empty to save video files directly in the Record directory. A non-empty folder template creates or reuses that folder for recordings with the same expanded name. Folder tokens: {demo}, {map}, {startTick}, {date}, {time}. Video file tokens (resolved after stop): {index}, {demo}, {map}, {startTick}, {endTick}, {date}, {time}, {stream}. The index starts at 1 and increments within each destination folder. A nonempty {stream} adds an optional suffix such as _World, _reference, _color, or _alpha. Video extensions are retained automatically, so enter a base name without an extension. Image sequences automatically get a dedicated folder named from the video file template; frame filenames remain numbered. Existing files and folders are never overwritten.");
				ImGui::EndDisabled();
			}
					
				}
				const bool jumpToRecording = captureScrollTarget == 1;
				if (jumpToRecording)
					ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				if (ImGui::CollapsingHeader("Recording", ImGuiTreeNodeFlags_DefaultOpen))
				{
					if (jumpToRecording)
					{
						ImGui::SetScrollHereY(0.0f);
						captureScrollTarget = -1;
					}
ImGui::Separator();
			ImGui::SetNextItemWidth(110);
			if (ImGui::InputText("Capture FPS (input)", g_RecordFps, sizeof(g_RecordFps),
				ImGuiInputTextFlags_CharsDecimal))
			{
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
			}
            if(g_SourceSdkVer==SourceSdkVer_TF2 || g_SourceSdkVer==SourceSdkVer_TF2Classified){
                ImGui::SeparatorText("Global demo playback speed");
                bool cinematicTime=MirvTime_Tf2CinematicEnabled();
                ImGui::BeginDisabled(Recording::IsActive());
                if (ImGui::Checkbox("Enable global demo playback speed and pitch",&cinematicTime))
				{
					g_OverlayPaths.recordCinematicTime = cinematicTime;
					g_OverlayPaths.recordCinematicTimeKnown = true;
					Afx_ExecClientCmd(cinematicTime ? "mirv_timescale enable" : "mirv_timescale off");
					ImGui::MarkIniSettingsDirty();
					SaveOverlayPreferences();
				}
                ImGui::EndDisabled();
                DrawOverlayHint("This changes actual demo playback speed and pitch, not capture FPS. Enable it before recording; use mirv_timescale <speed> to change playback speed during a take. Capture FPS and Scene Cache time are independent.");
                TextSecondary("%s",MirvTime_Tf2CinematicStatus());
            }
			const auto keyLabel = g_RecordCapturingHotkey
				? std::string("Press a key... (Esc cancel, Backspace clear)")
				: RecordHotkeyLabel();
			if (ImGui::Button(keyLabel.c_str()))
				g_RecordCapturingHotkey = true;
			ImGui::SameLine();
			TextSecondary("Record hotkey");
			if (g_RecordHotkey && ImGui::SmallButton("Clear bind"))
			{
				g_RecordHotkey = g_RecordHotkeyMods = 0;
				g_RecordCapturingHotkey = false;
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
			}
			if (RecordingPanelHeader("Recording behavior", 1, true))
			{
				bool changed = false;
				changed |= ImGui::Checkbox("Auto-resume demo on start", &g_RecordAutoResume);
				changed |= ImGui::Checkbox("Auto-pause demo on stop", &g_RecordAutoPause);
				changed |= ImGui::Checkbox("Close menu on start", &g_RecordAutoClose);
				changed |= ImGui::Checkbox("Stop recording when opening menu", &g_RecordAutoStopOnOpen);
				if (changed)
				{
					ImGui::MarkIniSettingsDirty();
					SaveOverlayPreferences();
				}
				DrawOverlayHint("Recording uses the screen stream and encoder settings already configured below.");
			}

			if (RecordingPanelHeader("Recording resolution", 2, true))
			{
				const auto state = RecordingResolution::GetState();
				if (state.RenderWidth > 0 && state.RenderHeight > 0)
				{
					ImGui::Text("Native render: %d x %d", state.RenderWidth, state.RenderHeight);
					ImGui::Text("Capture surface: %d x %d", state.CaptureWidth, state.CaptureHeight);
					ImGui::Text("Window preview: %d x %d", state.PreviewWidth, state.PreviewHeight);
					TextSecondary("GPU texture limit: %d x %d", state.MaxWidth, state.MaxHeight);
				}
				else TextSecondary("Waiting for Direct3D surface dimensions.");
				int &preset = g_OverlayPaths.recordResolutionPreset;
				int &width = g_OverlayPaths.recordResolutionWidth;
				int &height = g_OverlayPaths.recordResolutionHeight;
				bool &fit = g_OverlayPaths.recordResolutionFit;
				bool resolutionChanged = false;
				const char *names[] = {"Custom", "Full HD (1920 x 1080)", "QHD (2560 x 1440)",
					"4K UHD (3840 x 2160)", "4K DCI (4096 x 2160)", "5K (5120 x 2880)", "8K (7680 x 4320)"};
				const int sizes[][2] = {{0,0},{1920,1080},{2560,1440},{3840,2160},{4096,2160},{5120,2880},{7680,4320}};
				const bool editable = state.Supported && state.Windowed && !Recording::IsActive() && !state.Pending && !state.Managed;
				ImGui::BeginDisabled(!editable);
				if (ImGui::Combo("Resolution preset", &preset, names, IM_ARRAYSIZE(names)))
				{
					if (preset) { width = sizes[preset][0]; height = sizes[preset][1]; }
					resolutionChanged = true;
				}
				ImGui::SetNextItemWidth(120);
				if (ImGui::InputInt("Width##captureResolution", &width, 0)) { preset = 0; resolutionChanged = true; }
				ImGui::SetNextItemWidth(120);
				if (ImGui::InputInt("Height##captureResolution", &height, 0)) { preset = 0; resolutionChanged = true; }
				if (ImGui::Checkbox("Fit preview to monitor", &fit)) resolutionChanged = true;
				if (resolutionChanged)
				{
					ImGui::MarkIniSettingsDirty();
					SaveOverlayPreferences();
				}
				const bool valid = width >= 640 && height >= 480 && width <= 16384 && height <= 16384 &&
					width <= state.MaxWidth && height <= state.MaxHeight;
				ImGui::BeginDisabled(!valid);
				if (ImGui::Button("Apply resolution"))
				{
					char command[100];
					std::snprintf(command,sizeof(command),"mirv_resolution apply %d %d %d",width,height,int(fit));
					Afx_ExecClientCmd(command);
					g_OverlayPaths.recordResolutionConfigured = true;
					ImGui::MarkIniSettingsDirty();
					SaveOverlayPreferences();
				}
				ImGui::EndDisabled();
				ImGui::EndDisabled();
				ImGui::SameLine();
				ImGui::BeginDisabled(!state.Managed || Recording::IsActive());
				if (ImGui::Button("Restore original resolution"))
				{
					Afx_ExecClientCmd("mirv_resolution restore");
					g_OverlayPaths.recordResolutionConfigured = false;
					ImGui::MarkIniSettingsDirty();
					SaveOverlayPreferences();
				}
				ImGui::EndDisabled();
				ImGui::BeginDisabled(!state.Managed || !state.Windowed || Recording::IsActive());
				if (ImGui::Button("Refit preview")) Afx_ExecClientCmd("mirv_resolution refit");
				ImGui::EndDisabled();
				if (state.Managed)
					TextSecondary("Custom mode active. Use Refit preview to refit it; restore the original resolution before applying another mode.");
				if (state.Fit) TextSecondary("Overlay: %s", state.NativePreview ? "native preview pixels" : "scaled backbuffer (fallback)");
				if (!state.Supported || !state.Windowed)
					TextSecondary("TF2 windowed mode required.");
				if (!valid && state.MaxWidth > 0)
					TextSecondary("Requested size is outside the supported dimension or GPU limit.");
				ImGui::TextWrapped("%s", state.Message.c_str());
				DrawOverlayHint("Preview scaling affects presentation only, not the recorded render target.");
			}

			// Common HUD toggles
			ImGui::Separator();
			if (ImGui::Checkbox("Hide HUD", &g_OverlayPaths.recordHideHud))
			{
				g_OverlayPaths.recordHideHudKnown = true;
				Afx_ExecClientCmd(g_OverlayPaths.recordHideHud ? "cl_drawhud 0" : "cl_drawhud 1");
				ImGui::MarkIniSettingsDirty();
				SaveOverlayPreferences();
			}

			// Other Source 1 games workflow (screen recording)
				ImGui::Separator();
				if (ImGui::SmallButton("Apply pre-load tweaks"))
				{
					Afx_ExecClientCmd("engine_no_focus_sleep 0; snd_mute_losefocus 0");
				}

				
bool gpuCapture=Recording::GpuCaptureEnabled();
                ImGui::BeginDisabled(Recording::IsActive() || Recording::SeparateConfigured());
                if (ImGui::Checkbox("GPU capture (experimental)", &gpuCapture))
                {
                 Recording::SetGpuCaptureEnabled(gpuCapture);
                 g_OverlayPaths.recordGpuCapture = gpuCapture;
                 g_OverlayPaths.recordGpuCaptureKnown = true;
                 ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
                }
                ImGui::EndDisabled();
                ImGui::TextWrapped("Screen color only; unsupported devices/profiles use CPU. See recording log.");

				
					
				}
				const bool jumpToPasses = captureScrollTarget == 2;
				if (jumpToPasses)
					ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				if (ImGui::CollapsingHeader("Passes", 0))
				{
					if (jumpToPasses)
					{
						ImGui::SetScrollHereY(0.0f);
						captureScrollTarget = -1;
					}
// Separate TF2 passes share the existing capture clock and profile registry.
    if (RecordingPanelHeader("Separate recording passes", 3, false)) {
     const bool editable = Recording::SeparatePassSupported() && !Recording::IsActive();
     if (!editable) ImGui::BeginDisabled();
     for (unsigned i = 0; i < unsigned(Tf2RenderPass::Count); ++i) {
      bool enabled = Recording::PassEnabled(i);
      if (ImGui::Checkbox(i==0?"Base / world":Tf2RenderPassName(Tf2RenderPass(i)), &enabled))
      {
       Recording::SetPassEnabled(i, enabled);
       g_OverlayPaths.recordPassPreferencesStored = true;
       g_OverlayPaths.recordSeparatePassesConfigured = true;
       if (enabled) g_OverlayPaths.recordPassMask |= (1u << i);
       else g_OverlayPaths.recordPassMask &= ~(1u << i);
       ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
      }
     }
     bool reference=Recording::FullReference();
     if (ImGui::Checkbox("Record full scene reference", &reference))
     {
      Recording::SetFullReference(reference);
      g_OverlayPaths.recordPassPreferencesStored = true;
      g_OverlayPaths.recordSeparatePassesConfigured = true;
      g_OverlayPaths.recordFullReference = reference;
      ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
     }
     if (ImGui::SmallButton("Reset separate outputs"))
     {
      Recording::ResetSeparateOutputs();
      g_OverlayPaths.recordPassPreferencesStored = true;
      g_OverlayPaths.recordSeparatePassesConfigured = false;
      g_OverlayPaths.recordPassMask = 0;
      g_OverlayPaths.recordFullReference = false;
      ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
     }
     bool alpha = Recording::PassAlpha();
     if (ImGui::Checkbox("Transparent isolated passes", &alpha))
     {
      Recording::SetPassAlpha(alpha);
      g_OverlayPaths.recordPassPreferencesStored = true;
      g_OverlayPaths.recordPassAlpha = alpha;
      ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
     }
     if (alpha)
     {
      TextSecondary("Isolated passes require an alpha-capable recording profile.");
      DrawOverlayHint("Alpha replays isolated draws into a second target while the world renders once. Choose an alpha-capable profile, such as afxFfmpegProresAlpha; other codecs may discard transparency.");
     }
     if (alpha) ImGui::BeginDisabled();
     const unsigned background = Recording::PassBackground() & 0xffffffu;
     const char *backgroundNames[] = {"Green", "Blue", "Black"};
     const unsigned backgroundColors[] = {0x00ff00u, 0x0000ffu, 0x000000u};
     const char *preview = "Custom RGB";
     for (int i = 0; i < 3; ++i) if (background == backgroundColors[i]) preview = backgroundNames[i];
     if (ImGui::BeginCombo("Isolated pass background", preview)) {
      for (int i = 0; i < 3; ++i) if (ImGui::Selectable(backgroundNames[i], background == backgroundColors[i]))
      {
       Recording::SetPassBackground(backgroundColors[i]);
       g_OverlayPaths.recordPassPreferencesStored = true;
       g_OverlayPaths.recordPassBackground = backgroundColors[i];
       ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
      }
      ImGui::EndCombo();
     }
     if (alpha) ImGui::EndDisabled();
     if (!editable) ImGui::EndDisabled();
     TextSecondary("Passes include Base/world, Depth, reference and isolated entity layers.");
     DrawOverlayHint("Base/world contains everything not separated into Players, Viewmodel or HUD. Depth is additional data. The optional full-scene reference preserves the original shot. Outputs share the profile below; isolates use alpha or the chosen chroma background. Refraction and interleaved effects still have compositing limits.");
     if (!Recording::SeparatePassSupported()) TextSecondary("TF2 render-pass hooks are unavailable.");
    }
    // Record screen settings
				bool screenEnabled = Recording::ScreenEnabled();
				ImGui::BeginDisabled(Recording::IsActive());
				if (!Recording::SeparatePassSupported() && ImGui::Checkbox("Record screen enabled", &screenEnabled))
				{
					if (Recording::SetScreenEnabled(screenEnabled))
					{
						g_OverlayPaths.recordScreenEnabled = screenEnabled;
						g_OverlayPaths.recordScreenEnabledKnown = true;
						ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
					}
				}
				ImGui::EndDisabled();
				
					
				}
				const bool jumpToAudio = captureScrollTarget == 3;
				if (jumpToAudio)
					ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				if (ImGui::CollapsingHeader("Audio", 0))
				{
					if (jumpToAudio)
					{
						ImGui::SetScrollHereY(0.0f);
						captureScrollTarget = -1;
					}
bool wavAudio = Recording::WavAudioEnabled();
				ImGui::BeginDisabled(Recording::IsActive());
				if (ImGui::Checkbox("Record separate WAV audio", &wavAudio))
				{
					if (Recording::SetWavAudioEnabled(wavAudio))
					{
						g_OverlayPaths.recordWavAudio = wavAudio;
						g_OverlayPaths.recordWavAudioKnown = true;
						ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
					}
				}
				ImGui::EndDisabled();
				if (wavAudio && Recording::SupportsAudioVideoMerge(currentProfile.c_str()) && Recording::ScreenEnabled())
				{
					bool mergeAudioVideo = g_OverlayPaths.recordMergeAudioVideo;
					ImGui::BeginDisabled(Recording::IsActive());
					if (ImGui::Checkbox("Merge WAV audio into video", &mergeAudioVideo))
					{
						g_OverlayPaths.recordMergeAudioVideo = mergeAudioVideo;
						Recording::SetAudioVideoMerge(mergeAudioVideo);
						ImGui::MarkIniSettingsDirty(); SaveOverlayPreferences();
					}
					ImGui::EndDisabled();
					DrawOverlayHint("The merged file keeps the container selected by the screen recording profile (an explicit FFmpeg -f option takes precedence over its filename extension). HLAE tries lossless FLAC, ALAC, then copying the original WAV audio stream. The video is copied without re-encoding. If the container cannot accept a lossless audio stream, the original video and WAV are kept.");
				}
				
					
				}
				const bool jumpToProfiles = captureScrollTarget == 4;
				if (jumpToProfiles)
					ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				if (ImGui::CollapsingHeader("Profiles", 0))
				{
					if (jumpToProfiles)
					{
						ImGui::SetScrollHereY(0.0f);
						captureScrollTarget = -1;
					}
				if (ImGui::BeginCombo("Record screen profile", currentProfile.c_str()))
				{
					for (const auto &name : Recording::GetProfiles())
						if (ImGui::Selectable(name.c_str(), name == currentProfile))
							Recording::SetProfile(name.c_str());
					ImGui::EndCombo();
				}
				ImGui::TextWrapped("Includes built-in and custom mirv_streams settings. The menu always reads the active profile.");
				DrawRecordingProfileEditor(Recording::CurrentProfile(), g_RecordFps);
					
				}
				const bool jumpToDiagnostics = captureScrollTarget == 5;
				if (jumpToDiagnostics)
					ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				if (ImGui::CollapsingHeader("Diagnostics", 0))
				{
					if (jumpToDiagnostics)
					{
						ImGui::SetScrollHereY(0.0f);
						captureScrollTarget = -1;
					}
					DrawRecordingLog();
					TextSecondary("Encoder timings, warnings and per-stream output diagnostics.");
					
				}
				ImGui::EndChild();
			}
			ImGui::EndTabItem();}

		

		EndMainTabBar();
	}
	}
	ImGui::EndChild();
	}
	DrawClearProjectContentsPopup();
	ImGui::End();

	DrawSettingsWindow();

	// Sequencer window (ImGui Neo Sequencer) – Source1 port of DX11 implementation
	if (g_ShowSequencer)
	{
		std::lock_guard<std::recursive_mutex> sceneLock(g_SceneMutex);
		const ImGuiViewport *sequencerViewport = ImGui::GetMainViewport();
		const ImVec2 sequencerPreferredSize(900.0f, 520.0f);
		const auto sequencerInitial = CalculateOverlayFloatingWindowSizing(
			sequencerViewport->WorkPos, sequencerViewport->WorkSize,
			ImVec2(sequencerViewport->WorkPos.x + 20.0f, sequencerViewport->WorkPos.y + 20.0f), sequencerPreferredSize,
			ImVec2(600.0f, 320.0f), ImVec2(20.0f, 20.0f));
		const ImVec2 sequencerPosition(
			sequencerViewport->WorkPos.x + 20.0f,
			sequencerViewport->WorkPos.y +
				(std::max)(20.0f, sequencerViewport->WorkSize.y - sequencerInitial.InitialSize.y - 40.0f));
		const auto sequencerSizing = CalculateOverlayFloatingWindowSizing(
			sequencerViewport->WorkPos, sequencerViewport->WorkSize, sequencerPosition,
			sequencerPreferredSize, ImVec2(600.0f, 320.0f), ImVec2(20.0f, 20.0f));
		ImGui::SetNextWindowPos(sequencerSizing.Position, ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(sequencerSizing.InitialSize, ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSizeConstraints(sequencerSizing.MinSize, sequencerSizing.MaxSize);
		if (ImGui::Begin("HLAE Sequencer", &g_ShowSequencer,
			ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoFocusOnAppearing))
		{
			auto &s_seqFrame = g_SequencerFrame;
			static ImGui::FrameIndexType s_seqStart = 0;
			static ImGui::FrameIndexType s_seqEnd = 0;
			static bool s_seqInit = false;
			static ImGui::FrameIndexType visibleStart = 0, visibleEnd = 0;

			bool cached = SceneCachePreviewActive();
			if (ImGui::Checkbox("Cached preview", &cached))
			{
				std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
				++g_SceneDrawEpoch;
				g_ScenePreview = cached;
				SceneCacheStopScrub();
				g_SequencerNeedsRefresh = true;
				if (cached && !g_SceneCache.Frames().empty())
					s_seqFrame = int(std::floor(g_SceneCache.Frames().back().DemoTime/SceneTickInterval()));
				ScenePreviewTick(s_seqFrame);
			}
			ImGui::SameLine();
			bool sequencePreview = MirvCam_SequenceEnabled();
			if (ImGui::Checkbox("Enable sequence", &sequencePreview) &&
				!MirvCam_EnableSequence(sequencePreview))
				g_DocumentStatus = "Add clips in the Camera clips tab for this demo first.";
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Use the camera clips to choose the view, including during cached "
								  "scrubbing. This replaces individual camera/path preview.");
			ImGui::SameLine();
			bool previewing = MirvCampathPreview_IsActive();
			if (ImGui::Checkbox("Preview", &previewing))
				MirvCampathPreview_SetActive(previewing);
			ImGui::SameLine();
			if (ImGui::Button("Seek actual demo here")) Afx_GotoDemoTick(s_seqFrame);
			int curDemoTick = 0;
			const bool haveDemoTick = GetCurrentDemoTick(curDemoTick);
			int demoTotalTicks = 0;
			if (g_VEngineClient)
				if (auto *demo = g_VEngineClient->GetDemoInfoEx())
					demoTotalTicks = demo->GetDemoPlaybackTotalTicks();
			ImGui::FrameIndexType prevFrame = s_seqFrame;
			bool fractionalPointerHandled=false;

			// Initial content bounds (max campath tick)
			if (!s_seqInit)
			{
				int contentMaxTick = 0;
				WrpGlobals *gl = g_Hook_VClient_RenderView.GetGlobals();
				double ipt = gl ? gl->interval_per_tick_get() : (1.0 / 64.0);
				double curTime = g_MirvTime.GetTime();
				double demoNow = 0.0;
				bool haveDemoNow = GetCurrentDemoTime(demoNow);
					if (SceneCachePreviewActive())
					{
						curTime = EditingClientTime(curTime);
						demoNow = g_SceneCursor;
						haveDemoNow = !g_SceneCache.Frames().empty();
					}

				auto tick_from_client = [&](double clientTime) -> int {
					int t = 0;
						if (SceneCachePreviewActive() && haveDemoNow)
						{
							double mapped = 0;
							if (CinematicClock(clientTime, true, mapped))
								return (std::max)(0, int(llround(mapped / ipt)));
						}
					if (!GetDemoTickFromClientTime(curTime, clientTime, t))
						t = (int)llround(clientTime / ipt);
					return t < 0 ? 0 : t;
				};
				for (const auto &clip : MirvCam_Clips())
					contentMaxTick = (std::max)(contentMaxTick, tick_from_client(clip.Time + clip.Blend));
    for (const auto &m : MirvCam_SequenceModifiers())
     contentMaxTick = (std::max)(contentMaxTick, tick_from_client(m.End));
				for (CamPathIterator it = g_Hook_VClient_RenderView.m_CamPath.GetBegin();
					 it != g_Hook_VClient_RenderView.m_CamPath.GetEnd(); ++it)
				{
					double tRel = it.GetTime();
					double clientTarget = g_Hook_VClient_RenderView.m_CamPath.GetOffset() + tRel;
					int tick = 0;
					if (haveDemoNow)
					{
						double demoTarget = clientTarget - (curTime - demoNow);
						tick = (int)llround(demoTarget / ipt);
					}
					else
					{
						tick = tick_from_client(clientTarget);
					}
					if (tick > contentMaxTick)
						contentMaxTick = tick;
				}
				s_seqStart = 0;
				s_seqEnd = (ImGui::FrameIndexType)(contentMaxTick > 0 ? contentMaxTick : 1);
				s_seqInit = true;
			}

			// The view can zoom/pan independently of the immutable demo bounds.
			static int s_lastDemoTotal = -1;
			static bool s_fitTimeline = false;
			if (demoTotalTicks != s_lastDemoTotal)
			{
				s_fitTimeline = true;
				s_lastDemoTotal = demoTotalTicks;
			}
			s_seqStart = 0;
			s_seqEnd = demoTotalTicks > 0 ? demoTotalTicks
										 : (std::max)(s_seqEnd, (std::max)(1, curDemoTick));

			DrawWorkRangeControls(s_seqFrame, s_seqEnd);
			const auto clipsForView = MirvCam_Clips();
   const auto modifiersForView = MirvCam_SequenceModifiers();
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
				ImVec2(ImGui::GetStyle().FramePadding.x, (std::max)(1.0f, ImGui::GetStyle().FramePadding.y * 0.72f)));
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.17f, 0.20f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(g_OverlayAppearance.Accent.x, g_OverlayAppearance.Accent.y,
				g_OverlayAppearance.Accent.z, 0.28f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(g_OverlayAppearance.Accent.x, g_OverlayAppearance.Accent.y,
				g_OverlayAppearance.Accent.z, 0.40f));
			ImGui::BeginGroup();
			if (ImGui::SmallButton("Resources"))
			{
				g_FocusResourcesEditor = true;
				ImGui::SetWindowFocus("HLAE Studio");
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Tracks"))
				ImGui::OpenPopup("sequencer_tracks");
			if (ImGui::BeginPopup("sequencer_tracks"))
			{
				const char *names[] = {"Paths",	   "Playback / cuts", "Camera sources", "Scene Cache",
									   "Commands", "Demo events",	  "Player repair"};
				const char *modes[] = {"Auto (hide empty)", "Hidden", "Shown"};
				for (int i = 0; i < 7; ++i)
				{
					int mode = g_SequencerTracks[i] + 1;
					if (ImGui::Combo(names[i], &mode, modes, 3))
					{
						g_SequencerTracks[i] = mode - 1;
						ImGui::MarkIniSettingsDirty();
					}
				}
				if (ImGui::Button("Show all"))
				{
					for (int &track : g_SequencerTracks)
						track = 1;
					g_SequencerPathMode = 2;
					ImGui::MarkIniSettingsDirty();
				}
				ImGui::SameLine();
				if (ImGui::Button("Reset tracks"))
				{
					for (int &track : g_SequencerTracks)
						track = -1;
					g_SequencerTracks[5] = -1;
					g_SequencerPathMode = 0;
					ImGui::MarkIniSettingsDirty();
				}
				ImGui::EndPopup();
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Add camera clip"))
				ImGui::OpenPopup("add_camera_clip_source");
			if (ImGui::BeginPopup("add_camera_clip_source"))
			{
				double currentDemo = 0.0;
				bool haveMapping = GetCurrentDemoTime(currentDemo);
				const auto sceneSnapshot = GetSceneCacheTimelineSnapshot();
				if (sceneSnapshot.Preview)
				{
					currentDemo = sceneSnapshot.Cursor;
					haveMapping = sceneSnapshot.HasFrames;
				}
				const double interval = SceneTickInterval();
				haveMapping = haveMapping && std::isfinite(interval) && interval > 0.0;
				double playheadDemo = double(s_seqFrame) * interval;
				if (sceneSnapshot.Preview)
					playheadDemo = sceneSnapshot.Cursor;
				else if (MirvCam_SequencePreviewActive())
				{
					double mapped = 0.0;
					if (CinematicClock(MirvCam_SequencePreviewTime(), true, mapped, SceneCachePreviewActive()))
						playheadDemo = mapped;
					else
						haveMapping = false;
				}
				else if (MirvCampathPreview_IsActive())
				{
					double mapped = 0.0;
					if (CinematicClock(MirvCampathPreview_GetTime() +
						g_Hook_VClient_RenderView.m_CamPath.GetOffset(), true, mapped, SceneCachePreviewActive()))
						playheadDemo = mapped;
					else
						haveMapping = false;
				}
				if (!haveMapping)
					TextSecondary("A demo or cached-scene clock is required to create a camera clip.");
				else
					TextSecondary("Choose the exact source for a new clip at the current Sequencer playhead.");
				auto createClip = [&](bool campath, std::uint64_t target, const std::string &sourceName)
				{
					if (!haveMapping || !std::isfinite(playheadDemo) || playheadDemo < 0.0 ||
						playheadDemo / interval > double(INT_MAX))
					{
						g_DocumentStatus = "The Sequencer playhead cannot be mapped to a valid demo tick.";
						return;
					}
					double startDemo = playheadDemo;
					const auto &grid = advancedfx::TimelineTimebase();
					if (grid.Mode == 2 && grid.Snap && !ImGui::GetIO().KeyShift)
						startDemo = grid.SnapTime(startDemo);
					if (!std::isfinite(startDemo) || startDemo < 0.0 ||
						startDemo / interval > double(INT_MAX))
					{
						g_DocumentStatus = "The snapped camera-clip start is outside the supported demo range.";
						return;
					}
					advancedfx::CameraClip clip;
					clip.Campath = campath;
					clip.Target = target;
					// Match the editor default used by the existing camera-clip creation flow.
					clip.FreezeOutgoing = true;
					if (!CinematicClock(startDemo, false, clip.Time, sceneSnapshot.Preview) ||
						!MirvCam_EditClip(clip))
					{
						g_DocumentStatus = "Could not create a camera clip from " + sourceName +
							". Check the demo session and neighboring clip transitions.";
						return;
					}
					g_SelectedCameraClip = clip.Id;
					g_SelectedSequenceModifier = ~std::uint64_t(0);
					g_FocusCameraClipsResources = true;
					g_SequencerTracks[2] = 1;
					g_SequencerSourcesOpen = true;
					g_SequencerSequenceOpen = true;
					g_SequencerNeedsRefresh = true;
					SetEditorInspectorContext(3);
					g_DocumentStatus = "Camera clip created from " + sourceName + " at the Sequencer playhead.";
					ImGui::CloseCurrentPopup();
				};
				auto &campaths = g_Hook_VClient_RenderView.m_CamPaths;
				const auto cameras = MirvCam_Cameras(false);
				if (!haveMapping)
					ImGui::BeginDisabled();
				if (ImGui::BeginMenu("Campaths"))
				{
					bool foundPath = false;
					for (size_t i = 0; i < campaths.GetCount(); ++i)
					{
						if (!campaths.GetPath(i))
							continue;
						foundPath = true;
						std::string name = campaths.GetName(i);
						if (name.empty())
							name = "Campath " + std::to_string(i + 1);
						ImGui::PushID(("new_clip_campath_" + std::to_string(campaths.GetId(i))).c_str());
						if (ImGui::MenuItem(name.c_str()))
							createClip(true, campaths.GetId(i), name);
						ImGui::PopID();
					}
					if (!foundPath)
						TextSecondary("No campaths are available.");
					ImGui::EndMenu();
				}
				if (ImGui::BeginMenu("Cameras"))
				{
					if (cameras.empty())
						TextSecondary("No cameras are available.");
					for (const auto &camera : cameras)
					{
						const std::string name = camera.Name.empty()
							? "Camera " + std::to_string(camera.Id) : camera.Name;
						ImGui::PushID(("new_clip_camera_" + std::to_string(camera.Id)).c_str());
						if (ImGui::MenuItem(name.c_str()))
							createClip(false, camera.Id, name);
						ImGui::PopID();
					}
					ImGui::EndMenu();
				}
				if (!haveMapping)
					ImGui::EndDisabled();
				ImGui::EndPopup();
			}
			ImGui::SameLine();
			ImGui::SetNextItemWidth(125);
			const char *pathModes[] = {"Active path", "Selected paths", "All paths"};
			if (ImGui::Combo("##sequencer_path_mode", &g_SequencerPathMode, pathModes, 3))
				ImGui::MarkIniSettingsDirty();
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Selected paths includes the active path and paths with selected keys.");
			static int frameRequest = 0;
			ImGui::SameLine();
			if (ImGui::SmallButton("Frame selection"))
				frameRequest = 1;
			ImGui::SameLine();
			if (ImGui::SmallButton("Frame authored"))
				frameRequest = 2;
			ImGui::SameLine();
			if (ImGui::SmallButton("Zoom -"))
			{
				const int span = (std::max)(1, int(visibleEnd > visibleStart ? visibleEnd - visibleStart : s_seqEnd - s_seqStart));
				const int newSpan = (std::max)(32, int(span * 1.35f));
				const int center = (std::max)(0, int(s_seqFrame));
				ImGui::SetNextNeoSequencerView((std::max)(0, center - newSpan / 2), center + newSpan / 2);
				s_fitTimeline = false;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Zoom +"))
			{
				const int span = (std::max)(1, int(visibleEnd > visibleStart ? visibleEnd - visibleStart : s_seqEnd - s_seqStart));
				const int newSpan = (std::max)(16, int(span * 0.74f));
				const int center = (std::max)(0, int(s_seqFrame));
				ImGui::SetNextNeoSequencerView((std::max)(0, center - newSpan / 2), center + newSpan / 2);
				s_fitTimeline = false;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Fit demo")) s_fitTimeline = true;
			auto &pathsForView = g_Hook_VClient_RenderView.m_CamPaths;
			bool haveAuthoredPaths = false;
			int pathRows = 0;
			for (size_t i = 0; i < pathsForView.GetCount(); ++i)
			{
				haveAuthoredPaths |= pathsForView.GetPath(i)->GetSize() != 0;
				if (SequencerPathVisible(i))
					++pathRows;
			}
			if (frameRequest)
			{
				int first = INT_MAX, last = 0;
				auto include = [&](double client)
				{
					int tick;
					double demoNowForFrame;
					if (CinematicClock(client, true, demoNowForFrame, false))
						tick = int(std::llround(demoNowForFrame / SceneTickInterval()));
					else if (!GetDemoTickFromClientTime(g_MirvTime.GetTime(), client, tick))
						tick = int(std::llround(client / SceneTickInterval()));
					first = (std::min)(first, tick);
					last = (std::max)(last, tick);
				};
				for (size_t i = 0; i < pathsForView.GetCount(); ++i)
					for (auto key = pathsForView.GetPath(i)->GetBegin();
						 key != pathsForView.GetPath(i)->GetEnd(); ++key)
						if (frameRequest == 2 || key.GetValue().Selected)
						{
							include(key.GetTime() + pathsForView.GetPath(i)->GetOffset());
							include(key.GetTime() + key.GetValue().HoldDuration +
									pathsForView.GetPath(i)->GetOffset());
						}
				for (const auto &clip : clipsForView)
					if (frameRequest == 2 || clip.Id == g_SelectedCameraClip)
					{
						include(clip.Time);
						include(clip.Time + clip.Blend);
						for (const auto &m : clip.Modifiers)
						{
							include(clip.Time + m.Begin);
							include(clip.Time + m.End);
						}
					}
    for (const auto &m : modifiersForView)
     if (frameRequest == 2 || m.Id == g_SelectedSequenceModifier) {include(m.Begin); include(m.End);}
				if (first != INT_MAX)
				{
					const int padding = (std::max)(10, (last - first) / 20);
					ImGui::SetNextNeoSequencerView((std::max)(0, first - padding),
												   (std::min)(INT_MAX - padding, last) + padding);
					s_fitTimeline = false;
				}
				frameRequest = 0;
			}
            auto &timebase = advancedfx::TimelineTimebase();
			ImGui::SameLine();
			ImGui::BeginDisabled(timebase.Mode != 2);
			if (ImGui::Checkbox("Snap", &timebase.Snap))
				ImGui::MarkIniSettingsDirty();
			ImGui::EndDisabled();
			if (timebase.Mode != 2 && ImGui::IsItemHovered())
				ImGui::SetTooltip("Musical snapping is available when the ruler uses Bars & beats.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Ruler")) ImGui::OpenPopup("sequencer_timebase");
            if (ImGui::BeginPopup("sequencer_timebase")) {
                auto draft = timebase;
                const char *modes[] = {"Demo ticks", "Seconds", "Bars & beats"};
                ImGui::Combo("Timeline ruler", &draft.Mode, modes, 3);
                if (draft.Mode == 2) {
                    ImGui::InputDouble("Tempo (BPM)", &draft.BPM, 0, 0, "%.3f");
                    ImGui::InputInt("Beats per bar", &draft.Numerator);
                    const int den[] = {1,2,4,8,16}; const char *denNames[] = {"1","2","4","8","16"};
                    int denIndex=0; for(int i=0;i<5;++i) if(den[i]==draft.Denominator) denIndex=i;
                    if(ImGui::Combo("Beat note denominator",&denIndex,denNames,5))draft.Denominator=den[denIndex];
                    const int divisions[]={1,2,4,8,16,32}; const char *names[]={"Whole","Half","Quarter","Eighth","Sixteenth","Thirty-second"};
                    int division=0;for(int i=0;i<6;++i)if(divisions[i]==draft.Division)division=i;
                    if(ImGui::Combo("Snap subdivision",&division,names,6))draft.Division=divisions[division];
                    bool triplet=draft.Tuplet==3;if(ImGui::Checkbox("Triplets",&triplet))draft.Tuplet=triplet?3:1;
                    ImGui::Checkbox("Musical snapping (Shift bypasses)",&draft.Snap);
                    ImGui::InputDouble("Downbeat demo time (s)",&draft.Origin,0,0,"%.6f");
                    if(ImGui::Button("Set bar 1 at playhead")) {
                        double demoTime = double(s_seqFrame)*SceneTickInterval();
                        if(SceneCachePreviewActive()) demoTime=g_SceneCursor;
                        else if(MirvCam_SequencePreviewActive()) CinematicClock(MirvCam_SequencePreviewTime(),true,demoTime,false);
                        else if(MirvCampathPreview_IsActive()) CinematicClock(MirvCampathPreview_GetTime()+g_Hook_VClient_RenderView.m_CamPath.GetOffset(),true,demoTime,false);
                        draft.Origin=(std::max)(0.,demoTime);draft.OffsetMs=0;
                    }
                    ImGui::InputDouble("Downbeat offset (ms)",&draft.OffsetMs,0,0,"%.3f");
                    DrawOverlayHint("BPM counts quarter notes. Grid density adapts to zoom; snapping does not.");
                }
                if(draft.Valid())timebase=draft;
                else TextSecondary("Invalid tempo, meter or offset; last valid settings retained.");
                ImGui::EndPopup();
            }
            ImGui::EndGroup();
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar();
            ImGui::Separator();
			// Layout sizes similar to DX11
			ImGuiStyle &st = ImGui::GetStyle();
			float availY = ImGui::GetContentRegionAvail().y;
			float btnRowH = ImGui::GetFrameHeight();
			ImGuiNeoSequencerStyle &neo = ImGui::GetNeoSequencerStyle();
			neo.TrackSeparators = neo.GroupBorders = neo.TreeGuides = true;
			neo.Ruler = timebase;
			neo.RulerTickInterval = SceneTickInterval();
			neo.DepthItemSpacing = 18;
			neo.ItemSpacing = ImVec2(5.0f, 1.0f);
			neo.TopBarSpacing = 4.0f;
			neo.TimelineBorderSize = 1.0f;
			neo.CurrentFrameLineWidth = 1.5f;
			const ImVec4 accent = g_OverlayAppearance.Accent;
			neo.Colors[ImGuiNeoSequencerCol_Bg] = ImVec4(0.075f, 0.081f, 0.093f, 1.0f);
			neo.Colors[ImGuiNeoSequencerCol_TopBarBg] = ImVec4(0.12f, 0.13f, 0.15f, 1.0f);
			neo.Colors[ImGuiNeoSequencerCol_SelectedTimeline] = ImVec4(accent.x, accent.y, accent.z, 0.18f);
			neo.Colors[ImGuiNeoSequencerCol_TimelineBorder] = ImVec4(0.28f, 0.30f, 0.34f, 0.65f);
			neo.Colors[ImGuiNeoSequencerCol_TimelinesBg] = ImVec4(0.10f, 0.11f, 0.13f, 1.0f);
			neo.Colors[ImGuiNeoSequencerCol_FramePointer] = accent;
			neo.Colors[ImGuiNeoSequencerCol_FramePointerHovered] = accent;
			neo.Colors[ImGuiNeoSequencerCol_FramePointerPressed] = ImVec4(0.90f, 0.91f, 0.93f, 1.0f);
			neo.Colors[ImGuiNeoSequencerCol_FramePointerLine] = ImVec4(accent.x, accent.y, accent.z, 0.88f);
			neo.Colors[ImGuiNeoSequencerCol_Keyframe] = ImVec4(0.73f, 0.75f, 0.79f, 1.0f);
			neo.Colors[ImGuiNeoSequencerCol_KeyframeHovered] = ImVec4(0.88f, 0.90f, 0.93f, 1.0f);
			neo.Colors[ImGuiNeoSequencerCol_KeyframePressed] = accent;
			neo.Colors[ImGuiNeoSequencerCol_KeyframeSelected] = accent;
			neo.Colors[ImGuiNeoSequencerCol_ZoomBarBg] = ImVec4(0.08f, 0.09f, 0.11f, 1.0f);
			neo.Colors[ImGuiNeoSequencerCol_ZoomBarSlider] = ImVec4(accent.x, accent.y, accent.z, 0.34f);
			neo.Colors[ImGuiNeoSequencerCol_ZoomBarSliderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.55f);
			neo.Colors[ImGuiNeoSequencerCol_ZoomBarSliderEnds] = ImVec4(accent.x, accent.y, accent.z, 0.75f);
			neo.Colors[ImGuiNeoSequencerCol_ZoomBarSliderEndsHovered] = accent;
			neo.Colors[ImGuiNeoSequencerCol_SelectionBorder] = accent;
			neo.Colors[ImGuiNeoSequencerCol_Selection] = ImVec4(accent.x, accent.y, accent.z, 0.16f);
			float topBarH = neo.TopBarHeight > 0.0f
								? neo.TopBarHeight
								: (ImGui::CalcTextSize("100").y + st.FramePadding.y * 2.0f);
			float zoomH = ImGui::GetFontSize() * neo.ZoomHeightScale + st.FramePadding.y * 2.0f;
			float rowLabelH =
				ImGui::CalcTextSize("Campath").y + st.FramePadding.y * 2.0f + neo.ItemSpacing.y * 2.0f;
			int modifierRows = 0;
			for (const auto &clip : clipsForView)
				if (g_SequencerSourcesOpen && clip.Id == g_SelectedCameraClip &&
					SequencerTrackVisible(2, true))
					modifierRows = int(clip.Modifiers.size());
   int adjustmentRows = 0;
   if (SequencerTrackVisible(2, !clipsForView.empty() || !modifiersForView.empty()))
    for (int track = 0; track < advancedfx::SequenceModifierClip::MaxTracks; ++track)
     if (std::any_of(modifiersForView.begin(), modifiersForView.end(), [&](const auto &m){return m.Track == track;})) ++adjustmentRows;
   if (g_AdjustmentDuplicateDrag && adjustmentRows > 0 && adjustmentRows < advancedfx::SequenceModifierClip::MaxTracks) ++adjustmentRows;
            const bool showEventsTrack = SequencerTrackVisible(5,
                !GetSequencerTimeline().Index.Events.empty());
			const bool showCommandTrack = SequencerTrackVisible(4,
				!g_CommandSystem.GetTickMarkers().empty());
			const bool showSequenceGroup =
				SequencerTrackVisible(2, !clipsForView.empty() || !modifiersForView.empty()) ||
				showCommandTrack;
			const float sequenceRows = showSequenceGroup
				? 1.0f + (g_SequencerSequenceOpen
					? float(adjustmentRows + modifierRows + int(!clipsForView.empty()) + int(showCommandTrack))
					: 0.0f)
				: 0.0f;
			const float rows =
				float(1 + sequenceRows + (pathRows > 1 ? 1 + (g_SequencerPathsOpen ? pathRows : 0) : pathRows) +
					  int(SequencerTrackVisible(1, haveAuthoredPaths)) +
					  int(SequencerTrackVisible(3, !g_SceneCache.Frames().empty())) +
					  int(SequencerTrackVisible(4, !g_CommandSystem.GetTickMarkers().empty())) +
					  int(showEventsTrack) +
					  int(SequencerTrackVisible(6, SequencerRepairPopulated())));
			float desiredSeqH = topBarH + neo.TopBarSpacing + zoomH + rowLabelH * (std::min)(rows, 6.0f);
			float minSeqH = ImMax(60.0f, topBarH + neo.TopBarSpacing + zoomH + rowLabelH);
			float maxSeqHAvail = ImMax(minSeqH, ImMax(55.0f, availY - btnRowH));
			float seqH = ImClamp(desiredSeqH, minSeqH, maxSeqHAvail);

			ImGui::BeginChild("seq_child", ImVec2(0.0f, seqH), false);
			{
				const ImVec2 seqSize(ImVec2(ImGui::GetContentRegionAvail().x,
											topBarH + neo.TopBarSpacing + zoomH + rowLabelH * rows));
				const ImGuiNeoSequencerFlags seqFlags =
					ImGuiNeoSequencerFlags_AlwaysShowHeader | ImGuiNeoSequencerFlags_EnableSelection |
					(g_LockKeyTimes ? 0 : ImGuiNeoSequencerFlags_Selection_EnableDragging);
				if (s_fitTimeline)
				{
					ImGui::SetNextNeoSequencerFit();
					s_fitTimeline = false;
				}
				if (ImGui::BeginNeoSequencer("##demo_seq", &s_seqFrame, &s_seqStart, &s_seqEnd, seqSize,
											 seqFlags))
				{
					bool keyframeContextOpened = false;
					ImGui::GetNeoSequencerView(&visibleStart, &visibleEnd);
                    GetSequencerTimeline().MarkerContext = false;
                    DrawSequencerBookmarkRuler(MakeDemoLibraryOverlayContext(), visibleStart, visibleEnd);
                    DrawWorkRangeTrack(s_seqEnd);
                    if (showEventsTrack)
                        DrawSequencerDemoEventsTrack(visibleStart, visibleEnd);
					if (MirvCam_SequencePreviewActive() && !SceneCachePreviewActive())
					{
						double tick, client;
						if (ImGui::GetNeoSequencerPlayheadDrag(&tick) &&
							CinematicClock(tick * SceneTickInterval(), false, client, false))
						{
							MirvCam_SetSequencePreviewTime(client);
							fractionalPointerHandled = true;
						}
						double demo;
						if (CinematicClock(MirvCam_SequencePreviewTime(), true, demo, false))
							ImGui::SetNeoSequencerPlayhead(demo / SceneTickInterval(), s_seqFrame);
					}
					if (SceneCachePreviewActive())
					{
						double tick;
						if (ImGui::GetNeoSequencerPlayheadDrag(&tick))
						{
							SceneCacheStopScrub();
							ScenePreviewTime(tick * SceneTickInterval());
							fractionalPointerHandled = true;
						}
						ImGui::SetNeoSequencerPlayhead(g_SceneCursor / SceneTickInterval(), s_seqFrame);
					}
					if (g_CancelGesture)
						ImGui::NeoCancelSelection();
					auto &document = g_Hook_VClient_RenderView.m_CamPaths;
					size_t choosePath = document.GetCount();
					// Cache (ticks <-> times <-> values)
					struct KfCache
					{
						bool valid = false;
						std::vector<int32_t> ticks, originalTicks;
						std::vector<double> times;
						std::vector<CamPathValue> values;
					};
					static KfCache s_cache;
					static bool s_wasDragging = false;

					WrpGlobals *gl = g_Hook_VClient_RenderView.GetGlobals();
					double ipt = gl ? gl->interval_per_tick_get() : (1.0 / 64.0);
					double curTime = g_MirvTime.GetTime();
					double demoNow = 0.0;
					bool haveDemoNow = GetCurrentDemoTime(demoNow);
					if (SceneCachePreviewActive())
					{
						curTime = EditingClientTime(curTime);
						demoNow = g_SceneCursor;
						haveDemoNow = !g_SceneCache.Frames().empty();
					}

					auto tick_from_client = [&](double clientTime) -> int {
						int t = 0;
						if (SceneCachePreviewActive() && haveDemoNow)
						{
							double mapped = 0;
							if (CinematicClock(clientTime, true, mapped))
								return (std::max)(0, int(llround(mapped / ipt)));
						}
						if (!GetDemoTickFromClientTime(curTime, clientTime, t))
							t = (int)llround(clientTime / ipt);
						return t < 0 ? 0 : t;
					};

					auto rebuild_cache = [&]() {
						s_cache.valid = true;
						s_cache.ticks.clear();
						s_cache.times.clear();
						s_cache.values.clear();
						s_cache.ticks.reserve(g_Hook_VClient_RenderView.m_CamPath.GetSize());
						s_cache.times.reserve(g_Hook_VClient_RenderView.m_CamPath.GetSize());
						s_cache.values.reserve(g_Hook_VClient_RenderView.m_CamPath.GetSize());
						for (CamPathIterator it = g_Hook_VClient_RenderView.m_CamPath.GetBegin();
							 it != g_Hook_VClient_RenderView.m_CamPath.GetEnd(); ++it)
						{
							double tRel = it.GetTime();
							s_cache.times.push_back(tRel);
							s_cache.values.push_back(it.GetValue());
							double clientTarget = g_Hook_VClient_RenderView.m_CamPath.GetOffset() + tRel;
							int tick = haveDemoNow ? (int)llround((clientTarget - (curTime - demoNow)) / ipt)
												   : tick_from_client(clientTarget);
							if (tick < 0)
								tick = 0;
							s_cache.ticks.push_back(tick);
						}
						s_cache.originalTicks = s_cache.ticks;
					};

					bool syncSelection =
						g_SequencerNeedsRefresh || !s_cache.valid ||
						s_cache.ticks.size() != g_Hook_VClient_RenderView.m_CamPath.GetSize();
					if (s_cache.ticks.size() != g_Hook_VClient_RenderView.m_CamPath.GetSize())
						ImGui::NeoCancelSelection();
					syncSelection =
						syncSelection && !ImGui::NeoIsSelecting() && !ImGui::NeoIsDraggingSelection();
					if (syncSelection)
						ImGui::NeoClearKeyframeSelection();
					if (g_SequencerNeedsRefresh)
					{
						rebuild_cache();
						g_SequencerNeedsRefresh = false;
						s_cache.valid = true;
						g_CurveCache.valid = false;
						s_wasDragging = ImGui::NeoIsDraggingSelection();
					}
					if (!ImGui::NeoIsDraggingSelection())
					{
						if (!s_cache.valid ||
							s_cache.ticks.size() != g_Hook_VClient_RenderView.m_CamPath.GetSize())
							rebuild_cache();
					}

					const bool pathsWereOpen = g_SequencerPathsOpen;
					const bool pathsOpen =
						pathRows <= 1 || ImGui::BeginNeoGroup("Paths", &g_SequencerPathsOpen);
					if (pathsWereOpen != g_SequencerPathsOpen)
						ImGui::MarkIniSettingsDirty();
					bool open = true;
					ImGui::PushID((int)document.GetId(document.GetActive()));
					std::string editingLabel = document.GetName(document.GetActive()) + " (editing)";
					if (pathsOpen && SequencerPathVisible(document.GetActive()) &&
						ImGui::BeginNeoTimelineEx(editingLabel.c_str(), &open, ImGuiNeoTimelineFlags_None))
					{
						for (size_t i = 0; i < s_cache.values.size(); ++i)
							if (s_cache.values[i].HoldDuration > 0)
							{
								int release =
									tick_from_client(s_cache.times[i] + s_cache.values[i].HoldDuration +
													 g_Hook_VClient_RenderView.m_CamPath.GetOffset());
								ImGui::NeoTimelineSpan(s_cache.ticks[i], release, IM_COL32(220, 150, 50, 90),
													   "Hold");
								ImGui::NeoTimelineSpan(release, release, IM_COL32(255, 190, 70, 255),
													   "Hold release");
							}
						int rightClickedIndex = -1;
						static CampathCtx s_ctxMenuPending;
						static unsigned long long contextRevision = 0;
						static std::vector<int> s_lastUiSelection;
						static std::uint64_t s_selectionAnchorPath = 0;
						static double s_selectionAnchorTime = 0.0;
						std::vector<int> curUiSelection;
						curUiSelection.reserve(s_cache.ticks.size());
						int clickedKeyframeIndex = -1;

						for (int i = 0; i < (int)s_cache.ticks.size(); ++i)
						{
							if (syncSelection)
								ImGui::NeoSetKeyframeSelected(&s_cache.ticks[i], s_cache.values[i].Selected);
							ImGui::NeoKeyframe(&s_cache.ticks[i]);
							if (ImGui::IsNeoKeyframeHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
								clickedKeyframeIndex = i;
							if (ImGui::NeoIsKeyframeSelected(&s_cache.ticks[i]))
								curUiSelection.push_back(i);
							if (ImGui::IsNeoKeyframeRightClicked())
								rightClickedIndex = i;
						}

						if (clickedKeyframeIndex >= 0)
						{
							const std::uint64_t anchorPath = document.GetId(document.GetActive());
							if (ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl)
							{
								int anchorIndex = -1;
								if (s_selectionAnchorPath == anchorPath)
									for (int i = 0; i < (int)s_cache.times.size(); ++i)
										if (s_cache.times[i] == s_selectionAnchorTime)
										{
											anchorIndex = i;
											break;
										}
								if (anchorIndex < 0)
								{
									anchorIndex = clickedKeyframeIndex;
									s_selectionAnchorPath = anchorPath;
									s_selectionAnchorTime = s_cache.times[(size_t)clickedKeyframeIndex];
								}
								ImGui::NeoClearKeyframeSelection();
								const int first = (std::min)(anchorIndex, clickedKeyframeIndex);
								const int last = (std::max)(anchorIndex, clickedKeyframeIndex);
								for (int i = first; i <= last; ++i)
									ImGui::NeoSetKeyframeSelected(&s_cache.ticks[i], true);
								curUiSelection.clear();
								for (int i = first; i <= last; ++i)
									curUiSelection.push_back(i);
							}
							else if (!ImGui::GetIO().KeyCtrl)
							{
								s_selectionAnchorPath = anchorPath;
								s_selectionAnchorTime = s_cache.times[(size_t)clickedKeyframeIndex];
							}
							else
							{
								curUiSelection.clear();
								for (int i = 0; i < (int)s_cache.ticks.size(); ++i)
									if (ImGui::NeoIsKeyframeSelected(&s_cache.ticks[i]))
										curUiSelection.push_back(i);
							}
						}

						// Sync UI selection -> engine
						if (!ImGui::NeoIsSelecting() && !ImGui::NeoIsDraggingSelection())
						{
							auto normalized = [](std::vector<int> &v) {
								std::sort(v.begin(), v.end());
								v.erase(std::unique(v.begin(), v.end()), v.end());
							};
							normalized(curUiSelection);
							std::vector<int> last = s_lastUiSelection;
							normalized(last);
							if (last != curUiSelection)
							{
								if (!syncSelection)
									SetKeySelection(curUiSelection);
								s_lastUiSelection = curUiSelection;
							}
							g_CurveSelection = curUiSelection;
						}

						// Context menu on keyframe
						if (rightClickedIndex >= 0)
						{
							// The marker owns this click; the later background seek
							// menu must not replace its popup at the same ImGui level.
							keyframeContextOpened = true;
							contextRevision = g_Hook_VClient_RenderView.m_CamPath.GetGeometryRevision();
							s_ctxMenuPending.active = true;
							s_ctxMenuPending.time = s_cache.times[(size_t)rightClickedIndex];
							s_ctxMenuPending.value = s_cache.values[(size_t)rightClickedIndex];
							ImGui::OpenPopup("campath_kf_ctx");
							ImGui::SetNextWindowPos(ImGui::GetMousePos());
							ImGui::SetNextWindowSizeConstraints(ImVec2(120, 0), ImVec2(300, FLT_MAX));
						}
						if (ImGui::BeginPopup("campath_kf_ctx"))
						{
							if (contextRevision != g_Hook_VClient_RenderView.m_CamPath.GetGeometryRevision())
							{
								s_ctxMenuPending.active = false;
								ImGui::CloseCurrentPopup();
							}
							ImGui::BeginDisabled(!s_ctxMenuPending.active);
							const int contextTick = tick_from_client(s_ctxMenuPending.time +
							    g_Hook_VClient_RenderView.m_CamPath.GetOffset());
							ImGui::BeginDisabled(!g_VEngineClient || !g_VEngineClient->IsPlayingDemo());
							if (ImGui::MenuItem("Go to"))
								Afx_GotoDemoTick(contextTick);
							if (ImGui::MenuItem("Go to with lead-in"))
								Afx_GotoDemoTick(EventSeekTick(contextTick));
							ImGui::EndDisabled();
							ImGui::Separator();
							bool doRemove = false, doGet = false, doSet = false;
							if (ImGui::MenuItem("Remove"))
								doRemove = true;
							if (ImGui::MenuItem("Get"))
								doGet = true;
							if (ImGui::MenuItem("Set"))
								doSet = true;
							if (ImGui::MenuItem("Edit"))
							{
								if (s_ctxMenuPending.active)
								{
									g_LastCampathCtx = s_ctxMenuPending;
									g_ShowGizmo = true;
								}
								ImGui::CloseCurrentPopup();
							}
							ImGui::EndDisabled();
							ImGui::EndPopup();

							if (s_ctxMenuPending.active)
							{
								bool prevDraw = g_CampathDrawer.Draw_get();
								if (doRemove)
								{
									g_CampathDrawer.Draw_set(false);
									g_Hook_VClient_RenderView.m_CamPath.Remove(s_ctxMenuPending.time);
									g_CampathDrawer.Draw_set(prevDraw);
									g_SequencerNeedsRefresh = true;
								}
								if (doGet)
								{
									MirvCampathPreview_SetActive(false);
									if (MirvInput *pMirv = g_Hook_VClient_RenderView.m_MirvInput)
									{
										pMirv->SetCameraControlMode(true);
										const CamPathValue &v = s_ctxMenuPending.value;
										pMirv->SetTx((float)v.X);
										pMirv->SetTy((float)v.Y);
										pMirv->SetTz((float)v.Z);
										using namespace Afx::Math;
										QEulerAngles angles = v.GetEulerAngles();
										pMirv->SetRx((float)angles.Pitch);
										pMirv->SetRy((float)angles.Yaw);
										pMirv->SetRz((float)angles.Roll);
										pMirv->SetFov((float)v.Fov);
									}
									s_ctxMenuPending.active = false;
								}
								if (doSet)
								{
									double cx, cy, cz, rX, rY, rZ;
									float cfov;
									Afx_GetLastCameraData(cx, cy, cz, rX, rY, rZ, cfov);
									CamPathValue newVal = s_ctxMenuPending.value;
									newVal.X = cx;
									newVal.Y = cy;
									newVal.Z = cz;
									newVal.Fov = cfov;
									newVal.SetEulerAngles(QEulerAngles(rX, rY, rZ));
									g_CampathDrawer.Draw_set(false);
									if (!g_Hook_VClient_RenderView.m_CamPath.ReplacePose(
											s_ctxMenuPending.time, newVal,
											[&]()
											{
												unsigned int mask = 0;
												for (int ch = 0; ch < 7; ++ch)
													if (!g_CurveLocked[ch])
														mask |= 1u << ch;
												return mask;
											}()))
										g_DocumentStatus =
											"Cannot change a pose that shares an adjacent hold release.";
									g_CampathDrawer.Draw_set(prevDraw);
									s_ctxMenuPending.active = false;
									g_SequencerNeedsRefresh = true;
								}
							}
						}

						// Retime commit on drag end
						bool draggingNow = ImGui::NeoIsDraggingSelection();
						if (!g_CancelGesture && s_wasDragging && !draggingNow)
						{
							// Preserve selection indices
							std::vector<int> prevSelectedIdx = g_CurveSelection;
							int prevGizmoIdx = -1;
							if (g_ShowGizmo && g_LastCampathCtx.active)
							{
								int idx = 0;
								const double eps = 1e-9;
								for (CamPathIterator it = g_Hook_VClient_RenderView.m_CamPath.GetBegin();
									 it != g_Hook_VClient_RenderView.m_CamPath.GetEnd(); ++it, ++idx)
								{
									if (fabs(it.GetTime() - g_LastCampathCtx.time) < eps)
									{
										prevGizmoIdx = idx;
										break;
									}
								}
							}
                            // Snap the first moved key, keeping the entire selection's spacing intact.
                            double musicalCorrection = 0;
                            if (!ImGui::GetIO().KeyShift && advancedfx::TimelineTimebase().Mode == 2 && advancedfx::TimelineTimebase().Snap) {
                                for (size_t i=0;i<s_cache.ticks.size();++i) if(s_cache.ticks[i]!=s_cache.originalTicks[i]) {
                                    const double desired = s_cache.times[i] + (double(s_cache.ticks[i])-s_cache.originalTicks[i])*ipt + g_Hook_VClient_RenderView.m_CamPath.GetOffset();
                                    double demoTime, client;
                                    if(CinematicClock(desired,true,demoTime,SceneCachePreviewActive()) && CinematicClock(advancedfx::TimelineTimebase().SnapTime(demoTime),false,client,SceneCachePreviewActive())) musicalCorrection=client-desired;
                                    break;
                                }
                            }
                            auto retimed = [&](size_t i) {return s_cache.times[i]+(double(s_cache.ticks[i])-s_cache.originalTicks[i])*ipt+(s_cache.ticks[i]!=s_cache.originalTicks[i]?musicalCorrection:0.);};
							// Convert ticks -> new times
							struct TmpKey
							{
								double t;
								int origIndex;
							};
							std::vector<TmpKey> newKeys;
							newKeys.reserve(s_cache.ticks.size());
							for (size_t i = 0; i < s_cache.ticks.size(); ++i)
							{
								const double newRelTime =
									retimed(i);
								newKeys.push_back({newRelTime, (int)i});
							}
							// Validate all arrivals before replacing the native map.
							std::sort(newKeys.begin(), newKeys.end(),
									  [](const TmpKey &a, const TmpKey &b) { return a.t < b.t; });

							std::vector<double> arrivals;
							for (size_t i = 0; i < s_cache.ticks.size(); ++i)
								arrivals.push_back(retimed(i));
							if (!g_Hook_VClient_RenderView.m_CamPath.Retime(arrivals))
							{
								g_DocumentStatus = "Keys cannot share an arrival time or cross a hold release.";
								g_SequencerNeedsRefresh = true;
								newKeys.clear();
							}

							if (!prevSelectedIdx.empty() && !newKeys.empty())
							{
								std::vector<int> newSelected;
								newSelected.reserve(prevSelectedIdx.size());
								for (int oldIdx : prevSelectedIdx)
								{
									for (size_t ni = 0; ni < newKeys.size(); ++ni)
										if (newKeys[ni].origIndex == oldIdx)
										{
											newSelected.push_back((int)ni);
											break;
										}
								}
								std::sort(newSelected.begin(), newSelected.end());
								newSelected.erase(std::unique(newSelected.begin(), newSelected.end()),
												  newSelected.end());
								SetKeySelection(newSelected);
								g_CurveSelection = newSelected;
							}

							for (size_t i = 0; i < newKeys.size(); ++i)
								s_cache.times[i] = newKeys[i].t;
							s_cache.valid = false;
							g_CurveCache.valid = false;
							if (prevGizmoIdx >= 0)
							{
								int newIdx = -1;
								for (size_t ni = 0; ni < newKeys.size(); ++ni)
									if (newKeys[ni].origIndex == prevGizmoIdx)
									{
										newIdx = (int)ni;
										break;
									}
								if (newIdx >= 0)
								{
									int idx = 0;
									for (CamPathIterator it = g_Hook_VClient_RenderView.m_CamPath.GetBegin();
										 it != g_Hook_VClient_RenderView.m_CamPath.GetEnd(); ++it, ++idx)
										if (idx == newIdx)
										{
											g_LastCampathCtx.active = true;
											g_LastCampathCtx.time = it.GetTime();
											g_LastCampathCtx.value = it.GetValue();
											break;
										}
								}
								else
								{
									g_LastCampathCtx.active = false;
								}
							}
						}
						s_wasDragging = draggingNow;
						ImGui::EndNeoTimeLine();
					}

					ImGui::PopID();
					for (size_t index = 0; index < document.GetCount(); ++index)
						if (pathsOpen && index != document.GetActive() && SequencerPathVisible(index))
						{
							ImGui::PushID((int)document.GetId(index));
							std::string name =
								document.GetName(index) + (document.IsMuted(index)	? " [disabled]"
														   : document.IsSolo(index) ? " [marked]"
																					: "");
							if (ImGui::BeginNeoTimelineEx(name.c_str(), nullptr, ImGuiNeoTimelineFlags_None))
							{
								if (ImGui::IsItemClicked())
									choosePath = index;
								auto *shot = document.GetPath(index);
								if (shot->GetSize())
								{
									int begin = tick_from_client(shot->GetLowerBound() + shot->GetOffset()),
										end = tick_from_client(shot->GetUpperBound() + shot->GetOffset());
									if (ImGui::NeoTimelineSpan(begin, end,
															   document.IsMuted(index)
																   ? IM_COL32(100, 100, 100, 140)
																   : IM_COL32(50, 140, 190, 150),
															   name.c_str()))
										choosePath = index;
									for (auto key = shot->GetBegin(); key != shot->GetEnd(); ++key)
									{
										int tick = tick_from_client(key.GetTime() + shot->GetOffset());
										ImGui::NeoTimelineSpan(tick, tick, IM_COL32(220, 220, 220, 255),
															   "Keyframe");
										if (key.GetValue().HoldDuration > 0)
										{
											int release =
												tick_from_client(key.GetTime() + key.GetValue().HoldDuration +
																 shot->GetOffset());
											ImGui::NeoTimelineSpan(tick, release, IM_COL32(220, 150, 50, 150),
																   "Hold");
											ImGui::NeoTimelineSpan(release, release,
																   IM_COL32(255, 190, 70, 255),
																   "Hold release");
										}
									}
								}
								ImGui::EndNeoTimeLine();
							}
							ImGui::PopID();
						}
					if (pathRows > 1 && pathsOpen)
						ImGui::EndNeoGroup();
					if (SequencerTrackVisible(1, haveAuthoredPaths) &&
						ImGui::BeginNeoTimelineEx("Playback / cuts", nullptr, ImGuiNeoTimelineFlags_None))
					{
						const auto state = document.CaptureState();
						const double demoBegin = haveDemoNow ? curTime - demoNow : 0;
						std::vector<double> boundaries{demoBegin, demoBegin + (double)s_seqEnd * ipt};
						for (const auto &entry : state.Paths)
							if (!entry.Data->Keys.empty())
							{
								boundaries.push_back(entry.Data->Keys.begin()->first + entry.Data->Offset);
								boundaries.push_back(entry.Data->Keys.rbegin()->first +
													 entry.Data->Keys.rbegin()->second.HoldDuration +
													 entry.Data->Offset);
							}
						std::sort(boundaries.begin(), boundaries.end());
						boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
						size_t previous = document.GetCount();
						for (size_t i = 1; i < boundaries.size(); ++i)
						{
							double begin = (std::max)(demoBegin, boundaries[i - 1]),
								   end = (std::min)(demoBegin + (double)s_seqEnd * ipt, boundaries[i]);
							if (end <= begin)
								continue;
							const auto winner = document.GetPlaybackIndex((begin + end) * 0.5, false);
							if (winner < document.GetCount())
							{
								const auto &shot = *state.Paths[winner].Data;
								const double first = shot.Keys.begin()->first + shot.Offset,
											 last = shot.Keys.rbegin()->first +
													shot.Keys.rbegin()->second.HoldDuration + shot.Offset;
								const bool endpointHold = end <= first || begin >= last;
								const std::string caption =
									document.GetName(winner) + (endpointHold ? " (endpoint hold)" : "");
								if (ImGui::NeoTimelineSpan(tick_from_client(begin), tick_from_client(end),
														   endpointHold ? IM_COL32(120, 130, 145, 80)
														   : winner % 2 ? IM_COL32(100, 170, 110, 200)
																		: IM_COL32(80, 130, 210, 200),
														   caption.c_str()))
									choosePath = winner;
							}
							if (winner != previous)
								ImGui::NeoTimelineSpan(tick_from_client(begin), tick_from_client(begin),
													   IM_COL32(255, 230, 110, 255),
													   "Playback cut / boundary");
							previous = winner;
						}
						ImGui::EndNeoTimeLine();
					}
     if (showSequenceGroup)
     {
      const bool wasSequenceOpen = g_SequencerSequenceOpen;
      if (ImGui::BeginNeoGroup("Sequence", &g_SequencerSequenceOpen))
      {
       DrawSequenceModifierTracks(tick_from_client, visibleStart, visibleEnd, keyframeContextOpened);
       if (!clipsForView.empty()) DrawCameraClipTrack(tick_from_client, visibleStart, visibleEnd, keyframeContextOpened);
       DrawSequencerExtraTracks(visibleStart, visibleEnd);
       ImGui::EndNeoGroup();
      }
      if (wasSequenceOpen != g_SequencerSequenceOpen)
      {
       ImGui::MarkIniSettingsDirty();
       SaveOverlayPreferences();
      }
     }
					if (SequencerTrackVisible(3, !g_SceneCache.Frames().empty()))
						DrawSceneCoverage();
					if (SequencerTrackVisible(6, SequencerRepairPopulated()))
						DrawPlayerRepairTrack(visibleStart, visibleEnd);
					DrawSequencerSeekContext(keyframeContextOpened);
					if (choosePath < document.GetCount())
						ImGui::NeoCancelSelection();
					ImGui::EndNeoSequencer();
					if (ImGui::NeoWasSelectionClearedByBackgroundClick())
					{
						g_SelectedCameraClip = ~std::uint64_t(0);
						g_SelectedSequenceModifier = ~std::uint64_t(0);
					}
					if (choosePath < document.GetCount())
					{
						const double client =
							MirvCampathPreview_GetTime() + g_Hook_VClient_RenderView.m_CamPath.GetOffset();
						document.Select(choosePath);
						g_CurveKeyDrag = false;
						if (MirvCampathPreview_IsActive())
							MirvCampathPreview_SetTime(client -
													   g_Hook_VClient_RenderView.m_CamPath.GetOffset());
					}
				}
			}
			ImGui::EndChild();

			TextSecondary("View %d - %d | Wheel: zoom | MMB / Shift+wheel: pan", visibleStart, visibleEnd);
			DrawOverlayHint("Retiming keeps Auto handles automatic and rescales Free handles. Classic scalar curves convert when using editable Euler.");
			// Controls row
			if (ImGui::SmallButton("Play"))
			{
				Afx_ExecClientCmd("demo_timescale 1;demo_resume");
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Freeze"))
			{
				Afx_ExecClientCmd("demo_timescale 0;demo_resume");
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("0.2x"))
			{
				Afx_ExecClientCmd("demo_timescale 0.2;demo_resume");
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("0.5x"))
			{
				Afx_ExecClientCmd("demo_timescale 0.5;demo_resume");
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("1x"))
			{
				Afx_ExecClientCmd("demo_timescale 1;demo_resume");
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("2x"))
			{
				Afx_ExecClientCmd("demo_timescale 2;demo_resume");
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("5x"))
			{
				Afx_ExecClientCmd("demo_timescale 5;demo_resume");
			}
			ImGui::SameLine();
			ImGui::Text("Start: %d  End: %d  Current: %d", (int)s_seqStart, (int)s_seqEnd, (int)s_seqFrame);
            if(timebase.Mode==2) {
                double demoTime=double(s_seqFrame)*SceneTickInterval();
                if(SceneCachePreviewActive())demoTime=g_SceneCursor;
                else if(MirvCam_SequencePreviewActive())CinematicClock(MirvCam_SequencePreviewTime(),true,demoTime,false);
                else if(MirvCampathPreview_IsActive())CinematicClock(MirvCampathPreview_GetTime()+g_Hook_VClient_RenderView.m_CamPath.GetOffset(),true,demoTime,false);
                char position[48];timebase.Position(demoTime,position,sizeof(position));
                ImGui::Text("Music: %s | %+.3f s relative to bar 1",position,demoTime-timebase.Downbeat());
            }
			if (!SceneCachePreviewActive() && ImGui::SmallButton("Seek to preview"))
				MirvCampathPreview_Seek();
			ImGui::SameLine();
			if (ImGui::SmallButton("Insert keyframe at preview"))
				PreviewInsert();

			ImGui::SameLine();
			if (ImGui::SmallButton(g_ShowCurveEditor ? "Hide Curve Editor" : "Show Curve Editor"))
			{
				g_ShowCurveEditor = !g_ShowCurveEditor;
				if (g_ShowCurveEditor)
					g_FocusGraph = true;
			}
			// Standalone Curve Editor (outside Neo timeline)
			// A view onto the native preview cursor; the controller owns the camera.
			if (MirvCam_SequencePreviewActive() || g_Hook_VClient_RenderView.m_CamPath.GetSize())
			{
				auto &path = g_Hook_VClient_RenderView.m_CamPath;
				ImGui::Separator();
				const bool sequence = MirvCam_SequencePreviewActive();
				double begin = 0, end = 0;
				if (sequence)
					MirvCam_SequencePreviewRange(begin, end);
				else
				{
					begin = path.GetLowerBound();
					end = path.GetUpperBound();
				}
				const double previewTime =
					sequence ? MirvCam_SequencePreviewTime() : MirvCampathPreview_GetTime();
				float position = end > begin ? (float)((previewTime - begin) / (end - begin)) : 0;
				position = std::clamp(position, 0.0f, 1.0f);
				ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
				ImGui::BeginDisabled((!sequence && !path.CanEval()) || end <= begin);
				if (!SceneCachePreviewActive() && ImGui::SliderFloat("##previewcampath", &position, 0, 1, "%.3f"))
				{
					if (sequence)
						MirvCam_SetSequencePreviewTime(begin + position * (end - begin));
					else
						MirvCampathPreview_SetTime(begin + position * (end - begin));
				}
				ImGui::EndDisabled();
				TextSecondary("%s preview: %.3f s | Demo time stays independent",
									sequence ? "Sequence" : "Camera", previewTime);
				if (sequence && !SceneCachePreviewActive())
					TextSecondary(
						"Entity targets use their current poses. Cached preview supplies recorded motion.");
			}

			if (ImGui::Button("Open demo..."))
				OpenDemoPicker();
			ImGui::SameLine();
			ImGui::SetNextItemWidth(140);
			bool go = ImGui::InputInt("Go to tick", &GetSequencerTimeline().GoToTick, 1, 100,
			                          ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::SameLine();
			go |= ImGui::Button("Go");
			if (go)
			{
				if (SceneCachePreviewActive()) s_seqFrame=(std::max)(0,GetSequencerTimeline().GoToTick);
				else if (MirvCam_SequencePreviewActive())
				{
					double client;
					if (CinematicClock((std::max)(0, GetSequencerTimeline().GoToTick) * SceneTickInterval(),
									   false, client, false))
						MirvCam_SetSequencePreviewTime(client);
				}
				else Afx_GotoDemoTick((std::max)(0,GetSequencerTimeline().GoToTick));
			}

			// Cached mode routes pointer changes only to the historical preview clock.
			static bool s_draggingPointer = false;
			static ImGui::FrameIndexType s_dragStartFrame = 0;
			const bool pointerMoved = (s_seqFrame != prevFrame);
			const bool lmbDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
			const bool lmbReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
			const bool seqHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
			if (!s_draggingPointer)
			{
				if (pointerMoved && lmbDown && seqHovered)
				{
					s_draggingPointer = true;
					s_dragStartFrame = prevFrame;
				}
			}
			if (s_draggingPointer)
			{
				if (lmbReleased || !lmbDown)
				{
					if (s_seqFrame != s_dragStartFrame && !SceneCachePreviewActive() &&
						!MirvCam_SequencePreviewActive())
						Afx_GotoDemoTick((int)s_seqFrame);
					s_draggingPointer = false;
				}
			}
			else if (haveDemoTick && !SceneCachePreviewActive() && !MirvCam_SequencePreviewActive())
			{
				s_seqFrame = std::clamp(curDemoTick, int(s_seqStart), int(s_seqEnd));
			}

			if (MirvCam_SequencePreviewActive() && !SceneCachePreviewActive() && pointerMoved &&
				!fractionalPointerHandled)
			{
				double client;
				if (CinematicClock(s_seqFrame * SceneTickInterval(), false, client, false))
					MirvCam_SetSequencePreviewTime(client);
			}
			if (SceneCachePreviewActive())
			{
				if (pointerMoved && !fractionalPointerHandled)
				{
					SceneCacheStopScrub();
					ScenePreviewTick(s_seqFrame);
				}
				TextSecondary("Cached tick %.3f | Actual demo tick %d",
				                    g_SceneCursor / SceneTickInterval(), curDemoTick);
				if (!SceneCacheView())
					TextSecondary("No cached coverage at this tick.");
			}

		}
		ImGui::End();
	}
	// Camera Control Window
	if (g_ShowCameraControl)
	{
		if (MirvInput *pMirv = g_Hook_VClient_RenderView.m_MirvInput)
		{
			// Mirv Camera: horizontally resizable; adjust height to content each frame
			ImGui::SetNextWindowPos(ImVec2((std::max)(600.0f, ImGui::GetIO().DisplaySize.x - 370), 30),
									ImGuiCond_FirstUseEver);
			if (ImGui::Begin("Mirv Camera"))
			{
			bool camEnabled = pMirv->GetCameraControlMode() && !MirvCampathPreview_IsActive();
			ImGui::Text("Mirv Camera (C): %s", camEnabled ? "enabled" : "disabled");
			ImGui::SameLine();
			if (ImGui::Button(camEnabled ? "Disable" : "Enable"))
			{
				if (!camEnabled)
					MirvCam_BeginFreeCamera();
				else
					pMirv->SetCameraControlMode(false);
			}
			// FOV slider (reserve right space so label is always visible)
			{
				ImGuiStyle &st3 = ImGui::GetStyle();
				float avail = ImGui::GetContentRegionAvail().x;
				const char *lbl = "FOV";
				float lblW = ImGui::CalcTextSize(lbl).x;
				float rightGap = st3.ItemInnerSpacing.x * 3.0f + st3.FramePadding.x * 2.0f + 20.0f;
				float width = avail - (lblW + rightGap);
				if (width < 100.0f)
					width = avail * 0.6f; // fallback
				ImGui::SetNextItemWidth(width);
			}
			// FOV slider (synced with RMB+wheel in passthrough)
			if (!g_uiFovInit)
			{
				g_uiFov = GetLastCameraFov();
				g_uiFovDefault = g_uiFov;
				g_uiFovInit = true;
			}
			// While using RMB+F FOV-modifier, reflect live FOV into the slider value
			if (IsMouseLook())
			{
				g_uiFov = GetLastCameraFov();
				g_uiFovInit = true;
			}
			{
				float tmp = g_uiFov;
				bool changed = ImGui::SliderFloat("FOV (F)", &tmp, 1.0f, 179.0f, "%.1f deg");
				bool reset = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0);
				if (reset)
				{
					g_uiFov = g_uiFovDefault;
					ImGui::ClearActiveID();
					pMirv->SetFov(g_uiFov);
				}
				else if (changed)
				{
					g_uiFov = tmp;
					pMirv->SetFov(g_uiFov);
				}
			}

			// Roll slider (reserve right space so label is always visible)
			{
				ImGuiStyle &st3 = ImGui::GetStyle();
				float avail = ImGui::GetContentRegionAvail().x;
				const char *lbl = "Roll";
				float lblW = ImGui::CalcTextSize(lbl).x;
				float rightGap = st3.ItemInnerSpacing.x * 3.0f + st3.FramePadding.x * 2.0f + 20.0f;
				float width = avail - (lblW + rightGap);
				if (width < 100.0f)
					width = avail * 0.6f; // fallback
				ImGui::SetNextItemWidth(width);
			}
			if (!g_uiRollInit)
			{
				g_uiRoll = GetLastCameraRoll();
				g_uiRollDefault = g_uiRoll;
				g_uiRollInit = true;
			}
			// While using RMB+R roll-modifier, reflect live roll into the slider value
			if (IsMouseLook())
			{
				g_uiRoll = GetLastCameraRoll();
				g_uiRollInit = true;
			}
			{
				float tmp = g_uiRoll;
				bool changed = ImGui::SliderFloat("Roll (R)", &tmp, -180.0f, 180.0f, "%.1f deg");
				bool reset = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0);
				if (reset)
				{
					g_uiRoll = g_uiRollDefault;
					ImGui::ClearActiveID();
					pMirv->SetRz(g_uiRoll);
				}
				else if (changed)
				{
					g_uiRoll = tmp;
					pMirv->SetRz(g_uiRoll);
				}
			}

			// Keyboard sensitivity (mirv_input cfg ksens) (reserve right space so label is always visible)
			{
				ImGuiStyle &st3 = ImGui::GetStyle();
				float avail = ImGui::GetContentRegionAvail().x;
				const char *lbl = "ksenss";
				float lblW = ImGui::CalcTextSize(lbl).x * g_UiScale;
				float rightGap = st3.ItemInnerSpacing.x * 3.0f + st3.FramePadding.x * 2.0f + 20.0f;
				float width = avail - (lblW + rightGap);
				if (width < 100.0f)
					width = avail * 0.6f; // fallback
				ImGui::SetNextItemWidth(width);
			}
			if (!g_uiKsensInit)
			{
				g_uiKsens = (float)pMirv->GetKeyboardSensitivty();
				g_uiKsensDefault = g_uiKsens;
				g_uiKsensInit = true;
			}
			{
				float tmp = g_uiKsens;
				bool changed = ImGui::SliderFloat("ksens (Scroll)", &tmp, 0.01f, 10.0f, "%.2f");
				bool reset = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0);
				if (reset)
				{
					g_uiKsens = g_uiKsensDefault;
					ImGui::ClearActiveID();
					pMirv->SetKeyboardSensitivity(g_uiKsens);
				}
				else if (changed)
				{
					g_uiKsens = tmp;
					pMirv->SetKeyboardSensitivity(g_uiKsens);
				}
			}
			// Auto-height: shrink/grow to fit current content while preserving user-set width
			{
				ImVec2 cur = ImGui::GetWindowSize();
				float remain = ImGui::GetContentRegionAvail().y;
				float desired = cur.y - remain;
				float min_h = ImGui::GetFrameHeightWithSpacing() * 4.0f; // camera panel needs a bit more
				if (desired < min_h)
					desired = min_h;
				ImGui::SetWindowSize(ImVec2(cur.x, desired));
			}
			}
			ImGui::End();
		}
	}
	// Gizmo overlay + camera control mini panel
	{

		// Hotkeys: G = translate, R = rotate, C = toggle camera control
		if (ImGui::GetActiveID() == 0)
		{
			if (ImGui::IsKeyPressed(ImGuiKey_G, false))
			{
				g_ShowGizmo = true;
				g_GizmoOp = ImGuizmo::TRANSLATE;
			}
			if (ImGui::IsKeyPressed(ImGuiKey_R, false))
			{
				g_ShowGizmo = true;
				g_GizmoOp = ImGuizmo::ROTATE;
			}
			if (ImGui::IsKeyPressed(ImGuiKey_C, false))
			{
				if (MirvInput *pMirv = g_Hook_VClient_RenderView.m_MirvInput)
				{
					bool camEnabled = pMirv->GetCameraControlMode() && !MirvCampathPreview_IsActive();
					if (!camEnabled)
						MirvCam_BeginFreeCamera();
					else
						pMirv->SetCameraControlMode(false);
				}
			}
		}
		if (g_ShowGizmo)
		{
			ImGui::SetNextWindowPos(ImVec2((std::max)(700.0f, ImGui::GetIO().DisplaySize.x - 260), 280),
									ImGuiCond_FirstUseEver);
			if (ImGui::Begin("Gizmo", &g_ShowGizmo, ImGuiWindowFlags_AlwaysAutoResize))
			{
			if (ImGui::RadioButton("Pos (G)", g_GizmoOp == ImGuizmo::TRANSLATE))
				g_GizmoOp = ImGuizmo::TRANSLATE;
			ImGui::SameLine();
			if (ImGui::RadioButton("Rot (R)", g_GizmoOp == ImGuizmo::ROTATE))
				g_GizmoOp = ImGuizmo::ROTATE;
			if (ImGui::RadioButton("Local", g_GizmoMode == ImGuizmo::LOCAL))
				g_GizmoMode = ImGuizmo::LOCAL;
			ImGui::SameLine();
			if (ImGui::RadioButton("World", g_GizmoMode == ImGuizmo::WORLD))
				g_GizmoMode = ImGuizmo::WORLD;
			}
			ImGui::End();
		}

		if (g_ShowGizmo && g_LastCampathCtx.active)
		{
			ImVec2 ds = ImGui::GetIO().DisplaySize;
			ImGuizmo::Enable(!IsMouseLook());
			ImGuizmo::SetOrthographic(false);
			ImGuizmo::SetDrawlist(ImGui::GetForegroundDrawList());
			ImGuizmo::SetRect(0.0f, 0.0f, ds.x, ds.y);

			// Build view from current camera
			double cx, cy, cz, rX, rY, rZ;
			float cfovDeg;
			Afx_GetLastCameraData(cx, cy, cz, rX, rY, rZ, cfovDeg);
			auto DegToRad = [](double d) { return (float)(d * 3.14159265358979323846 / 180.0); };
			auto SrcToDx = [](float x, float y, float z, float out[3]) {
				out[0] = -y;
				out[1] = z;
				out[2] = x;
			};
			auto BuildModel = [&](float px, float py, float pz, float pitchDeg, float yawDeg, float rollDeg,
								  float out[16]) {
				double fwdS[3], rightS[3], upS[3];
				Afx::Math::MakeVectors(rollDeg, pitchDeg, yawDeg, fwdS, rightS, upS);
				float fwd[3], right[3], up[3], pos[3];
				SrcToDx((float)rightS[0], (float)rightS[1], (float)rightS[2], right);
				SrcToDx((float)upS[0], (float)upS[1], (float)upS[2], up);
				SrcToDx((float)fwdS[0], (float)fwdS[1], (float)fwdS[2], fwd);
				SrcToDx(px, py, pz, pos);
				out[0] = right[0];
				out[1] = right[1];
				out[2] = right[2];
				out[3] = 0.0f;
				out[4] = up[0];
				out[5] = up[1];
				out[6] = up[2];
				out[7] = 0.0f;
				out[8] = fwd[0];
				out[9] = fwd[1];
				out[10] = fwd[2];
				out[11] = 0.0f;
				out[12] = pos[0];
				out[13] = pos[1];
				out[14] = pos[2];
				out[15] = 1.0f;
			};
			auto BuildView = [&](float eyeX, float eyeY, float eyeZ, float pitchDeg, float yawDeg,
								 float rollDeg, float out[16]) {
				float M[16];
				BuildModel(eyeX, eyeY, eyeZ, pitchDeg, yawDeg, rollDeg, M);
				const float r00 = M[0], r01 = M[1], r02 = M[2];
				const float r10 = M[4], r11 = M[5], r12 = M[6];
				const float r20 = M[8], r21 = M[9], r22 = M[10];
				const float tx = M[12], ty = M[13], tz = M[14];
				// inverse rigid: R^T and -T * R^T (row-major)
				out[0] = r00;
				out[1] = r10;
				out[2] = r20;
				out[3] = 0.0f;
				out[4] = r01;
				out[5] = r11;
				out[6] = r21;
				out[7] = 0.0f;
				out[8] = r02;
				out[9] = r12;
				out[10] = r22;
				out[11] = 0.0f;
				out[12] = -(tx * r00 + ty * r01 + tz * r02);
				out[13] = -(tx * r10 + ty * r11 + tz * r12);
				out[14] = -(tx * r20 + ty * r21 + tz * r22);
				out[15] = 1.0f;
			};
			auto PerspectiveGlRh = [](float fovyDeg, float aspect, float znear, float zfar, float m16[16]) {
				const float f = 1.0f / tanf((float)(fovyDeg * 3.14159265358979323846 / 180.0 * 0.5));
				m16[0] = f / aspect;
				m16[1] = 0;
				m16[2] = 0;
				m16[3] = 0;
				m16[4] = 0;
				m16[5] = f;
				m16[6] = 0;
				m16[7] = 0;
				m16[8] = 0;
				m16[9] = 0;
				m16[10] = -(zfar + znear) / (zfar - znear);
				m16[11] = -1.0f;
				m16[12] = 0;
				m16[13] = 0;
				m16[14] = -(2.0f * zfar * znear) / (zfar - znear);
				m16[15] = 0;
			};

			float view[16];
			BuildView((float)cx, (float)cy, (float)cz, (float)rX, (float)rY, (float)rZ, view);
			// Z-flip
			view[2] *= -1.0f;
			view[6] *= -1.0f;
			view[10] *= -1.0f;
			view[14] *= -1.0f;
			float aspect =
				g_Hook_VClient_RenderView.LastHeight > 0
					? (float)g_Hook_VClient_RenderView.LastWidth / (float)g_Hook_VClient_RenderView.LastHeight
					: (ds.y > 0 ? ds.x / ds.y : 16.0f / 9.0f);
			// Convert game FOV to a vertical FOV based on 4:3
			float fovyDeg = cfovDeg;
			{
				const float baseAspect = 4.0f / 3.0f;
				const float fovRad = (float)(cfovDeg * 3.14159265358979323846 / 180.0);
				const float half = 0.5f * fovRad;
				const float halfVert = atanf(tanf(half) / baseAspect);
				fovyDeg = (float)(2.0f * (halfVert) * 180.0 / 3.14159265358979323846);
			}
			float proj[16];
			PerspectiveGlRh(fovyDeg, aspect, 0.1f, 100000.0f, proj);

			// Model from selected key
			float model[16];
			{
				const CamPathValue &v = g_LastCampathCtx.value;
				using namespace Afx::Math;
				QEulerAngles ea = v.GetEulerAngles();
				BuildModel((float)v.X, (float)v.Y, (float)v.Z, (float)ea.Pitch, (float)ea.Yaw, (float)ea.Roll,
						   model);
			}

			// Manipulate
			bool snap = ImGui::GetIO().KeyCtrl;
			float snapTranslate[3] = {1, 1, 1};
			float snapRotate = 5.0f;
			if (g_GizmoDrag.HasModel && fabs(g_GizmoDrag.KeyTime - g_LastCampathCtx.time) < 1e-9)
				for (int i = 0; i < 16; ++i)
					model[i] = g_GizmoDrag.Model[i];
			else
				g_GizmoDrag.HasModel = false;
			ImGuizmo::Enable(!g_CancelGesture && !IsMouseLook() &&
							 (!ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) || ImGuizmo::IsUsing()));
			bool changed = ImGuizmo::Manipulate(
				view, proj, g_GizmoOp, g_GizmoMode, model, nullptr,
				snap ? (g_GizmoOp == ImGuizmo::ROTATE ? &snapRotate : snapTranslate) : nullptr);
			(void)changed; // suppress warn
			bool usingNow = ImGuizmo::IsUsing();
			if (usingNow && !g_GizmoDrag.WasUsing)
				EnsureEditGesture();
			if (usingNow)
			{
				for (int i = 0; i < 16; ++i)
					g_GizmoDrag.Model[i] = model[i];
				g_GizmoDrag.HasModel = true;
				g_GizmoDrag.KeyTime = g_LastCampathCtx.time;
				if (changed)
					g_GizmoDrag.Changed = true;
			}
			if (g_CancelGesture)
			{
				g_GizmoDrag.Changed = false;
				g_GizmoDrag.HasModel = false;
				g_GizmoDrag.WasUsing = false;
			}
			if (!g_CancelGesture && g_GizmoDrag.WasUsing && !usingNow &&
				(g_GizmoDrag.Changed || g_GizmoDrag.HasModel))
			{
				float t[3], r_dummy[3], s_dummy[3];
				const float *finalModel = g_GizmoDrag.HasModel ? g_GizmoDrag.Model : model;
				ImGuizmo::DecomposeMatrixToComponents(finalModel, t, r_dummy, s_dummy);
				// Back to Source axes
				double sx = (double)t[2];
				double sy = (double)(-t[0]);
				double sz = (double)t[1];
				// Extract basis
				float Rx = finalModel[0], Ry = finalModel[1], Rz = finalModel[2];
				float Ux = finalModel[4], Uy = finalModel[5], Uz = finalModel[6];
				float Fx = finalModel[8], Fy = finalModel[9], Fz = finalModel[10];
				auto im_to_src = [](float ix, float iy, float iz, double out[3]) {
					out[0] = (double)iz;
					out[1] = (double)(-ix);
					out[2] = (double)iy;
				};
				double R_s[3], U_s[3], F_s[3];
				im_to_src(Rx, Ry, Rz, R_s);
				im_to_src(Ux, Uy, Uz, U_s);
				im_to_src(Fx, Fy, Fz, F_s);
				auto norm3 = [](double v[3]) {
					double l = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
					if (l > 1e-12)
					{
						v[0] /= l;
						v[1] /= l;
						v[2] /= l;
					}
				};
				norm3(R_s);
				norm3(U_s);
				norm3(F_s);
				double sp = -F_s[2];
				sp = sp < -1.0 ? -1.0 : (sp > 1.0 ? 1.0 : sp);
				double pitch = asin(sp) * (180.0 / 3.14159265358979323846);
				double cp = cos(pitch * (3.14159265358979323846 / 180.0));
				double yaw = 0.0;
				if (fabs(cp) > 1e-6)
					yaw = atan2(F_s[1], F_s[0]) * (180.0 / 3.14159265358979323846);
				double fwd0[3], right0[3], up0[3];
				{
					double fwdQ[3], rightQ[3], upQ[3];
					Afx::Math::MakeVectors(0.0, pitch, yaw, fwdQ, rightQ, upQ);
					fwd0[0] = fwdQ[0];
					fwd0[1] = fwdQ[1];
					fwd0[2] = fwdQ[2];
					right0[0] = rightQ[0];
					right0[1] = rightQ[1];
					right0[2] = rightQ[2];
					up0[0] = upQ[0];
					up0[1] = upQ[1];
					up0[2] = upQ[2];
				}
				double dot_ur = U_s[0] * right0[0] + U_s[1] * right0[1] + U_s[2] * right0[2];
				double dot_uu = U_s[0] * up0[0] + U_s[1] * up0[1] + U_s[2] * up0[2];
				double roll = atan2(dot_ur, dot_uu) * (180.0 / 3.14159265358979323846);
				CamPathValue newVal = g_LastCampathCtx.value;
				newVal.X = sx;
				newVal.Y = sy;
				newVal.Z = sz;
				if (g_GizmoOp == ImGuizmo::ROTATE)
					newVal.SetOrientation(Quaternion::FromQREulerAngles(
						QREulerAngles::FromQEulerAngles(QEulerAngles(pitch, yaw, roll))));
				if (!g_Hook_VClient_RenderView.m_CamPath.ReplacePose(
						g_LastCampathCtx.time, newVal,
						[&]()
						{
							unsigned int mask = g_GizmoOp == ImGuizmo::ROTATE ? 0x70 : 7;
							for (int ch = 0; ch < 7; ++ch)
								if (g_CurveLocked[ch])
									mask &= ~(1u << ch);
							return mask;
						}()))
					g_DocumentStatus = "Gizmo edit conflicts with a neighbouring hold; edit rejected.";

				g_GizmoDrag.Changed = false;
				g_GizmoDrag.HasModel = false;
			}
			g_GizmoDrag.WasUsing = usingNow;
		}
	}

	DrawDemoPicker();
	DrawCurveEditor();
	DrawEditorInspectorWindow();
	// Project tools share the utility column with the Inspector. Draw them last
	// so an opened utility window is interactive rather than hidden underneath.
	DrawProjectWindow();
	if (g_StudioDockTabMigrationPending || g_StudioDockInitialTabSelectionPending)
	{
		// Run after every dockable window has been submitted. Submitting a new
		// window can auto-select its tab, so selecting Studio during layout
		// construction or before Campath Graph is submitted is too early.
		ImGuiWindow *studio = ImGui::FindWindowByName("HLAE Studio");
		ImGuiWindow *graph = ImGui::FindWindowByName("Campath Graph");
		const bool initialLayout = g_StudioDockInitialTabSelectionPending;
		if (studio && graph && studio->DockNode && studio->DockNode == graph->DockNode)
		{
			ImGuiDockNode *node = studio->DockNode;
			// Fresh layouts must always start in Studio. Existing layouts are
			// migrated only when Graph is still the selected tab; preserve every
			// other user-selected tab and their custom dock arrangement.
			if (initialLayout || node->SelectedTabId == graph->TabId)
			{
				node->SelectedTabId = studio->TabId;
				if (node->TabBar)
					node->TabBar->SelectedTabId = node->TabBar->NextSelectedTabId = studio->TabId;
				ImGui::FocusWindow(studio);
				ImGui::MarkIniSettingsDirty();
				ImGuiIO &io = ImGui::GetIO();
				if (io.IniFilename && *io.IniFilename)
					ImGui::SaveIniSettingsToDisk(io.IniFilename);
			}
		}
		g_StudioDockTabMigrationPending = false;
		g_StudioDockInitialTabSelectionPending = false;
	}
	if (g_OverlayDockTabRestorePending)
	{
		bool restoredAny = false;
		for (const OverlayDockTabSelection &selection : g_OverlayDockTabsToRestore)
		{
			ImGuiDockNode *node = ImGui::DockBuilderGetNode(selection.NodeId);
			if (!node)
				continue;
			// Docked windows use a distinct TabId (hash of "#TAB"), not their
			// window ID. FindWindowByID(selection.TabId) can never validate this.
			bool tabStillBelongsToNode = false;
			for (ImGuiWindow *dockedWindow : node->Windows)
			{
				if (dockedWindow && dockedWindow->DockNode == node &&
					dockedWindow->TabId == selection.TabId)
				{
					tabStillBelongsToNode = true;
					break;
				}
			}
			if (!tabStillBelongsToNode)
				continue;
			node->SelectedTabId = selection.TabId;
			if (node->TabBar)
			{
				// NextSelectedTabId is also a focus request in ImGui 1.89.9.
				// Setting it here would reactivate the tab we are trying to show
				// without focus, and NavWindow would select it again next frame.
				node->TabBar->SelectedTabId = selection.TabId;
				node->TabBar->NextSelectedTabId = 0;
			}
			restoredAny = true;
		}
		// Selection and keyboard focus are deliberately separate: restoring a
		// tab must not activate that window or steal focus from the game.
		if (restoredAny)
		{
			// DockNodeUpdateTabBar() may have focused the auto-selected tab
			// earlier in this frame. Selection is already restored above; clear
			// that incidental focus so it cannot override the saved tab next frame.
			ImGui::FocusWindow(nullptr);
			ImGui::MarkIniSettingsDirty();
			ImGuiIO &io = ImGui::GetIO();
			if (io.IniFilename && *io.IniFilename)
				ImGui::SaveIniSettingsToDisk(io.IniFilename);
		}
		g_OverlayDockTabsToRestore.clear();
		g_OverlayDockTabRestorePending = false;
	}
	if (g_GestureStart)
	{
		g_GestureOwner = document.GetId(document.GetActive());
		g_GestureRevision = g_Hook_VClient_RenderView.m_CamPath.GetRevision();
	}
	if (!ImGui::IsMouseDown(0))
	{
		g_GestureStart.reset();
		g_TangentDrag = {};
		g_CancelGesture = false;
	}
	CaptureDemoLibraryOverlaySettings(MakeDemoLibraryOverlayContext());
	HistoryObserve();
	if (!ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(0))
		FinishEdit();
}

} // namespace CameraOverlay
} // namespace AfxHookSource

#include "CameraOverlayDemoEventTrack.h"

#include <imgui.h>
#include <shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace AfxHookSource
{
namespace CameraOverlay
{

void DrawDemoEventTimelineTrack(const advancedfx::DemoTimeline::Index &index,
	const std::vector<std::size_t> &filtered, DemoEventTimelineContext context,
	int visibleStart, int visibleEnd)
{
	if (!ImGui::BeginNeoTimelineEx("Demo events", nullptr, ImGuiNeoTimelineFlags_None))
		return;

	ImGui::FrameIndexType mouseTick = 0;
	ImGui::GetNeoSequencerMouseFrame(&mouseTick, ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

	const int buckets = (std::max)(1, (std::min)(2000, int(ImGui::GetContentRegionAvail().x)));
	auto bucket = [&](int tick) {
		return int((int64_t(tick) - visibleStart) * buckets /
			(std::max)(int64_t(1), int64_t(visibleEnd) - visibleStart + 1));
	};

	static const ImU32 colors[] = {
		IM_COL32(255, 100, 90, 255),   // Death
		IM_COL32(100, 180, 255, 255), // Round
		IM_COL32(255, 190, 60, 255),  // Objective
		IM_COL32(120, 210, 160, 255), // Player
		IM_COL32(195, 145, 255, 255), // Building
		IM_COL32(255, 85, 65, 255),   // Combat
		IM_COL32(75, 210, 175, 255),  // Support
		IM_COL32(85, 145, 255, 255),  // Movement
		IM_COL32(245, 190, 75, 255)   // Special
	};

	int previous = -1;
	int64_t nearest = INT64_MAX;
	auto first = std::lower_bound(filtered.begin(), filtered.end(), visibleStart,
		[&](std::size_t i, int tick) { return index.Events[i].Tick < tick; });
	for (auto it = first; it != filtered.end(); ++it)
	{
		const auto &event = index.Events[*it];
		if (event.Tick > visibleEnd)
			break;
		const int pixel = bucket(event.Tick);
		if (pixel == previous)
			continue;
		previous = pixel;

		bool hovered = false;
		const int64_t distance = std::abs(int64_t(event.Tick) - mouseTick);
		const std::string displaySummary = advancedfx::DemoTimeline::DisplaySummary(event);
		if (ImGui::NeoTimelineSpan(event.Tick, event.Tick, colors[int(event.Kind)],
			displaySummary.c_str(), &hovered) && distance < nearest)
		{
			nearest = distance;
			context.SelectedTick = event.Tick;
			context.FocusEvents = true;
			ImGui::NeoCancelSelection();
		}
		if (hovered && distance < nearest && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
		{
			nearest = distance;
			context.ContextTick = event.Tick;
			context.ContextEvent = true;
			context.MarkerContext = true;
			context.SelectedTick = event.Tick;
			context.FocusEvents = true;
		}
	}

	ImGui::EndNeoTimeLine();
}

} // namespace CameraOverlay
} // namespace AfxHookSource

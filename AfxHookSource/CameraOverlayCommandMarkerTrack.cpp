#include "CameraOverlayCommandMarkerTrack.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <shared/CommandSystem.h>
#include <shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h>

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace AfxHookSource
{
namespace CameraOverlay
{

void CommandMarkerTimelineTrack::Cancel()
{
	if (!m_DragCommand)
		return;
	m_DragCommand = 0;
	if (ImGui::GetCurrentContext())
		ImGui::ClearActiveID();
}

void CommandMarkerTimelineTrack::Draw(CommandSystem &commands, CommandMarkerTimelineContext context,
	int visibleStart, int visibleEnd, int mouseTick, bool haveMouseTick)
{
	const int buckets = (std::max)(1, (std::min)(2000, int(ImGui::GetContentRegionAvail().x)));
	auto bucket = [&](int tick) {
		return int((int64_t(tick) - visibleStart) * buckets /
			(std::max)(int64_t(1), int64_t(visibleEnd) - visibleStart + 1));
	};

	if (ImGui::BeginNeoTimelineEx("Commands", nullptr, ImGuiNeoTimelineFlags_None))
	{
		int previous = -1;
		int64_t nearest = INT64_MAX;
		for (const auto &marker : commands.GetTickMarkers())
		{
			if (marker.Tick < visibleStart || marker.Tick > visibleEnd)
				continue;
			const int pixel = bucket(marker.Tick);
			if (pixel == previous)
				continue;
			previous = pixel;

			std::string label = marker.Name.empty() ? "Command" : marker.Name;
			label += marker.Enabled ? "" : " [disabled]";
			bool hovered = false;
			const int64_t distance = std::abs(int64_t(marker.Tick) - mouseTick);
			if (ImGui::NeoTimelineSpan(marker.Tick, marker.Tick,
				marker.Id == context.SelectedCommand ? IM_COL32(255, 230, 110, 255)
				: marker.Enabled ? IM_COL32(190, 130, 255, 255)
				: IM_COL32(100, 100, 100, 255),
				label.c_str(), &hovered) && distance < nearest)
			{
				nearest = distance;
				context.SelectedCommand = marker.Id;
				m_DragCommand = marker.Id;
				m_DragCommandTick = marker.Tick;
				m_DragMouseTick = mouseTick;
				context.FocusCommands = true;
				ImGui::NeoCancelSelection();
			}
			if (hovered && distance < nearest && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
			{
				nearest = distance;
				context.ContextTick = marker.Tick;
				context.ContextEvent = false;
				context.MarkerContext = true;
				context.SelectedCommand = marker.Id;
				context.FocusCommands = true;
			}
		}

		if (m_DragCommand)
		{
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
				!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
				m_DragCommand = 0;
			else
			{
				const auto &markers = commands.GetTickMarkers();
				auto marker = std::find_if(markers.begin(), markers.end(), [&](const auto &value) {
					return value.Id == m_DragCommand;
				});
				if (marker == markers.end())
					m_DragCommand = 0;
				else
				{
					auto moved = *marker;
					moved.Tick = int(std::clamp(int64_t(m_DragCommandTick) + mouseTick - m_DragMouseTick,
						int64_t(0), int64_t(INT_MAX)));
					if (haveMouseTick && moved.Tick != marker->Tick)
						commands.SetTickMarker(moved);
				}
				ImGui::NeoCancelSelection();
			}
		}
		ImGui::EndNeoTimeLine();
	}
}

} // namespace CameraOverlay
} // namespace AfxHookSource

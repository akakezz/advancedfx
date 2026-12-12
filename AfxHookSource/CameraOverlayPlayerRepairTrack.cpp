#include "CameraOverlayPlayerRepairTrack.h"

#include <shared/PlayerRepair.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <string>

namespace AfxHookSource
{
namespace CameraOverlay
{

void PlayerRepairTimelineTrack::UpdateReports(const advancedfx::PlayerRepair &model)
{
	if (m_ReportRevision == model.Revision() && m_ReportBridge == model.MaxBridgeTicks)
		return;

	m_ReportRevision = model.Revision();
	m_ReportBridge = model.MaxBridgeTicks;
	m_RangeReports.clear();
	m_RangeReady.clear();

	for (const auto &range : model.GetEdits().Ranges)
	{
		std::array<double, 5> values{};
		std::string reason;
		const unsigned ready = model.Evaluate(range.First, values, &reason) & range.Mask;
		m_RangeReady.push_back(ready);
		if (ready == range.Mask)
			m_RangeReports.push_back(
				"Ready: reconstruction available. Compare repaired to replay and apply.");
		else
			m_RangeReports.push_back(std::string(ready ? "Partly blocked: " : "Blocked: ") + reason);
	}
}

void PlayerRepairTimelineTrack::Draw(const advancedfx::PlayerRepair &model, int visibleStart, int visibleEnd,
	int &first, int &last, int &tick, bool &follow)
{
	UpdateReports(model);

	std::string label = "Player repair";
	if (!model.Player.empty())
		label += ": " + model.Player;
	if (!ImGui::BeginNeoTimelineEx(label.c_str(), nullptr, ImGuiNeoTimelineFlags_None))
		return;

	const ImGuiID dragId = ImGui::GetID("player_repair_range_drag");
	ImGui::FrameIndexType timelineTick;
	if (ImGui::GetNeoTimelineMouseFrame(&timelineTick))
	{
		if (ImGui::IsMouseClicked(0))
		{
			m_Drag = true;
			m_DragMoved = false;
			m_DragMouseX = ImGui::GetIO().MousePos.x;
			m_DragStart = timelineTick;
			first = last = timelineTick;
			follow = false;
		}
		if (m_Drag && ImGui::IsMouseDown(0))
		{
			m_DragMoved |= std::abs(ImGui::GetIO().MousePos.x - m_DragMouseX) > 3;
			if (m_DragMoved)
			{
				first = (std::min)(m_DragStart, int(timelineTick));
				last = (std::max)(m_DragStart, int(timelineTick));
				tick = timelineTick;
			}
			ImGui::NeoCancelSelection();
		}
	}

	if (!ImGui::IsMouseDown(0))
	{
		m_Drag = false;
		if (ImGui::GetActiveID() == dragId)
			ImGui::ClearActiveID();
	}

	for (size_t i = 0; i < model.GetEdits().Ranges.size(); ++i)
	{
		const auto &range = model.GetEdits().Ranges[i];
		const bool ready = m_RangeReady[i] == range.Mask;
		ImGui::NeoTimelineSpan(range.First, range.Last,
			ready ? IM_COL32(255, 100, 80, 150) : IM_COL32(255, 190, 50, 190),
			m_RangeReports[i].c_str());
	}

	if (m_Drag)
		ImGui::NeoTimelineSpan(first, last, IM_COL32(255, 220, 80, 140), "Repair selection");

	for (int cut : model.GetEdits().Cuts)
		if (cut >= visibleStart && cut <= visibleEnd)
			ImGui::NeoTimelineSpan(cut, cut, IM_COL32(255, 80, 255, 255),
				"Do not interpolate across this tick");

	const int width = (std::max)(1, int(ImGui::GetContentRegionAvail().x));
	for (auto sample = model.Samples().lower_bound(visibleStart);
		sample != model.Samples().end() && sample->first <= visibleEnd;)
	{
		const int pixel =
			int((int64_t(sample->first) - visibleStart) * width / (int64_t(visibleEnd) - visibleStart + 1));
		if (ImGui::NeoTimelineSpan(sample->first, sample->first, IM_COL32(110, 210, 255, 255),
			"Original player sample"))
		{
			m_Drag = true;
			m_DragStart = sample->first;
			m_DragMouseX = ImGui::GetIO().MousePos.x;
			m_DragMoved = false;
			tick = sample->first;
			first = last = sample->first;
			follow = false;
		}

		const int64_t span = int64_t(visibleEnd) - visibleStart + 1;
		const int64_t next = int64_t(visibleStart) + ((int64_t(pixel) + 1) * span + width - 1) / width;
		const int64_t target = (std::max)(int64_t(sample->first) + 1, next);
		if (target > INT_MAX)
			break;
		sample = model.Samples().lower_bound(int(target));
	}

	if (m_Drag)
	{
		if (ImGui::GetActiveID() != dragId)
		{
			ImGui::SetActiveID(dragId, ImGui::GetCurrentWindow());
			ImGui::FocusWindow(ImGui::GetCurrentWindow());
		}
		ImGui::KeepAliveID(dragId);
	}

	ImGui::EndNeoTimeLine();
}

} // namespace CameraOverlay
} // namespace AfxHookSource

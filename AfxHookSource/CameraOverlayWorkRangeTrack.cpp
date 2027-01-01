#include "CameraOverlayWorkRangeTrack.h"

#include <imgui.h>
#include <shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace AfxHookSource
{
namespace CameraOverlay
{

void WorkRangeTimelineTrack::Draw(int total, int &inTick, int &outTick, bool editable)
{
	if (!ImGui::BeginNeoTimelineEx("Work range", nullptr, ImGuiNeoTimelineFlags_None))
		return;

	int mouse = 0;
	const bool haveMouse =
		ImGui::GetNeoSequencerMouseFrame(&mouse, ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
	if (m_Edge != Edge::None)
	{
		if (!editable || m_StartIn != inTick || m_StartOut != outTick ||
			ImGui::IsKeyPressed(ImGuiKey_Escape))
		{
			m_Edge = Edge::None;
		}
		else if (ImGui::IsMouseReleased(0))
		{
			if (m_Edge == Edge::In)
				inTick = m_Pending;
			else
				outTick = m_Pending;
			m_Edge = Edge::None;
		}
		else if (!ImGui::IsMouseDown(0))
		{
			m_Edge = Edge::None;
		}
		else if (haveMouse)
		{
			const int base = m_Edge == Edge::In ? m_StartIn : m_StartOut;
			const int low = m_Edge == Edge::Out && m_StartIn >= 0 ? m_StartIn + 1 : 0;
			const int high = m_Edge == Edge::In && m_StartOut >= 0 ? m_StartOut - 1 : total;
			if (low <= high)
				m_Pending = int(std::clamp(std::int64_t(base) + mouse - m_MouseStart,
					std::int64_t(low), std::int64_t(high)));
			ImGui::NeoCancelSelection();
		}
	}

	const int in = m_Edge == Edge::In ? m_Pending : inTick;
	const int out = m_Edge == Edge::Out ? m_Pending : outTick;

	// A completely unset row should explain its purpose instead of looking
	// like an accidental empty track. Keep the hint inert so the existing
	// Set In / Set Out controls remain the only empty-state actions.
	if (total > 0 && !(in >= 0 && out > in))
	{
		const char *caption =
			in < 0 && out < 0 ? "No work range selected. Set In and Set Out above."
			: in >= 0 && out < 0 ? "In is set. Set Out above to complete the range."
			: in < 0 && out >= 0 ? "Out is set. Set In above to complete the range."
			: "In must be before Out.";
		ImGui::NeoTimelineSpan(0, total, IM_COL32(115, 120, 130, 32),
			caption, nullptr, true, false, -1, false, false);
	}
	if (in >= 0 && out > in)
		ImGui::NeoTimelineSpan(in, out, IM_COL32(80, 180, 165, 100),
			"Selected range", nullptr, true, false, -1, false, false);

	bool inHovered = false, outHovered = false;
	if (in >= 0)
		ImGui::NeoTimelineSpan(in, in, IM_COL32(100, 235, 170, 255),
			"In (drag to edit)", &inHovered, false, false, -1, false, editable);
	if (out >= 0)
		ImGui::NeoTimelineSpan(out, out, IM_COL32(255, 185, 85, 255),
			"Out (drag to edit)", &outHovered, false, false, -1, false, editable);

	if (m_Edge == Edge::None && editable && haveMouse && ImGui::IsMouseClicked(0) &&
		(inHovered || outHovered))
	{
		m_Edge = inHovered && (!outHovered || std::abs(mouse - in) <= std::abs(mouse - out))
			? Edge::In : Edge::Out;
		m_StartIn = inTick;
		m_StartOut = outTick;
		m_MouseStart = mouse;
		m_Pending = m_Edge == Edge::In ? m_StartIn : m_StartOut;
		ImGui::NeoCancelSelection();
	}

	ImGui::EndNeoTimeLine();
}

} // namespace CameraOverlay
} // namespace AfxHookSource

#pragma once

namespace AfxHookSource
{
namespace CameraOverlay
{

// Owns only the Work range row's In/Out drag gesture. The selected ticks and
// editability policy remain owned by the containing Sequencer.
class WorkRangeTimelineTrack
{
public:
	void Draw(int total, int &inTick, int &outTick, bool editable);

private:
	enum class Edge
	{
		None,
		In,
		Out
	};

	Edge m_Edge = Edge::None;
	int m_StartIn = -1;
	int m_StartOut = -1;
	int m_Pending = -1;
	int m_MouseStart = 0;
};

} // namespace CameraOverlay
} // namespace AfxHookSource

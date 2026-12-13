#pragma once

#include <cstdint>

class CommandSystem;

namespace AfxHookSource
{
namespace CameraOverlay
{

// Selection/context state remains owned by SequencerTimeline. The track
// owns only its transient pointer-drag gesture.
struct CommandMarkerTimelineContext
{
	// Match CommandSystem::TickMarker::Id exactly (unsigned long long on all targets).
	unsigned long long &SelectedCommand;
	int &ContextTick;
	bool &ContextEvent;
	bool &MarkerContext;
	bool &FocusCommands;
};

class CommandMarkerTimelineTrack
{
public:
	void Draw(CommandSystem &commands, CommandMarkerTimelineContext context,
		int visibleStart, int visibleEnd, int mouseTick, bool haveMouseTick);
	void Cancel();
	bool IsDragging(std::uint64_t id) const { return m_DragCommand == id; }

private:
	std::uint64_t m_DragCommand = 0;
	int m_DragCommandTick = 0;
	int m_DragMouseTick = 0;
};

} // namespace CameraOverlay
} // namespace AfxHookSource

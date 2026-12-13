#pragma once

#include <shared/DemoTimeline.h>

#include <cstddef>
#include <vector>

namespace AfxHookSource
{
namespace CameraOverlay
{

// The Sequencer owns indexed events, filtering and the selected event/context.
// This row only draws visible event markers and reports pointer selection.
struct DemoEventTimelineContext
{
	int &SelectedTick;
	bool &FocusEvents;
	int &ContextTick;
	bool &ContextEvent;
	bool &MarkerContext;
};

void DrawDemoEventTimelineTrack(const advancedfx::DemoTimeline::Index &index,
	const std::vector<std::size_t> &filtered, DemoEventTimelineContext context,
	int visibleStart, int visibleEnd, int mouseTick);

} // namespace CameraOverlay
} // namespace AfxHookSource

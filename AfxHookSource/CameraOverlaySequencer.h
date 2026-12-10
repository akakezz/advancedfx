#pragma once

#include "CameraOverlayDemoLibraryContext.h"

namespace AfxHookSource
{
namespace CameraOverlay
{

// Sequencer-owned state and non-UI indexing/filter operations.
SequencerTimeline &GetSequencerTimeline();
void StartTimelineIndex(const std::filesystem::path &file);
void AutoIndexRequestedDemo(const DemoLibraryOverlayContext &context);
void PollTimelineIndex();
bool TimelineMatchesDemo(const DemoLibraryOverlayContext &context);
void FilterTimelineEvents();
int EventSeekTick(int tick);

} // namespace CameraOverlay
} // namespace AfxHookSource

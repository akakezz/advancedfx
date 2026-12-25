#pragma once

// Read-only playback telemetry; this does not modify engine state or intercept network messages.
void Scrub001Observer_OnEngineFrame(bool playing, int demoTick, int totalTicks, bool paused, bool skipping);

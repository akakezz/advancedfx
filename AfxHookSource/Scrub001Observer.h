#pragma once

// Read-only TF2 client-frame and playback telemetry; no engine state is modified.
void Scrub001Observer_OnEngineFrame(bool playing, int demoTick, int totalTicks, bool paused, bool skipping);
void Scrub001Observer_OnClientFrameStage();

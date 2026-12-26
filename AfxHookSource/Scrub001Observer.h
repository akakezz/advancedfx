#pragma once

// Read-only TF2 client-frame and playback telemetry; no engine state is modified.
void Scrub001Observer_OnEngineFrame(bool playing, int demoTick, int totalTicks, bool paused, bool skipping);
void Scrub001Observer_OnClientFrameStage();

// True only when an expected TF2 client vtable entry is still the original
// function or is the corresponding HLAE hook with that original saved.
bool Scrub001_IsKnownTf2ClientHook(unsigned slot, const void *liveEntry, const void *expectedEntry);

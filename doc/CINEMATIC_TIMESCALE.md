# HLAE-owned global demo timescale (TF2 / TF2C experiment)

The actual demo playback scale is owned by HLAE. HLAE stores it in an atomic controller and detours the verified ordinary-demo scale getter; while enabled, that getter returns HLAE's value instead of reading the engine's Replay/demo-timescale field. HLAE does not call Replay-player functions or use the native `demo_timescale` command to change the active scale.

The engine still performs simulation stepping, channel allocation, resampling and mixing. HLAE supplies the scale consumed by the fixed-frame and per-channel pitch paths. During movie capture, HLAE also hooks the verified audio-clock setter at its verified host-timing callsite and substitutes the fixed output-frame interval derived from `host_framerate`. This separates output sample scheduling from demo simulation speed; the engine still performs the actual sample mixing and WAV writing.

## Usage

Load and play an ordinary TF2 or TF2C demo, then run `mirv_timescale enable`. HLAE seeds its controller from the verified ordinary-player scale field (without calling the native getter). Set the playback scale with `mirv_timescale <0 or 0.05..8>`; `0` freezes simulation and requests zero pitch. Changes to the HLAE-owned scale are atomic and are allowed during recording. Enable/disable transitions must happen on the engine frame thread outside recording. When disabling, HLAE copies its final scale back to the verified ordinary-player field before restoring the stock timing/mixer branches, preventing a scale jump. The getter detour remains installed in pass-through mode until process exit.

Capture FPS and `host_framerate` remain independent of demo speed. The controller does not seek or resume the demo. Existing HLAE sequencer and seek controls use the controller when active, while falling back to the native command for sessions where the controller is disabled.

## Engine integration

The runtime verifies the engine PE identity, instruction windows, ordinary demo player vtable, scale getter, and patched branch bytes before changing executable memory. The getter detour is installed once and remains pass-through while disabled; the controller's enabled state and scale are atomic because the getter can be reached from the asynchronous sound mixer thread. Detours updates the extant process threads during installation. A build or layout mismatch is rejected without patching timing/mixer branches.

The fixed-frame and mixer patches bypass only the native Replay-identity guards so the ordinary demo uses those existing engine paths. The HLAE getter replaces the timescale source. The audio-clock detour changes only the simulation-step argument at the verified movie callsite; the engine's audio system still owns the clock state, channel allocation, channel sample positions, resampling, mixing and WAV writing.

## Supported engine layouts

Known layouts and byte-level verification live in `shared/CinematicTimeBuilds.h`. The current experimental target is TF2 x64 (Dec 15 2026 layout) and TF2C x64 (signature-discovered layout; PE timestamp `0x6b170455`, image size `0x802000`). Older verified TF2 layouts remain in the table. The read-only `mirv_timescale scan` diagnostic remains available for comparing timing/mixer instruction patterns; it does not install hooks or modify memory.

## Recording and audio validation

The scale getter is shared by the fixed-frame timing and per-channel pitch paths, so both consume the same HLAE scale. During movie capture, the audio-clock hook substitutes the verified fixed output-frame interval, not the simulation or wall-clock `realStep`. The alternate-`realStep` experiment is deliberately not used because it caused hard recording freezes.

In-game validation is still required for audio muting/pitch at 0, 0.5x, 1x and higher playback scales; WAV duration and synchronization against video at those scales; recording with both material queue modes and with/without Scene Cache; pause/resume, seeks, work-range playback, and demo changes while enabled; and switching the controller off to confirm native playback is restored.

The output-frame clock policy is implemented, but the previous WAV-duration regression is not claimed fixed until an in-game recording confirms the resulting WAV duration and synchronization against video. The implementation deliberately uses the verified fixed output interval rather than substituting the engine's `realStep`, which caused the earlier hard-freeze regression.

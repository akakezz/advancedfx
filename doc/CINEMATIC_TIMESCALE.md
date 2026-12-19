# HLAE-owned global demo timescale (TF2 / TF2C experiment)

The actual demo playback scale is owned by HLAE. HLAE stores it in an atomic controller and detours the verified ordinary-demo scale getter; while enabled, that getter returns HLAE's value instead of reading the engine's Replay/demo-timescale field. HLAE does not call Replay-player functions or use the native `demo_timescale` command to change the active scale.

The engine still performs simulation stepping, channel allocation, resampling and mixing. HLAE supplies the scale consumed by the fixed-frame and per-channel pitch paths. During movie capture, HLAE hooks the verified audio-clock setter at the verified host-timing callsite and substitutes the fixed output-frame interval derived from `host_framerate` into the setter's **second float argument** (the host/simulation frame duration). The first, real-time frame-marker argument is left unchanged. The audio recording path advances its WAV sample clock from the host frame duration, so this keeps sample scheduling tied to output frames while demo simulation and per-channel pitch follow the HLAE scale; the engine still performs the actual sample mixing and WAV writing.

## Usage

Load and play an ordinary TF2 or TF2C demo, then run `mirv_timescale enable`. HLAE seeds its controller from the verified ordinary-player scale field (without calling the native getter). Set the playback scale with `mirv_timescale <0 or 0.05..8>`; `0` freezes simulation and requests zero pitch. Changes to the HLAE-owned scale are atomic and are allowed during recording. Enable/disable transitions must happen on the engine frame thread outside recording. When disabling, HLAE copies its final scale back to the verified ordinary-player field before restoring the stock timing/mixer branches, preventing a scale jump. The getter detour remains installed in pass-through mode until process exit.

Capture FPS and `host_framerate` remain independent of demo speed. The controller does not seek or resume the demo. Existing HLAE sequencer and seek controls use the controller when active, while falling back to the native command for sessions where the controller is disabled.

## Engine integration

The runtime verifies the engine PE identity, instruction windows, ordinary demo player vtable, scale getter, and patched branch bytes before changing executable memory. The getter detour is installed once and remains pass-through while disabled; the controller's enabled state and scale are atomic because the getter can be reached from the asynchronous sound mixer thread. Detours updates the extant process threads during installation. A build or layout mismatch is rejected without patching timing/mixer branches.

The fixed-frame and mixer patches bypass only the native Replay-identity guards so the ordinary demo uses those existing engine paths. The HLAE getter replaces the timescale source. The verified caller invokes the audio setter as `SetSoundFrametime(dt, host_frametime)`: HLAE preserves the first real-time `dt` argument and overrides only the second host-frame-duration argument during movie capture. The engine's movie WAV path uses that host-frame duration to advance its sample clock; the audio system still owns channel allocation, channel sample positions, resampling, mixing and WAV writing.

## Supported engine layouts

Known layouts and byte-level verification live in `shared/CinematicTimeBuilds.h`. The current experimental target is TF2 x64 (Dec 15 2026 layout) and TF2C x64 (signature-discovered layout; PE timestamp `0x6b170455`, image size `0x802000`). Older verified TF2 layouts remain in the table. The read-only `mirv_timescale scan` diagnostic remains available for comparing timing/mixer instruction patterns; it does not install hooks or modify memory.

## Recording and audio validation

The scale getter is shared by the fixed-frame timing and per-channel pitch paths, so both consume the same HLAE scale. During movie capture, the audio-clock hook substitutes the fixed output-frame interval into the second (host-frame-duration) argument and leaves the first real-time frame-marker argument untouched. This is separate from the earlier hard-freeze experiment, which incorrectly redirected the real-time value into the frame-duration argument.

In-game validation is still required for audio muting/pitch at 0, 0.5x, 1x and higher playback scales; WAV duration and synchronization against video at those scales; recording with both material queue modes and with/without Scene Cache; pause/resume, seeks, work-range playback, and demo changes while enabled; and switching the controller off to confirm native playback is restored.

The output-frame interval is applied to the verified host-frame-duration argument used by the movie WAV sample clock; the real-time frame-marker argument remains untouched. `mirv_timescale status` also reports total audio-hook calls and calls that matched the verified movie/demo conditions, so a retest can distinguish a hook/callsite miss from a problem downstream in mixing or WAV output. The WAV-duration and synchronization regression is not claimed fixed until an in-game recording confirms the result.

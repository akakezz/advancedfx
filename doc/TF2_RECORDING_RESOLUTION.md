# Native recording resolution and fitted preview (TF2)

The Recording tab can request arbitrary engine-native windowed video modes
within the supported size range and current GPU texture limits. The feature
is opt-in and session-local. It does not rescale captured video.

## Workflow

Start TF2 in windowed mode, load a demo, and stop recording. Under
Recording > Recording resolution choose a preset or enter width and height.
Leave Fit preview to monitor enabled and click Apply resolution. Wait for
the status to confirm the resolution. The native render and capture surface
must both report the requested dimensions. The preview is fitted inside the
work area of the monitor that contained the original game window; window
borders and aspect ratio are accounted for. Start recording only when ready.
Restore original resolution restores the initial mode and attempts to restore
the initial window rectangle. Apply a custom mode once per managed session;
the Apply controls stay disabled until the original mode is restored. Use
Refit preview to fit the active mode again without reapplying it. Restore the
original resolution before selecting and applying a different custom mode.
Resolution changes are disabled during capture.

Console equivalents:

    mirv_resolution apply 3840 2160 1
    mirv_resolution status
    mirv_resolution restore

The final argument is 1 for fitted preview or 0 for a native-size window.
If the resolution is rejected or the preview fails to fit, stop recording,
restore the original resolution, or retry without fit. Use the console if
the enlarged window extends beyond the monitor. Fullscreen is not supported.
The GPU maximum is not a guarantee of available memory or encoder support.
Choose an FFmpeg profile compatible with the output dimensions; the
capture dimensions may exceed hardware encoder limits.

## Implementation

Inspired by the video-mode registration technique documented and demonstrated
by jooonior/SourceRes (https://github.com/jooonior/SourceRes). The
implementation here is independent and uses the public Source SDK 2013
IGameUIFuncs005 GetVideoModes and vmode_s layout. The actual array capacity
is not exposed by the interface; current TF2 returned non-mode data after
the reported list. No entries outside the reported count are accessed.
Instead, an existing non-current, non-original video mode (never index
zero) is temporarily replaced in place. The entry's original dimensions,
bits and refresh rate are saved. The engine's count and other entries
are unchanged. The list is re-queried to verify the substitution. Restore
the original resolution before selecting a different custom size.
After the original resolution is confirmed, the saved entry is restored
only if the pointer, count and custom value still match. If the list was
rebuilt or changed, restart TF2 rather than overwriting unknown memory.
No SourceRes plugin or source file is bundled.

The engine applies mat_setvideomode in windowed mode. HLAE waits for a
successful Direct3D present and exact engine/backbuffer/capture dimensions
before enabling recording. Fit mode changes only the physical client
window, suppressing the synchronous HLAE-owned WM_SIZE notification.
The game continues rendering into its native-size backbuffer. Fitted
presentation copies/downsamples that image into a separate preview-sized
swap chain, then presents the smaller surface. This preview path is used
whether the HLAE overlay is visible or hidden; the overlay is drawn onto
the preview surface only when requested. Neither the capture node nor the
recording encoder receives the preview-sized surface. A second successful
present must confirm the requested native dimensions after fitting.

If the engine shrinks its native mode after fitting, recording stays
blocked instead of silently accepting the smaller capture. Mode changes
through this feature are disallowed during recording, and a detected
unexpected dimension change requests a recording stop.

Portable tests cover mode insertion, bounds, aspect fitting and exact surface
matching; headless overlay tests compile the controls. A user runtime smoke
test on 2026-12-12 included window-resolution checks in TF2/TF2C, with no
failure reported. This is useful in-game evidence, but it is not a full
hardware matrix: GPU reset/device loss, window recreation, DPI changes,
monitor moves and every separate-pass output combination still require
targeted testing.

## Ultrawide fitting and native preview UI

The preview fit validates the actual outer window against the original monitor's work area and checks the client aspect ratio to within integer pixel rounding. A bounded retry handles subsequent engine-driven window resizing; use `mirv_resolution refit` (or Refit preview in the Recording tab) to retry without changing the engine mode. If the exact render/capture mode was not accepted, refit is refused.

In fit mode, the live preview uses an additional preview-sized D3D9 swap chain even when the HLAE overlay is hidden. The native game backbuffer is copied/downsampled to it with linear filtering, resolving MSAA if necessary. When the HLAE overlay or preview HUD is visible, ImGui renders onto that preview surface in preview pixel coordinates before presentation; otherwise the scaled game image is presented without an overlay draw. The original render target, depth, viewport and scissor are restored when the overlay is drawn. The capture pipeline continues using the native game surfaces, so this does not change recorded dimensions. Unsupported drivers, non-default PresentEx flags or a failed copy use the original windowed presentation path. Resources are released on reset, shutdown or when fit mode ends. The status command reports whether preview-sized presentation or the fallback is active.
The 2026-12-12 resolution smoke test predates the always-on fitted-preview
presentation change and does not establish that this path behaves identically
on every driver or display configuration. Verify the active preview path and
fallback on the target system.

## Native HUD layout in fitted preview

Source's engine UI simulation uses the physical client rectangle to set
its viewport, which can leave HUD panels clipped to the smaller preview.
The engine.dll and shaderapidx9.dll GetClientRect import hooks report the
verified native dimensions only for the managed fitted window. Other
windows, normal modes, minimized windows, invalid surfaces and HLAE's own
Win32 calls retain actual client bounds. No mouse coordinate or input
queue hooks are added. Native game UI interaction remains a known
limitation. Resolution changes may disrupt loaded demos; the separate
editing/recording toggle has been removed. Status reports the count of
native client-size overrides for diagnostics. The recorded resolution smoke
test did not close the separate native-HUD layout limitation; verify HUD
panels and interaction explicitly on the intended Windows setup.

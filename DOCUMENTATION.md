# Additional TF2 commands and feature guides

This page collects the main fork-specific commands and documentation. Enter
commands in the game console while viewing a demo unless a section says
otherwise. For general HLAE commands, see the
[official wiki](https://github.com/advancedfx/advancedfx/wiki).

## Entity information

```text
mirv_listplayers
mirv_listentities sort=distance
mirv_listbones 5
```

`mirv_listplayers` lists player names and entity indices.
`mirv_listentities` lists active entities, optionally sorted by distance.
Replace `5` in `mirv_listbones 5` with the index of an entity to list its
bones.

To display entity indices in the game view:

```text
mirv_drawentities enabled 1
mirv_drawentities filter projectiles 0
mirv_drawentities size 32
mirv_drawentities enabled 0
```

The `filter` command enables (`1`) or disables (`0`) a category. Categories
include `players`, `projectiles`, `weapons`, `cosmetics` and `other`.
Use `mirv_drawentities` without arguments for the remaining settings,
including colors and label stacking.

**Note:** Entity labels are part of the rendered picture and will appear in
recordings. Disable them before recording if they are not wanted.

## Camera attachment and preview

First find an entity index using `mirv_listplayers` or
`mirv_listentities`.

```text
mirv_cam attach 5
mirv_cam attach 5 bip_head
mirv_cam attachMode entity
mirv_cam attach clear
```

`mirv_cam attach` uses an entity or a bone as the camera source. Replace
`5` with an entity index and `bip_head` with a bone name or part of its
name (or use a bone index). `attachMode` accepts `bone`, `entity` or
`aligned` to control orientation when using a bone.

To capture a camera position relative to the attached target:

```text
mirv_cam attach 5
mirv_input camera
mirv_cam attach capture
mirv_input end
```

Position the free camera as desired before running
`mirv_cam attach capture`. The camera will then follow the target with the
captured framing.

## POV demo spectating

In a TF2 or TF2C POV demo, spectate a recorded player without creating an HLAE
camera attachment:

```text
mirv_pov 5
mirv_pov mode first
mirv_pov mode third
mirv_pov debug
mirv_pov off
```

Replace `5` with the player's current entity index. First-person uses the
native in-eye observer view; third-person uses the target-aligned native chase
view. `off` returns to the recorded player's view. The feature depends on
recorded entity and observer data being available; `debug` reports the angle
hook and current observer state.

The Cinematic Camera guide also documents the Observing tab, which invokes
this command when selecting a player in a POV demo.

## Entity labels and free-camera controls

```text
mirv_input camera ignoreTimescale 1
mirv_input camera uiCursor 1
```

`ignoreTimescale 1` makes free-camera movement independent of demo playback
speed (enabled by default). `uiCursor 1` allows interaction with visible game
UI, such as the Demo UI, without leaving freecam. Use `0` to disable either
option.

While in freecam, **Escape** opens the game menu and **Shift+Escape** exits
freecam.

## Native recording resolution

```text
mirv_resolution apply 3840 2160 1
mirv_resolution status
mirv_resolution refit
mirv_resolution restore
```

The last argument to `apply` is `1` for a fitted preview or `0` for a
native-size window. This feature is windowed-mode only and is disabled while
recording. See [Native recording resolution](doc/TF2_RECORDING_RESOLUTION.md)
for its implementation and limitations.

## Scene Cache

```text
mirv_cache record 1
mirv_cache preview 1
mirv_cache goto 90000
mirv_cache step -1
```

These commands control bounded Scene Cache capture and cached-preview
navigation. Cached scrubbing does not seek the actual demo; use the explicit
Sequencer action when a live demo seek is intended. See the
[Cinematic Camera guide](doc/CINEMATIC_CAMERA.md).

## Feature guides

| Guide | Contents |
| --- | --- |
| [Overlay workspaces](doc/OVERLAY_WORKSPACES.md) | Current HLAE Studio navigation, editor inspectors, Demo Library, Playback Tools and Capture |
| [Cinematic Camera](doc/CINEMATIC_CAMERA.md) | Overlay, Sequencer, camera authoring, Scene Cache, recording and POV workflows |
| [Demo Library search and taxonomy](doc/DEMO_LIBRARY_SEARCH.md) | Event categories, filters, gameplay moments, indexing, search and persistent workspace |
| [Native demo bookmarks](doc/DEMO_BOOKMARKS.md) | TF2 bookmark files, safe editing and Sequencer pins |
| [Collections and curated moments](doc/DEMO_COLLECTIONS.md) | Persistent demo/moment references, ratings, notes and relinking |
| [Cinematic timescale](doc/CINEMATIC_TIMESCALE.md) | Exact-build-gated TF2 playback-speed control |
| [TF2 recording resolution](doc/TF2_RECORDING_RESOLUTION.md) | Native window resolution and fitted preview |
| [Separate-pass compositing](doc/TF2_PASS_COMPOSITING.md) | Current isolate behavior and compositing limits |
| [GPU screen capture](doc/GPU_SCREEN_CAPTURE.md) | Experimental D3D9Ex/D3D11 capture backend |
| [Sampler performance](doc/SAMPLER_PERFORMANCE.md) | CPU sampler, capture timings and performance tests |

For development, see [Fork development architecture](FORK_DEVELOPMENT.md),
[Building](BUILDING.md), and the [fork feature regression test guide](tests/fork_features/README.md).

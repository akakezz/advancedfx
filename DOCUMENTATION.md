# Documentation

This page is the starting point for the features added or expanded by this fork. For general HLAE commands and workflows, see the [official HLAE wiki](https://github.com/advancedfx/advancedfx/wiki).

## User guides

| Guide | Contents |
| --- | --- |
| [HLAE Studio workspaces](doc/OVERLAY_WORKSPACES.md) | The Studio layout, Editor, Demo Library, Playback Tools and Capture workspaces |
| [Camera editing and Sequencing](doc/CINEMATIC_CAMERA.md) | Camera paths, rigs, keyframes, curve editing, clips, Scene Cache, projects and recording workflows |
| [Demo Library search](doc/DEMO_LIBRARY_SEARCH.md) | Event categories, filters, gameplay moments, indexing and search |
| [Native demo bookmarks](doc/DEMO_BOOKMARKS.md) | TF2 bookmark files, editing, synchronization and Sequencer markers |
| [Collections and curated moments](doc/DEMO_COLLECTIONS.md) | Persistent demo and moment references, ratings, notes and relinking |
| [TF2 facial animation](doc/TF2_FACIAL_ANIMATION.md) | Facial flex animation and eye direction with demo-tick keyframes |
| [Global demo playback speed](doc/CINEMATIC_TIMESCALE.md) | Playback speed and pitch-aware audio for supported TF2 and TF2C builds |
| [Native recording resolution](doc/TF2_RECORDING_RESOLUTION.md) | Native window resolution and fitted recording preview |
| [Separate-pass compositing](doc/TF2_PASS_COMPOSITING.md) | Recording passes, current isolate behavior and compositing limits |

## Quick command reference

### POV demo spectating

In a supported TF2 or TF2C POV demo, spectate a recorded player without creating a camera attachment:

```text
mirv_pov 5
mirv_pov mode first
mirv_pov mode third
mirv_pov off
```

Replace `5` with the player's current entity index. First-person uses the native in-eye view; third-person uses the target-aligned chase view. `off` returns to the recorded player's view. The feature depends on recorded entity and observer data being available.

### Camera attachment

Attach a camera to an entity or bone:

```text
mirv_cam attach 5
mirv_cam attach 5 bip_head
mirv_cam attachMode entity
mirv_cam attach clear
```

Replace `5` with an entity index and `bip_head` with a bone name, partial name or index. The attachment can follow the target while retaining the camera framing. Player/entity index discovery is covered under Experimental diagnostics below.

### Free-camera controls

```text
mirv_input camera ignoreTimescale 1
mirv_input camera uiCursor 1
```

`ignoreTimescale 1` makes free-camera movement independent of demo playback speed (enabled by default). `uiCursor 1` allows interaction with visible game UI, such as the Demo UI, without leaving freecam. Use `0` to disable either option.

While in freecam, **Escape** opens the game menu and **Shift+Escape** exits freecam.

### Scene Cache

```text
mirv_cache record 1
mirv_cache preview 1
mirv_cache goto 90000
mirv_cache step -1
```

These commands control bounded Scene Cache capture and cached-preview navigation. Cached scrubbing does not seek the actual demo; use the Sequencer's explicit seek action when a live demo seek is intended. See the [Camera Editing and Sequencing guide](doc/CINEMATIC_CAMERA.md).

### Native recording resolution

```text
mirv_resolution apply 3840 2160 1
mirv_resolution status
mirv_resolution refit
mirv_resolution restore
```

The last argument to `apply` is `1` for a fitted preview or `0` for a native-size window. This feature is windowed-mode only and is disabled while recording. See [Native recording resolution](doc/TF2_RECORDING_RESOLUTION.md).

## Experimental and diagnostic tools

### Player, entity and bone diagnostics

The `mirv_listplayers`, `mirv_listentities` and `mirv_listbones` commands are experimental diagnostic tools. Their current use is primarily to inspect raw game data and produce CSV-style diagnostic output; they are not a finished player- or content-creation workflow. Availability and output can vary with the game and build.

`mirv_drawentities` can draw entity indices in the game view, but should also be treated as a diagnostic aid rather than a polished content feature.

### GPU screen capture

The optional GPU capture backend is experimental and disabled by default. It has specific D3D9Ex/D3D11 requirements and currently supports only a subset of recording profiles and passes. Read the [GPU screen capture guide](doc/GPU_SCREEN_CAPTURE.md) before enabling it.

## Developer documentation

| Guide | Contents |
| --- | --- |
| [Building](BUILDING.md) | Windows dependencies, source setup, build configurations and release packaging |
| [Fork development architecture](FORK_DEVELOPMENT.md) | Production ownership, compatibility boundaries and test architecture |
| [Fork feature regression tests](tests/fork_features/README.md) | Test layout, commands and coverage |

Performance measurements and implementation audits are kept in the `doc/` directory as technical references; they are not required for normal use.

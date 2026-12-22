# Documentation

New to HLAE TF2 Tools? Start with the **[Getting Started guide](GETTING_STARTED.md)**. It introduces HLAE Studio and walks through finding and saving a gameplay moment.

This page collects the feature guides, detailed references, command examples and developer documentation for the fork. For general HLAE commands and workflows, see the [official HLAE wiki](https://github.com/advancedfx/advancedfx/wiki).

## Feature guides and references

The guides below cover the tools added or expanded by this fork. Some are practical walkthroughs; others provide deeper technical detail.

### HLAE Studio and camera work

| Guide | Contents |
| --- | --- |
| [HLAE Studio workspaces](doc/OVERLAY_WORKSPACES.md) | Studio layout, Editor, Demo Library, Playback Tools, Capture, docking and appearance |
| [Creating your first camera path](doc/CAMERA_PATH_GUIDE.md) | A practical walkthrough for creating, previewing, editing and saving camera paths |
| [Creating your first camera sequence](doc/CAMERA_SEQUENCE_GUIDE.md) | Combine camera paths and saved cameras into timed clips, add transitions and effects, schedule commands and save the project |
| [Creating and using camera effects](doc/CAMERA_EFFECTS_GUIDE.md) | Create reusable camera-effect definitions, use presets, apply effects to individual shots or the complete sequence |
| [Scene Cache: Capturing and Previewing a Demo](doc/SCENE_CACHE_GUIDE.md) | Capture scene history, preview cached ticks, inspect models and use the cache with camera tools |
| [Camera editing and Sequencing](doc/CINEMATIC_CAMERA.md) | Detailed camera reference: paths, rigs, keyframes, curve editing, clips, Scene Cache, projects and recording workflows |

### Demo Library

| Guide | Contents |
| --- | --- |
| [Demo Library: Finding Gameplay Moments](doc/DEMO_LIBRARY_GUIDE.md) | Add demos, index them, search, filter, inspect and save moments |
| [Saving and Using Demo Bookmarks](doc/DEMO_BOOKMARKS_GUIDE.md) | Create, browse, edit and revisit native TF2 bookmarks |
| [Organizing Demos and Moments with Collections](doc/DEMO_COLLECTIONS_GUIDE.md) | Build collections of full demos and gameplay moments |

### Demo Library technical references

| Reference | Contents |
| --- | --- |
| [Demo Library search rules](doc/DEMO_LIBRARY_SEARCH.md) | Event categories, filters, gameplay moments, indexing rules and search behavior |
| [Native demo bookmark integration](doc/DEMO_BOOKMARKS.md) | TF2 bookmark files, synchronization, editing safety and Sequencer markers |
| [Collections storage and curation](doc/DEMO_COLLECTIONS.md) | Persistent references, source identity, ratings, notes and relinking |

### Playback and capture

| Guide | Contents |
| --- | --- |
| [Using Global Demo Playback Speed](doc/GLOBAL_DEMO_PLAYBACK_SPEED_GUIDE.md) | Practical walkthrough for the Global demo playback speed setting in the Capture workspace, slow-motion and fast-motion playback, capture frame rates, audio and troubleshooting |
| [Global demo playback speed technical reference](doc/CINEMATIC_TIMESCALE.md) | Engine-build compatibility, signature verification, playback timing, pitch-aware audio and validation |

### TF2 features

| Guide | Contents |
| --- | --- |
| [Creating facial expressions and eye direction](doc/TF2_FACIAL_ANIMATION_GUIDE.md) | Practical walkthrough for stacking flexes, directing gaze and scheduling facial animation |
| [TF2 facial animation command reference](doc/TF2_FACIAL_ANIMATION.md) | Full command syntax, blend modes, eye tracking options and runtime diagnostics |

### Recording and capture

| Guide | Contents |
| --- | --- |
| [Recording your first video](doc/RECORDING_GUIDE.md) | Practical recording workflow, FFmpeg prerequisite, temporal sampling, custom resolution and separate passes |
| [Native recording resolution](doc/TF2_RECORDING_RESOLUTION.md) | Native window resolution and fitted recording preview |
| [Separate-pass compositing](doc/TF2_PASS_COMPOSITING.md) | Recording passes, current isolate behavior and compositing limits |
| [Experimental GPU screen capture](doc/GPU_SCREEN_CAPTURE.md) | Optional GPU capture backend, supported profiles and troubleshooting |

## Quick command reference

These examples are for users who are already comfortable with the HLAE console. Replace example player/entity indexes and demo ticks with values from your own demo.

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

Replace `5` with an entity index and `bip_head` with a bone name, partial name or index. The attachment can follow the target while retaining the camera framing.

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

These commands control bounded Scene Cache capture and cached-preview navigation. Cached scrubbing does not seek the actual demo; use the Sequencer's explicit seek action when a live demo seek is intended. See the [Scene Cache practical guide](doc/SCENE_CACHE_GUIDE.md) for the workflow and [Camera Editing and Sequencing](doc/CINEMATIC_CAMERA.md) for the detailed reference.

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

### Player Repair (experimental)

[Experimental: Player Repair](doc/PLAYER_REPAIR_GUIDE.md) explains how to collect a player's original movement, mark and inspect problematic samples, compare reconstructed playback, and save or load repair data. This feature only reconstructs position and eye angles and should not be treated as a general demo repair tool.

### GPU screen capture

The optional GPU capture backend is experimental and disabled by default. It has specific D3D9Ex/D3D11 requirements and currently supports only a subset of recording profiles and passes. Read the [GPU screen capture guide](doc/GPU_SCREEN_CAPTURE.md) before enabling it.

## Technical references and research

These documents are intended for deeper investigation, implementation context and compatibility research. They are not required for normal use.

- [Camera interaction audit](doc/CAMERA_INTERACTION_AUDIT.md)
- [Demo Library audit](doc/DEMO_LIBRARY_AUDIT_v9.2.md)
- [Demo Library milestone notes](doc/DEMO_LIBRARY_MILESTONE_5_1.md)
- [Sampler performance notes](doc/SAMPLER_PERFORMANCE.md)
- [TF2 POV visibility research](doc/TF2_POV_VISIBILITY_RESEARCH.md)

## Developer documentation

| Guide | Contents |
| --- | --- |
| [Building](BUILDING.md) | Windows dependencies, source setup, build configurations and release packaging |
| [Fork development architecture](FORK_DEVELOPMENT.md) | Production ownership, compatibility boundaries and test architecture |
| [Fork feature regression tests](tests/fork_features/README.md) | Test layout, commands and coverage |

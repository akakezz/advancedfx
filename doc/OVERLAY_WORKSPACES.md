# HLAE Studio overlay workspaces

This page describes the current overlay navigation on `feature/cinematic-campath`.
It is a guide to the implemented layout, not a claim that the broader workspace
redesign is finished.

## Studio window

The main **HLAE Studio** window has four primary workspaces:

- **Editor** — Campath, Cameras and reusable Effects.
- **Demos** — the current demo's event browser and the multi-demo Library.
- **Playback Tools** — Observing, demo playback fixes, Scene Cache and Player repair.
- **Capture** — recording output, capture settings, passes, audio, profiles and diagnostics.

On first launch with docking enabled and a game viewport of at least 1100×680,
the default arrangement places **HLAE Studio** in the main area and
**HLAE Sequencer** below it. At viewport heights below 760 pixels, the Sequencer
gets 38% of the height so the Studio window can retain its 420-pixel minimum;
normal-height displays use a 30% Sequencer pane. At widths of 1500 pixels or more,
**Campath Graph** gets a right-side pane; at narrower supported widths, Graph
shares the main area as a tab rather than being squeezed beside its inspector.
Smaller viewports keep the tools floating. Existing dock layouts are preserved;
users can move and resize the windows, and the arrangement is saved in ImGui's
existing layout file.

**Project tools** and **Preferences** open separate utility windows. The Project
menu can open Project tools; the Window menu controls Project, Settings, Sequencer,
Campath Graph, Mirv Camera and Gizmo. Sequencer and Graph remain separate ImGui
windows, but participate in the Studio dockspace.

## Editor

The Editor contains three tabs:

- **Campath** keeps path capture and playback controls in **Path**, with separate
  **Path display**, **Camera collision** and **Interpolation settings** tabs. Its
  selected section is remembered between sessions.
- **Cameras** is the camera resource list. Add, rename, select, batch-select,
  preview and remove cameras here. Selecting a camera switches the shared Inspector
  to its category-based Camera context, with Pose, Attachment, Motion, Aiming,
  Transitions, Collision, Display and legacy effects. Global transitions and
  collision settings remain available when no camera is selected.
- **Effects** manages reusable shared camera-effect definitions and presets.

Camera clips are edited in the Sequencer's **Camera clips** details tab rather
than in the Cameras tab. Its two-pane layout keeps the clip list visible beside
the selected clip inspector. The inspector includes transition/source properties
and a **Clip modifiers** area for effect instances applied to that clip. Each
instance has its own enabled state, influence, order, timing and fades; the
reusable effect definition is managed separately in **Editor → Effects**.

Sequence adjustment clips have their own **Sequence adjustments** details tab.
They affect the evaluated composite rather than a single camera clip. Path range
modifiers remain part of Campath Graph and are distinct from camera-effect
definitions and clip instances.

## Sequencer and Campath Graph

Open **Sequencer** from the Studio **Window** menu. Its timeline remains the
central editing surface. The detail area separates:

- **Camera clips** — camera source changes, transitions and clip effect instances.
- **Sequence adjustments** — timing, fades, influence and shared effect selection
  for sequence-level adjustments.
- **Commands** — a command-marker list beside the selected marker inspector.
- **Events** — the active demo's indexed events and event details.

Open **Campath Graph** from the same Window menu. The graph has a selected-key
inspector, while path range modifiers have a separate stack and selected-modifier
inspector. The graph is still an independent window.

## Demos

The **Demos** workspace has two views:

- **Current demo** — event indexing, filtering and browsing for the active demo.
- **Library** — multi-demo folder management and indexing, with its own four views:
  **Library**, **Event search**, **Bookmarks** and **Collections**.

Library maintenance and diagnostics are kept apart from the cross-demo search
and curation workflows. The current-demo event browser and global Library search
have different scopes, but use the same general event discovery concepts.

## Playback Tools

**Playback Tools** gathers tools that were previously scattered through other
areas:

- **Observing** — player selection and POV spectating.
- **Demo fixes** — playback-related fixes and preferences.
- **Scene Cache** — split into **Capture setup**, **Preview**, **Memory** and
  **Diagnostics**.
- **Player repair** — a guided **Collect**, **Mark & inspect**, **Compare** workflow.

Scene Cache capture and preview are separate tasks. Player Repair keeps its
collection, marking and comparison stages explicit.

## Capture

The **Capture** workspace keeps recording status and Start/Stop controls visible
above its focused sections:

- **Output** — recording destination and naming.
- **Recording** — capture configuration.
- **Passes** — isolated/reference pass settings.
- **Audio** — audio output and merge options.
- **Profiles** — recording profile selection and editing.
- **Diagnostics** — recording log and timing information.

## Layout status and remaining work

The redesign has established the four workspaces, separated several overloaded
forms, and introduced reusable list/inspector patterns for cameras, camera clips,
clip effects, command markers, sequence adjustments and graph modifiers.
The Demo Library, Scene Cache, Player Repair and Capture workflows are also split
into focused views.

A dockable four-window layout now brings Studio, Sequencer, Campath Graph and
the persistent **HLAE Inspector** together. At wide resolutions, the Inspector
has its own right-hand pane; at narrower supported widths, Studio and Graph share
a tabbed editing area while the Inspector retains a separate column.
The shared Inspector now follows Path/Keyframe, Camera and Command contexts. Camera
clips, clip-effect instances, shared-effect definitions and sequence adjustments
still need to migrate into this same window. The Commands tab retains the marker
resource list while selected command properties and actions live in the Inspector. The camera and clip editors currently retain their local inspectors until
their behavior is moved without losing editing actions or selection semantics.
Further visual consistency work, responsive layout checks and in-game interaction
testing remain necessary.

Existing editing behavior and saved preferences are intended to remain available
through the reorganization. Automated headless interaction tests cover selected
overlay workflows, but they do not replace testing the layout in a running game
at different window sizes and UI scales.

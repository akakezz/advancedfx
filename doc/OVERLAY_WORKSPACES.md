# HLAE Studio workspaces

This page describes the current HLAE Studio layout and navigation.

## Studio window

The main **HLAE Studio** window has four primary workspaces:

- **Editor** — Campath paths, Cameras, reusable Effects, Camera clips,
  Sequence adjustments and Command markers.
- **Demo Library** — multi-demo folder management, indexing, event search and curation. The active demo's event browser lives in **HLAE Inspector → Events**.
- **Playback Tools** — Observing, demo playback fixes, Scene Cache and Player repair.
- **Capture** — recording output, global demo playback speed, capture settings, passes, audio, profiles and diagnostics.

On first launch with docking enabled and a game viewport of at least 1100×680,
the default arrangement places **HLAE Studio** in the main area and
**HLAE Sequencer** below it. At viewport heights below 760 pixels, the Sequencer gets 38% of the height so
the Studio window can retain its 420-pixel minimum; normal-height displays use a
30% Sequencer pane. **Studio** and **Campath Graph** share the central editing
area as tabs. A fresh layout selects **Studio** only after all dockable windows have been submitted; selecting it earlier can be overridden when **Campath Graph** is submitted later in the same frame. The
persistent **HLAE Inspector** keeps a separate right-hand column. This gives the graph the full working width when selected instead of
squeezing it into a third column. Smaller viewports keep the tools floating. Studio, Sequencer, Campath Graph,
Inspector, Project and Settings windows derive their first-use dimensions and
resize limits from the available work area. Existing user dock layouts are preserved; users can move and resize the windows,
and the arrangement, including each dock node's selected tab, is saved in
ImGui's existing layout file. The dockspace remains alive in a non-rendering
keep-alive mode while the overlay is closed. Closing the overlay clears ImGui's
navigation focus without changing any dock node's selected tab. When reopening,
the overlay snapshots each node's selected tab before the dockspace updates;
a still-pending tab selection takes precedence over the previous frame's
SelectedTabId. It seeds the saved ID into the persistent node before the
update, then restores it after all docked windows have been submitted.
Restoration validates the saved ID against the dock node's windows using
ImGuiWindow::TabId (which is distinct from ImGuiWindow::ID); looking it up with
FindWindowByID would silently reject every tab. Studio, Campath Graph,
Sequencer and Inspector use NoFocusOnAppearing so an ordinary overlay reopen
does not let their reactivation order choose a tab. Explicit focus actions,
including the initial fresh-layout focus and the Studio **Show Curve Editor**
action, still work. Restoration writes SelectedTabId only; NextSelectedTabId
is cleared because it doubles as a focus request in this ImGui version. Any
incidental focus generated during the reopen frame is cleared after selection
has been restored. When upgrading an existing layout, the
one-time v4 migration changes the selected tab from **Campath Graph** to **HLAE
Studio** only when those two windows still share a dock node and Graph is the
selected tab; other selected tabs and the user's dock arrangement are preserved. The migration marker is read at the same version it writes, so this default-tab adjustment is not repeated on later launches. Empty central regions
remain transparent and pass input through while idle, but become valid docking
targets during a window drag and its release frame.

The **Project** menu exposes camera-project Open/Save, campath path and
collection file actions, classic XML export, sequence/camera baking, and
**Clear project contents**. Open/Save use the file dialogs without automatically
opening the separate **Project tools** window. A successful camera-project
load shows a dismissible **Project imported successfully** notice with counts
for cameras, campaths, effects, camera clips, sequence adjustments and command
markers, plus an explicit **Open Project Tools** action. The Studio toolbar shows
**Saved** or **Unsaved changes** based on camera, path, command-marker and
timeline-timebase state. The compact status hint exposes the latest operation
message on hover, and indicates when a campath recovery backup is available.
**Preferences** opens its own utility window. The **Window** menu controls Project,
Settings, Sequencer, Campath Graph, Inspector, Mirv Camera and Gizmo. Sequencer and
Graph remain separate ImGui windows, but participate in the Studio dockspace.

## Appearance

The existing **HLAE Settings → Appearance** section controls the shared overlay
style without changing the workspace layout. The default is a dark, compact
interface with a muted slate-grey accent. The accent color picker applies to
selected tabs, active controls, focus indicators and other shared UI states;
Demo Library event-category colors remain unchanged.

The section-background toggle enables or disables the subtle fill behind nested
content. **Contrast** switches between the normal palette and a stronger text /
border distinction. **Spacing** switches between the current compact density and
a slightly more relaxed layout. These options are stored in the existing
HLAE overlay ImGui settings section, alongside UI scale and other preferences.
The shared style is rebuilt from the unscaled ImGui base each frame, then scaled
and themed, so choosing relaxed spacing or changing the accent does not
compound style values over time.

## Editor

The Editor's **Resources** area is a searchable project browser beside the
active editor pane. It groups the current project into **Project assets**
(Campaths, Cameras and Effects) and **Sequence items** (Camera clips, Sequence
adjustments and Command markers). Each collapsible category shows its item count
and the actual named resources. Selecting a resource switches to the relevant
editing page and shared Inspector context; category labels only navigate, while their
separate disclosure arrows expand or collapse the lists. Right-click menus expose common
object-specific actions such as duplicate, remove, open and seek without keeping
every action button permanently visible. The search matches resource names across
both groups and expands categories while filtering. The browser remains inside
Studio's Editor workspace; on narrow windows it stacks above the active editor
page rather than squeezing the editing controls. The selected editor page is
remembered in overlay preferences. Camera-list rows use explicit child and row
widths so their visible area and clickable area stay aligned at different UI
scales.

Campath keyframe clicks use single-selection by default. **Shift+Click** selects the
continuous range from the last unmodified click, while **Ctrl+Click** adds or removes
individual keyframes without moving that range anchor.

- **Campath** contains the path manager, path capture, playback, display and
  collision controls. An untouched document starts with zero visible paths; the
  legacy empty editing target is promoted to **Path 1** when the user creates or
  authors a path. Interpolation, speed and path effects are edited in the shared Path Inspector
  rather than duplicated in the central form. Path flags and display toggles use
  separate rows; point and key action groups share a row only when their measured
  widths fit, otherwise they stack. Its remaining nested section selection is
  remembered between sessions. The Campath Graph reserves its main column for
  the curve canvas; channel visibility, normalization and view actions live in a
  compact, independently scrollable side rail with a draggable width splitter.
  Its preferred width is saved in overlay preferences. Keyframe properties remain
  in the shared Path Inspector.
- **Cameras** is the camera resource manager. Add, rename, select, batch-select,
  preview and remove cameras here. The camera list reserves room for its actions
  and remains scrollable as the pane changes height. Selecting a camera switches
  the shared Inspector to its category-based Camera context, with Pose, Attachment,
  Motion, Aiming, Transitions, Collision, Display and legacy effects. Rename,
  preview, recapture, pose and motion action groups adapt to the Inspector width
  instead of forcing controls off the right edge. Global transitions and collision
  settings remain available when no camera is selected.
- **Effects** manages reusable shared camera-effect definitions and presets.
- **Camera clips** manages the reusable camera/campath source clips and routes
  the selected clip's properties to HLAE Inspector.

The primary workspace is named **Demo Library** and opens the multi-demo browser
directly, without a redundant Library subtab. Existing ImGui tab-bar selections
are preserved. Timeline event navigation opens **HLAE Inspector → Events**.

Selecting a camera clip opens the shared Inspector's **Clip** context,
where edit point, transition, source and clip actions are grouped separately
from applied effects. The effect list and instance inspector remain within the
selected clip context, retaining enable, influence, ordering, timing, fade,
conversion and unlink actions.

Selecting a sequence adjustment opens the shared Inspector's **Adjustment**
context, where influence, timing, effect assignment and actions are grouped
separately. Adjustments affect the evaluated composite rather than a single
camera clip. Path range modifiers remain part of Campath Graph and are distinct
from camera and sequence effect instances. Command markers are managed from
their Resources page and their selected properties open in the shared Inspector's
**Command** context.

## Sequencer and Campath Graph

The Sequencer is primarily the timeline surface; the former lower details area
has been removed. Camera clips, Sequence adjustments and Command markers are
managed from **Editor → Resources**, while their lanes remain directly editable
in the timeline and selected properties open in the shared Inspector. Camera
sources, effect adjustments and command markers are grouped under a collapsible
**Sequence** track group, alongside the existing **Paths** group. The group
expansion state is persisted with the overlay preferences.

A compact toolbar keeps track visibility, path view, frame selection, zoom,
**Fit demo**, musical **Snap** and the **Ruler** settings together. Its **Resources**
shortcut focuses the Studio Editor without changing the current resource selection,
so the browser can be used while the docked Sequencer remains visible. Detailed
timebase configuration opens in a popup rather than taking persistent vertical
space. Major/minor ruler marks and full-height grid lines remain legible in
demo-tick, seconds and Bars & beats modes. Camera clips, adjustments and command
markers use distinct restrained category tints, and clip hover/selection states
have more visible outlines. The playhead,
keyframe selection and zoom range continue to use the overlay accent. Existing
pointer-centered zoom, scrolling, snapping and editing gestures remain the
interaction baseline. Hovering the timeline and using **Alt+mouse wheel** scrolls
track rows vertically; **Shift+mouse wheel** keeps horizontal time scrolling, and
unmodified wheel movement continues to zoom around the pointer.

Main workspace tabs are raised, filled and more generously padded so they read
as primary navigation. Nested workspace/detail tabs are flatter, square-edged
and more compact, with a subtle active accent. Their text remains the same size.
Helper/status explanations also retain the active UI font size; they use a
clearer muted color instead of a separately rasterized small bitmap font, which
can look soft under UI scaling.

Open **Sequencer** from the Studio **Window** menu. It is the timeline
surface, not a separate detail-page container. Manage Camera clips, Sequence
adjustments and Command markers from **Editor → Resources**; selecting a lane
item or marker routes its properties to the shared HLAE Inspector. The timeline
remains available for direct lane editing. Camera clips and sequence adjustments
can be box-selected by dragging across the timeline rows; plain click selects one
item, Shift-click adds to the selection, and Ctrl-click toggles an item.

Indexed demo events no longer have a separate Sequencer detail page. Selecting
an event marker opens **HLAE Inspector → Events**, where the active demo's filters,
event browser and event details are presented.

Open **Campath Graph** from the same Window menu. The graph has a selected-key
inspector, while path range modifiers have a separate stack and selected-modifier
inspector. The graph is still an independent window.

## Demo Library

The **Demo Library** workspace opens the multi-demo browser directly, with four views:
  **Library**, **Event search**, **Bookmarks** and **Collections**.

The active demo's event indexing, filtering and browsing are available in the separate
**HLAE Inspector → Events** context. Library maintenance and diagnostics are kept
apart from the cross-demo search and curation workflows. The selected-event inspector in **Event search** and the
selected-bookmark editor in **Bookmarks** both provide an in-place **Add to
collection** action. It can add the selected event or bookmark as a moment to an
existing collection, or create a new collection and add the moment in one step.
The **Collections** view remains the place to review, edit and organize saved
references. Selecting an event marker in the Sequencer automatically opens
**Inspector → Events**. The current-demo browser and global Library search have
different scopes, but share the same general event-discovery concepts.

## Playback Tools

**Playback Tools** gathers tools that were previously scattered through other
areas:

- **Observing** — player selection and POV spectating.
- **Demo fixes** — playback-related fixes and preferences.
- **Scene Cache** — split into **Capture setup**, **Preview**, **Memory** and
  **Diagnostics**.
- **Player repair** — a guided **Collect**, **Mark & inspect**, **Compare** workflow.
  The Mark & inspect step pairs a sample inspector with repair-range controls,
  keeps marked ranges in an independently scrolling list, and exposes protected
  discontinuities as advanced options. Collect/Compare guidance is available on
  hover, while actionable status and playback warnings remain visible.

Scene Cache capture and preview are separate tasks. Player Repair keeps its
collection, marking and comparison stages explicit, with the timeline track
providing the range-selection surface.

## Capture

The **Capture** workspace keeps recording status and Start/Stop controls visible
above one vertically scrollable settings page. A compact row of jump links takes
the user directly to each section without hiding the others behind exclusive tabs.
The sections are collapsible: **Output** and **Recording** start open, while the
less frequently changed **Passes**, **Audio**, **Profiles** and **Diagnostics**
start closed. Opening a jump target also expands that section and scrolls it into
view. This keeps related settings accessible together without making the full
page overwhelming.

## Project reset and destructive actions

**Project → Clear project contents** removes selected categories from the
current in-memory project: Campaths, Cameras, Effects and their assignments,
Camera clips, Sequence adjustments and optionally Command markers. Each category
shows its current item count, and the dialog previews the total including
effect assignments and dependent camera-clip/adjustment removals before confirmation. Removing Cameras also
removes camera-source clips, removing Campaths also removes clips that reference
those paths, and removing Effects removes their assignments and effect-based
adjustments. Campath collection edits and camera-side edits use their existing
history systems, so Undo restores those domains as separate steps. Command
markers are explicitly identified as not undoable. Source files and saved
project files on disk are not deleted.

Resource rows expose contextual actions for selecting, duplicating, removing,
opening in the Inspector, seeking to a command marker or deleting the relevant
object. Camera selection continues to support Ctrl/Shift multi-selection and
batch removal.

## Scrolling, help and docking

The Studio workspace pages and shared Inspector contexts use dedicated vertical
scroll regions so long forms remain usable without moving their window chrome or
workspace navigation. The Resources rail measures its navigation and action
captions using the active font and control padding, then applies that width
directly to its child window. The Editor content uses the remaining horizontal
space. When the window becomes too narrow to leave a useful editor pane beside
Resources, the rail moves above the editor instead of squeezing its controls. The path list retains an independent scroll
area; unusually long path names can be reached with that list's horizontal
scrollbar. The Cameras manager and Camera Inspector adapt button rows to
their available width: controls stay together when they fit and wrap or stack
when they do not. The Studio toolbar and recovery actions also wrap into
separate rows when their combined captions no longer fit. Camera naming and
shared camera actions sit above the Camera Inspector subtabs, and long field
labels move above inputs when a side-by-side layout would clip either the label
or the control.
Help
markers are compact and inline when space permits, with the full explanation
shown on hover. Shared help tooltips word-wrap to a viewport-bounded width, so
long explanations remain readable without extending beyond the game window.
Long guidance in path editing, camera clips, camera controls, demo fixes, Scene
Cache and diagnostic tools follows the same pattern; live status and playback
warnings remain visible. The dockspace center remains transparent during normal use and
becomes an active drop target while an ImGui window is being dragged, allowing
windows to dock into empty regions without permanently intercepting the game
viewport.

## Layout status and remaining work

The redesign has established the four workspaces, separated several overloaded
forms, and introduced reusable list/inspector patterns for cameras, camera clips,
clip effects, command markers, sequence adjustments and graph modifiers.
The Demo Library, Scene Cache, Player Repair and Capture workflows are also split
into focused views.

The default dock layout brings Studio, Sequencer, Campath Graph and the
persistent **HLAE Inspector** together. With docking enabled and a game work area
of at least 1100×680, Studio and Graph share the central editor area as tabs;
Sequencer sits below them and Inspector has its own right-hand column. Smaller
game work areas keep the tools floating, and an existing user layout is never
overwritten by the default layout.

The shared Inspector follows Path/Keyframe, Camera, Command, Camera clip,
Adjustment and shared Effect-definition contexts. The Editor > Effects view owns
the reusable-definition list and preset creation; selecting a definition opens its
properties in HLAE Inspector > Effect. Keyframe locks and pose fields use compact
grids, Graph channel visibility wraps instead of relying on a long horizontal
chain, and secondary explanations use hover help markers. Responsive in-game
verification at different sizes and UI scales remains necessary.

Existing editing behavior and saved preferences are intended to remain available
through the reorganization. The headless interaction suite exercises a compact
Studio window (680×580), a narrow Inspector (320×620), and selected 2× UI-scale
cases. It checks that important controls remain visible and within their content
bounds, labels fit, scrollable controls can be reached, and stacked rows do not
overlap. These checks exercise the UI code without a running game; they do not
validate in-game visual appearance, viewport composition, or the full range of
game resolutions and UI scales. A manual visual pass in-game at representative
sizes and scales is still needed before treating responsive behavior as fully
verified.

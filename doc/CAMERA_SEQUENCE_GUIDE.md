# Creating Your First Camera Sequence

The Sequencer brings the camera tools together into one timed composition. You can combine animated camera paths, saved cameras, transitions, effects and console commands to build a complete sequence for a demo.

The key is understanding that these pieces are separate project resources. You create the camera paths and cameras first, then place camera clips on the timeline to decide when each source takes over.

## 1. Understand the pieces

Open a demo, press **F8** to open HLAE Studio, and switch to **Editor**. The **Resources** section contains the assets and timeline items used to build a sequence.

| Resource | What it does |
| --- | --- |
| **Campaths** | Animated camera movement built from keyframes placed along the demo timeline. |
| **Cameras** | Saved camera setups, such as fixed viewpoints or cameras attached to or aimed at an entity. |
| **Effects** | Reusable effect definitions that can be applied to individual camera clips or to the completed sequence. |
| **Camera clips** | Timeline edit points that select which camera or campath supplies the shot. |
| **Sequence adjustments** | Effect clips that modify the combined camera output over a chosen tick range. |
| **Command markers** | Timed console commands that can run as demo playback crosses their markers. |

A camera clip is not a conventional video clip with a fixed duration. Its **Start tick** is an edit point: at that tick, its selected camera source takes over. That source remains active until the next camera clip takes over. The first clip establishes the opening shot, and the final source continues after its edit point until the demo ends or another camera takes over.

Transitions soften the change between two camera clips. Sequence adjustments and command markers are separate timeline items; they are not camera clips.

## 2. Prepare your camera sources

Before arranging clips, create the shots you want to use.

### Create a campath

In **Editor → Resources → Campaths**, create and name a path. Add keyframes at the demo ticks where you want the camera to pass through particular positions and orientations. Preview the path and adjust its keyframes until the movement works.

A campath is useful for deliberate camera movement: an establishing move, a tracking shot, or a closing move. For a step-by-step introduction to creating and editing one, see [Creating Your First Camera Path](CAMERA_PATH_GUIDE.md).

### Create saved cameras

In **Editor → Resources → Cameras**, create cameras for shots that do not need a full animated path. For example, you might make:

- A fixed wide view of an area.
- A camera attached to a player or another entity.
- An aimed camera that follows a target while retaining your chosen framing.

Give cameras useful names. The source selector will use those names when you add camera clips.

Attached and aimed cameras need their target entity to be available. When using cached Scene Cache preview, the relevant target and any required bone data must also have been captured. See the [Scene Cache guide](SCENE_CACHE_GUIDE.md) for that workflow.

## 3. Build the sequence with camera clips

Open the **Sequencer** and move its playhead to the demo tick where the shot should begin.

1. Click **Add camera clip** in the Sequencer toolbar.
2. Open **Campaths** or **Cameras** and choose the exact source you want.
3. HLAE inserts the new clip at the current playhead, selects it, shows the Camera Sources track and opens its Inspector.

The source is always chosen explicitly; the action does not silently substitute the active camera or the source from another clip. The **Editor → Resources → Camera clips** list remains available for browsing and selecting existing clips. You no longer need to navigate there and then perform a separate insertion step.

Move the playhead to a later tick and repeat the process to add the next shot. Each new camera clip creates another edit point in the sequence.

For example, a simple sequence might look like this:

| Demo tick | Camera source | Purpose |
| ---: | --- | --- |
| 5000 | Opening campath | Establish the scene with a moving wide shot. |
| 5400 | Player camera | Move to a closer view of the action. |
| 5900 | Fixed wide camera | Show the surrounding area. |
| 6400 | Closing campath | Finish with a deliberate camera move. |

These ticks are only an example; use positions that make sense for your demo and shots.

Select a camera clip on the Sequencer timeline to edit it. Its settings appear in **HLAE Inspector → Clip**. You can change its **Start tick**, choose a different source, and configure its transition. Moving the clip changes the edit point where its source takes over; it does not give the clip a fixed end time.

## 4. Create transitions between shots

By default, adjacent camera clips can cut directly from one source to the next. To blend between them, select the incoming camera clip and adjust its transition settings in **HLAE Inspector → Clip**.

- **Transition duration (s)** sets how long the blend lasts. A duration of zero produces a cut.
- **Transition offset from edit point (s)** positions the blend relative to the camera clip's edit point. Use **Before edit**, **Center on edit**, or **After edit** to choose the alignment.
- Position, rotation and FOV have their own easing controls. **Smooth**, **Linear** and **Smoother** give you different ways to shape the interpolation.

The **Freeze outgoing camera at transition start** option is enabled by default for new clips. When enabled, the outgoing camera's pose is held from the beginning of the transition. Disable it when you want the outgoing source to keep updating during the blend, such as when both shots use moving or attached cameras.

For more control over the camera's movement during a transition, use the curved transition trajectory editor. It provides a cubic Bézier curve and XYZ projection views for shaping the path between the two camera positions.

The Camera sources track also displays transition spans. Drag a camera clip normally to move its edit point. **Ctrl-drag** a transition overlay to move the transition, or **Ctrl-drag** its right edge to resize it. Hold **Shift** while dragging to bypass snapping.

Start with short transitions and preview them in motion. A blend that looks good between two stationary cameras may feel different when one or both sources are moving.

## 5. Enable and preview the sequence

On the **Camera clips** resource page, enable **Enable camera sequence**. The sequence then drives the camera using the demo's playback time.

Play the demo to watch the sequence, or scrub the Sequencer playhead to inspect particular shots and transitions. The timeline can be navigated with the mouse wheel to zoom, middle-drag or **Shift** plus mouse wheel to scroll horizontally, and the overview bar to move around the full demo. Use **Fit demo** to fit the demo's timeline into view.

The time display can use demo ticks, seconds, or Bars & beats. Choose whichever makes it easiest to position your edit points.

While the sequence is enabled, entering a manual camera preview or freecam temporarily overrides the sequence camera. Leaving that preview or freecam returns control to the enabled sequence. To stop sequence playback itself, disable **Enable camera sequence**.

A useful extra is **Playback / cuts** in the Paths area. It helps show which eligible campath is being selected during playback, including where paths overlap. This is a path-selection diagnostic; the Camera sources track is the timeline that shows the explicit camera clips in your sequence.

**After opening a camera project, check the playback controls again.** Loading a project leaves playback and command execution disabled, so enable the sequence and command execution explicitly when you are ready to use them.

## 6. Add effects

There are two ways to apply effects, depending on whether an effect belongs to one shot or should affect the sequence as a whole.

### Apply an effect to one camera clip

Select the camera clip and look for **Applied effects** in **HLAE Inspector → Clip**. Add an effect from your available definitions and configure its settings for that shot.

These effect instances belong to the selected camera clip. Their timing, influence, fades and order are managed with that clip, which makes them useful for effects that should appear only during a particular shot.

### Apply an effect to the whole sequence

For an effect that should affect the combined camera output, open **Editor → Resources → Sequence adjustments**.

1. Choose an **Adjustment effect**.
2. Move the playhead to where the effect should begin.
3. Click **Add modifier clip at playhead**.
4. Select the new modifier clip to edit it in **HLAE Inspector → Adjustment**.

An adjustment clip has its own start and end ticks, influence, fade-in and fade-out settings, and modifier track. Tracks are numbered separately; higher-numbered tracks are applied later. Because sequence adjustments operate on the evaluated output, they can affect the composition across camera cuts and transitions rather than belonging to just one shot.

Use **Ctrl-click** or **Shift-click** to select multiple adjustment clips in the Sequencer. Right-click one of the selected clips and choose **Enable selected** or **Disable selected** to apply the change to the whole selection. Right-clicking a clip outside the current selection selects only that clip, so the batch action does not unexpectedly include unrelated clips.

## 7. Schedule commands with Command markers

Command markers let you schedule console commands at specific demo ticks. They are useful for changing a setting at a particular point in the sequence, but they are not camera clips and do not select a camera source.

Open **Editor → Resources → Command markers**, move the playhead to the desired tick, and click **Add command at playhead**. Select the new marker and configure it in **HLAE Inspector → Command**:

- **Command name** identifies the marker.
- **Command tick** sets when it runs.
- **Command text** contains the console command.
- **Marker enabled** controls whether the marker is active.
- **Run on seek** controls whether the command is re-applied when seeking to a later tick.

Enable **Enable command execution** on the Command markers page when you are ready to let markers run. During normal playback, enabled commands run as playback crosses their ticks, in tick order. Moving or editing a marker does not execute its command immediately.

When **Run on seek** is enabled, seeking forward re-applies the flagged commands up to the destination tick in order; other crossed commands are skipped. Command execution depends on the game's supported seek observation, so it may not be available in every game build or playback situation.

Be careful with commands that change global or playback settings. Plan how those settings should be restored later in the demo, rather than assuming a command will automatically undo itself.

## 8. Save the complete camera project

Use **HLAE Studio → Project → Save camera project...** to save the complete camera project as an HLAE project file (**.hlae**). This preserves the project structure, including camera paths, cameras, camera clips, sequence adjustments and command markers.

The command track can also be saved separately with **Save command track** as an XML file. This is useful when you want to reuse the command schedule independently, but it is not a replacement for saving the full camera project.

**Bake camera sequence...** exports the evaluated camera motion as a sampled classic campath XML file. Baking is useful when you need a conventional campath output, but it does not preserve the whole editable project or its command schedule and procedural bindings. Save the **.hlae** project as well so you can return to the original editable sequence.

---

Once your sequence is ready, use the [Recording guide](RECORDING_GUIDE.md) to capture it. For the deeper technical details of camera paths, rigs, clips, projects and Sequencer behavior, see [Camera Editing and Sequencing](CINEMATIC_CAMERA.md).

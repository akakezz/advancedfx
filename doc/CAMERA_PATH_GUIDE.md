# Creating Your First Camera Path

Camera paths let you create cinematic movements through a TF2 demo. By placing keyframes at different moments, you decide where the camera is, where it looks, and how it moves between shots.

This guide walks through creating a path, previewing it, editing its keyframes, and combining multiple paths.

## 1. Create a camera path

1. Open HLAE Studio and select the **Editor** workspace.
2. Under Resources, select **Campath**.
3. Click **New path**.
4. Give the path a recognizable name using **Path name**.

You can create multiple named paths in the same project. Each path has its own keyframes and playback settings.

## 2. Enable the free camera and capture keyframes

To position the camera, enable camera input.

Open **Mirv Camera** from the Studio **Window** menu and click **Enable**. You can also press **C** to toggle camera input while the HLAE Studio overlay is enabled. This shortcut is handled by the overlay; it is not a general-purpose free-camera keybind.

You can also enable and disable camera input from the console:

\`\`\`text
mirv_input camera
mirv_input end
\`\`\`

Most camera-manipulation commands can be bound to keys using Source's usual \`bind\` command. For example:

\`\`\`text
bind "F6" "mirv_input camera"
bind "F7" "mirv_input end"
\`\`\`

This gives you quick access to camera controls without opening the console. Camera movement speeds and sensitivity can also be adjusted with \`mirv_input cfg\`.

Once camera input is enabled:

1. Move the demo to the moment where you want the shot to begin.
2. Position and frame the camera.
3. In **Editor → Campath**, click **Add point**.

This creates a keyframe containing the camera's position, orientation, field of view, and arrival time.

Move to another moment in the demo, adjust the camera, and click **Add point** again. Repeat until you have the desired movement.

New paths use **Spline** interpolation by default, which provides a smooth starting point and works with two keyframes.

## 3. Preview your camera movement

Enable **Preview** in the Campath editor to inspect the interpolated camera path without immediately seeking the actual demo.

The preview cursor and the demo's playback position are independent. You can move through the path using the preview controls in the overlay, or use Preview Mode's own navigation keys. These controls are mostly hard-coded and separate from your configurable camera-manipulation bindings.

For a real-time look at the movement:

1. Set the demo playback timescale to the speed you want. For example:

   \`\`\`text
   demo_timescale 0.5
   demo_resume
   \`\`\`

2. Activate Preview Mode.
3. Close the overlay.
4. Hold the arrow keys to move through the preview.

This lets you judge the camera movement at the intended playback speed, rather than relying only on the overlay's preview slider.

When you want the actual demo to jump to the current preview position, use **Seek to preview** in the Sequencer, or press **Right Ctrl** while the overlay is active.

The **After seeking** options let you choose whether playback uses a specified timescale, pauses, or continues at 1x. When using the Timescale option, you can set the **After-seek timescale** as well.

When you're ready for normal demo playback to control the camera, enable **Campath enabled** and leave free-camera input mode.

## 4. Edit keyframes precisely

You don't have to recapture a camera position whenever you need a small adjustment.

Select a keyframe and open **HLAE Inspector → Path** to edit its precise values. You can adjust:

- Arrival time, in path seconds or demo ticks.
- X, Y and Z position.
- Pitch, yaw and roll.
- Field of view.
- Hold duration.

The **Hold (seconds)** value controls how long the camera stays at that keyframe's pose before continuing toward the next one. Enter a precise duration, or use **Capture hold release** to set the release from the current demo time.

You can also edit keyframes directly in the Sequencer or Campath Graph. Right-clicking a keyframe in the Sequencer provides useful actions:

- **Get** moves the free camera to the keyframe's pose.
- **Set** replaces the keyframe with the current camera pose at that time.
- **Edit** selects the keyframe for viewport-gizmo editing.
- **Remove** deletes the keyframe.

Camera-path editing supports undo and redo, so you can experiment without having to recreate earlier work.

## 5. Work with multiple paths

A project can contain several named camera paths. This is useful for creating separate shots instead of putting all the camera work for a demo into one long path.

During playback, eligible paths are chosen according to their position in demo time. Paths therefore play in chronological order. If two paths overlap, the one with the later starting time takes priority.

Each path also has playback options:

- **Disable playback** excludes that path from playback.
- **Play only marked paths** restricts playback to paths marked with this option. When any path is marked, unmarked paths are excluded.
- **Visible in world** controls whether that path is drawn in the game world.

The Sequencer displays named paths on separate tracks. Its **Playback / cuts** track shows which path is expected to be active at each point in the demo, making overlaps and shot changes easier to understand.

Selecting a path in the editor determines which one you're editing; it does not, by itself, restrict playback to that path.

## 6. Visualize paths in the world

You can draw your camera paths directly in the 3D game world.

Enable **Show path** in the Campath editor to display paths. Individual paths can be hidden using **Visible in world**.

The **Path display** tab provides additional options, including path names, hold labels, segment durations, and keyframe label size.

This makes it easier to understand the spatial layout of a shot, inspect camera positions, and see how different paths relate to one another.

## 7. Save your work

Open the **Project** menu to save your work.

Use the camera-project save option to save the complete camera project, including its paths and other camera-project data.

You can also open **Campath files** to save an individual path or save all paths together. This is useful when you want to reuse or share camera paths independently of the rest of your project.

**That's your first camera path!** Once you're comfortable with capturing, previewing, and editing keyframes, you can explore more advanced interpolation profiles, camera rigs, modifiers, and multi-shot camera clips.

For the complete range of camera tools and advanced workflows, see [Camera Editing and Sequencing](CINEMATIC_CAMERA.md).

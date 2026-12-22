# Creating and Using Camera Effects

Camera effects let you add procedural movement and adjustments to your shots without having to edit every camera keyframe manually.

HLAE Studio uses reusable effect definitions. You create an effect once, then apply it to individual camera clips or to the entire camera sequence. Each application has its own timing and influence, while sharing the underlying effect settings.

## 1. Understanding camera effects

There are two parts to the system:

- **Effect definitions** describe what an effect does. They contain its type, settings and optional preset values.
- **Effect instances** apply a definition somewhere in your project. An instance determines when the effect is active, how strongly it is applied, and how it fades in or out.

The same definition can be used in several places without having to recreate or maintain separate copies of its settings.

There are two ways to apply an effect:

| Application | What it affects |
| --- | --- |
| Camera clip effect | The selected camera shot. Its timing is relative to that camera clip. |
| Sequence adjustment | The evaluated camera output across a chosen timeline range, including transitions between shots. |

These are camera modifiers, not a library of video post-processing filters. They modify camera motion and values such as position, rotation and field of view.

Also, don't confuse reusable camera effects with **Campath range modifiers**. Those are edited in Campath Graph and modify a path over a selected section of that path. Camera effects are reusable definitions that can be assigned to camera clips or sequence adjustments.

## 2. Create an effect definition

Open **Editor → Effects**.

The Effects page contains your shared effect definitions. You can create one from scratch or start with a preset.

### Start with a preset

1. Choose a **Camera modifier preset**.
2. Click **Create modifier from preset**.
3. Select the newly created definition.
4. Give it a meaningful name in **HLAE Inspector → Effect**.

Presets provide useful starting points, including:

- **Handheld** and **Subtle handheld** for restrained camera movement.
- **Impact shake** and **Recoil** for more pronounced movement.
- **Gentle drift** for slow movement.
- **FOV punch** and **Widen FOV** for field-of-view changes.
- **Dolly**, **Slide** and **Roll / bank** for specific camera accents.
- **FOV soft bounds** and **Pitch soft bounds** for limiting values smoothly.

Presets create editable definitions. They do not lock you into their original settings.

### Create a custom effect

Click **New modifier** to create a definition with default settings, or use **Duplicate modifier** to start from an existing one.

Select the definition to edit its properties in **HLAE Inspector → Effect**.

The available settings depend on the effect type. Common controls include:

- **Modifier name** and **Modifier type**.
- **Modifier enabled** to turn the definition on or off.
- **Strength** to control its overall contribution.
- **Frequency (Hz)**, **Phase (cycles)**, **Octaves** and **Roughness** for procedural movement.
- **Position amplitude**, **FOV amplitude** and **Angle amplitude** to choose which camera channels are affected.
- **Camera space** to interpret supported movement in relation to the camera rather than world axes.
- **Strength envelope** to shape how the effect varies across its normalized range.

The available modifier types include **Noise / shake**, **Oscillation**, **Value limits** and **Value remap**. Limits and remapping have their own controls, such as lower and upper bounds, softness, scale and offset.

Valid changes take effect automatically. Experiment with one or two settings at a time, then preview the result before making the effect more complicated.

## 3. Apply an effect to a camera clip

Use a camera clip effect when the effect should belong to one shot rather than the whole composition.

1. Open the **Sequencer**.
2. Select the camera clip you want to modify.
3. Open **HLAE Inspector → Clip**.
4. Expand **Applied effects**.
5. Under **Link modifier**, choose one of your shared definitions.
6. Select the applied effect to inspect its settings.

Each instance has its own controls:

- **Enabled** turns that instance on or off.
- **Influence** controls how strongly the effect contributes.
- **Modifier start tick** and **Modifier end tick** set its active range.
- **Fade in (ticks)** and **Fade out (ticks)** soften its boundaries.
- **Up** and **Down** change the order in which the applied effects are processed.

The definition remains shared. Changing an instance's timing or influence does not require creating a new definition.

Use **Unlink** to remove an effect from the selected clip without deleting its shared definition.

### When an effect should continue across shots

An effect linked to a camera clip belongs to that shot. When you need the same effect to span a cut or transition, use a sequence adjustment instead.

The instance inspector also provides **Convert to adjustment clip**, which moves an applied effect into the sequence-adjustment system.

## 4. Apply an effect to the whole sequence

Use a sequence adjustment when an effect should affect the combined camera output rather than an individual shot.

Open **Editor → Resources → Sequence adjustments**.

1. Choose an **Adjustment effect** from your shared definitions.
2. Move the Sequencer playhead to the desired starting tick.
3. Click **Add modifier clip at playhead**.
4. Select the new adjustment on the timeline to edit it in **HLAE Inspector → Adjustment**.

An adjustment has its own:

- **Adjustment enabled** state.
- **Adjustment influence**.
- **Adjustment start tick** and **Adjustment end tick**.
- **Adjustment track (1–8)**.
- **Adjustment fade in (s)** and **Adjustment fade out (s)**.

The adjustment appears on a separate timeline track and can be moved or resized independently of the camera clips.

When adjustments overlap, their track order matters: higher-numbered tracks are applied later.

Because sequence adjustments operate on the evaluated camera output, they can affect transitions and multiple shots without having to link the same effect to every camera clip.

## 5. Save your effects

Effect definitions and their assignments are part of the camera project.

Use **HLAE Studio → Project → Save camera project...** to save the complete project as an `.hlae` file. This preserves your effect definitions together with the camera paths, cameras, clips and sequence adjustments that use them.

Saving the project is important before experimenting with larger changes. It gives you a reusable starting point for future sequences.

## A few practical tips

- Start with a preset and adjust it rather than building a complicated effect immediately.
- Use modest influence values for subtle effects. A strong effect can easily overwhelm carefully composed camera movement.
- Use clip effects for shot-specific accents and sequence adjustments for effects that should span cuts.
- Remember that effect order matters when several instances are applied together.
- Preview the entire affected range, especially when an effect overlaps a camera transition.

---

For building the camera shots that use these effects, see [Creating Your First Camera Path](CAMERA_PATH_GUIDE.md) and [Creating Your First Camera Sequence](CAMERA_SEQUENCE_GUIDE.md). For the full workspace layout and technical details, see [HLAE Studio workspaces](OVERLAY_WORKSPACES.md) and [Camera Editing and Sequencing](CINEMATIC_CAMERA.md).

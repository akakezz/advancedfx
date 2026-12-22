# Creating Facial Expressions and Eye Direction

HLAE TF2 Tools lets you animate character facial expressions and eye direction while viewing a demo. You can combine multiple facial controls into one expression, direct a character's gaze, and schedule both changes against demo time.

These changes affect how the character is rendered. They do not modify the original demo file.

## 1. Find the character's facial controls

Make sure the character you want to animate is visible in the demo, then open the HLAE console and run:

```text
mirv_flex list
```

This lists the facial flex controls observed on the latest character model.

Different models can expose different controls. A flex name that works for one character or model may not exist on another.

You can filter the list by model name:

```text
mirv_flex list [filter]
```

Use the returned names when creating your expression.

## 2. Create a facial expression

The `mirv_flex blend` command blends one or more facial controls toward their specified weights over a chosen duration.

For example:

```text
mirv_flex blend 30 AH 1
```

This blends the `AH` flex toward a weight of 1 over 30 demo ticks, beginning at the current demo position.

Replace `AH` with a control returned by `mirv_flex list`.

You can target a particular character instead of applying the override globally:

```text
mirv_flex blend 30 AH 1 entity 5
```

Replace `5` with the character's entity index.

The duration can be expressed in demo ticks or seconds with an `s` suffix. Use `0` for an instantaneous change.

### Stack multiple flexes into one expression

You aren't limited to changing one flex at a time. A single command can specify several flex names and weights:

```text
mirv_flex blend 30 <flex_A> 1 <flex_B> 0.6 <flex_C> 0.25 entity 5 add
```

Replace the example flex names with actual names returned by `mirv_flex list`.

This applies all three controls together to entity 5, blending them over the same 30-tick duration. The result is a combined expression rather than three separately scheduled changes.

The `add` mode is useful here because it layers the named controls over the existing expression while leaving unspecified flexes unchanged. This makes it possible to build on an existing expression without unintentionally fading out other custom controls.

### Choosing how flexes blend

The system provides three blending modes:

- **Restore** is the default. It blends the named controls while returning unspecified custom flex overrides to the game's expression.
- **Replace** takes control of the complete expression. Flexes you don't specify are set to zero until released.
- **Add** layers the supplied flexes over the current expression while leaving unspecified controls unchanged.

For most expressions, start with the default behavior. Use `add` when deliberately combining several controls or building on an existing custom expression.

## 3. Schedule an expression at a specific demo tick

The duration passed to `mirv_flex blend` is not the tick at which the expression starts. The command normally begins at the current demo position.

To place an expression at an exact point in the demo, schedule it with `mirv_cmd addAtTick`:

```text
mirv_cmd addAtTick 9000 mirv_flex blend 30 AH 1
```

This starts the 30-tick blend at demo tick 9000.

You can use the same approach with a stacked expression:

```text
mirv_cmd addAtTick 9000 mirv_flex blend 30 <flex_A> 1 <flex_B> 0.6 <flex_C> 0.25 entity 5 add
```

You can schedule additional expressions at later ticks to create a changing performance. Scrubbing the demo evaluates the scheduled changes at their corresponding times.

## 4. Direct the character's gaze

Facial expressions are only part of the performance. You can also control where a character looks.

Use `mirv_eyes blend` to transition toward an absolute local gaze direction:

```text
mirv_eyes blend 30 15 -10
```

The values represent local yaw and pitch. Positive yaw looks left, and positive pitch looks down. The default eye limit is 30 degrees.

As with facial flexes, the first argument is the blend duration in ticks or seconds, not an absolute demo tick.

To add an offset to the current gaze instead of setting an absolute direction, use:

```text
mirv_eyes offset 30 5 0
```

To schedule a gaze change at a particular demo tick:

```text
mirv_cmd addAtTick 9000 mirv_eyes blend 30 15 -10
```

## 5. Make a character look at another player

For a more natural interaction, you can make one character track another recorded entity.

For example:

```text
mirv_eyes track 5 entity 3
```

This makes entity 3 look toward entity 5.

You can also specify the target bone and adjust the tracking behavior:

```text
mirv_eyes track 5 entity 3 bone head offset 0 0 0 smooth 0.12 speed 360 deadzone 0.25 lost hold
```

The example uses the target's head bone and enables smoothing, a maximum turning speed, a small deadzone and a hold behavior when the target is lost.

Tracking can be useful for conversations, reactions and shots where two players interact. It saves you from manually animating every change in gaze direction.

## 6. Combine facial expressions and eye direction

Flexes and eye controls are independent, so you can use them together.

For example, you could:

1. Schedule a combination of facial flexes at a particular demo tick.
2. Schedule an eye-direction change at the same tick.
3. Add another expression or gaze change later in the scene.
4. Scrub through the demo to check the result.

For precise timing, keep the facial and eye changes aligned with the moment you're trying to emphasize.

You can also schedule other console actions alongside these animations using the command system. The [Camera Sequence guide](CAMERA_SEQUENCE_GUIDE.md) explains how to use Command markers in the Sequencer.

## 7. Release your overrides

When you finish experimenting, you can return control to the game's normal facial animation and gaze behavior.

For facial flexes:

```text
mirv_flex release 15
mirv_flex clear
```

For eye direction:

```text
mirv_eyes release 15
mirv_eyes clear
```

The `release` commands blend control back to the game over the specified duration. `clear` removes the corresponding overrides.

Use the status commands to inspect the current state:

```text
mirv_flex stats
mirv_eyes stats
```

## Important limitations

Not every character model exposes the same flex controls. Always inspect the model before using a flex name.

Eye control also depends on the availability of the required game hook. Some game builds may not support it.

These tools modify rendered playback rather than the underlying demo. Keep the original demo unchanged and use the animation commands or saved command schedules to reproduce your work.

---

For the full command syntax, blending behavior, tracking options and additional examples, see the [TF2 Facial Animation command reference](TF2_FACIAL_ANIMATION.md).

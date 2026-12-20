# TF2 facial animation

The `mirv_flex` and `mirv_eyes` commands animate Team Fortress 2 character facial expressions and eye direction while viewing a demo. Changes are evaluated against demo time, so they can be reviewed while scrubbing and scheduled for specific moments. They change the rendered presentation; they do not rewrite the original demo.

## Facial flexes

First, make the character model visible in the demo and list its available flex controls:

```text
mirv_flex list
```

You can provide a model-name filter with `mirv_flex list [filter]`. The command lists flex names observed on the latest or matching model.

Blend one or more flexes at a demo time:

```text
mirv_flex blend 30 AH 1
mirv_flex blend 0.5s AH 1 entity 5
```

Replace `AH` with a name returned by `mirv_flex list`. Time can be expressed in demo ticks (such as `30`) or seconds with an `s` suffix (such as `0.5s`); `0` applies the change immediately. The optional `entity` argument limits the change to one entity. Entity-specific values take precedence over global values.

The blend mode controls how the supplied flexes interact with the live expression:

- **restore** (default) blends the named flexes while returning unspecified flexes to the game's expression.
- **replace** takes ownership of the full expression; unspecified flexes are set to zero until released.
- **add** layers the named flexes over the current expression and leaves unspecified flexes unchanged.

Release selected flexes or all overrides:

```text
mirv_flex release 15
mirv_flex release 15 entity 5 AH
mirv_flex clear
mirv_flex stats
```

## Eye direction

Set a keyframed local gaze direction:

```text
mirv_eyes blend 30 15 -10
mirv_eyes offset 30 5 0
```

The first command sets an absolute local yaw and pitch; the second adds an offset to the current gaze. Positive yaw looks left and positive pitch looks down. Values are clamped to the model's default 30-degree eye limit.

You can also make a character look toward another recorded entity:

```text
mirv_eyes track 5
mirv_eyes track 5 entity 3 bone head offset 0 0 0 smooth 0.12 speed 360 deadzone 0.25 lost hold
```

The first entity index is the target. The optional `entity` argument selects which character is looking. Tracking defaults to the target's head bone (or an origin-plus-height fallback), 0.12-second smoothing, a 360-degree-per-second speed limit, a 0.25-degree deadzone and holding the last direction when the target is lost. The offset values are forward, left and up in the target bone's local axes.

Hand control back to the game's live gaze, clear custom animation, or inspect the current state:

```text
mirv_eyes release 15
mirv_eyes clear
mirv_eyes stats
```

## Scheduling

Both command families can be scheduled at a precise demo tick with the command system:

```text
mirv_cmd addAtTick 9000 mirv_flex blend 30 AH 1
mirv_cmd addAtTick 9000 mirv_eyes blend 30 15 -10
```

Use `mirv_flex` and `mirv_eyes` without arguments for the full syntax and current runtime status. Some models expose different flex controls, and an eye-control hook may be unavailable on unsupported game builds.

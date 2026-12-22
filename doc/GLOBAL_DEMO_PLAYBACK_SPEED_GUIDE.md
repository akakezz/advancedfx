# Using Global Demo Playback Speed

Global Demo Playback Speed changes the speed of actual demo playback. It can be used to create slow-motion or fast-motion footage while keeping your recording frame rate independent.

Unlike Scene Cache's preview-speed controls, this feature changes the demo itself. Audio playback follows the same time scale, including the corresponding pitch change.

## Before you begin

The feature only works with recognized engine builds. Unknown builds are rejected rather than patched speculatively.

Load a demo and seek to the part you want to record.

## Enable global playback speed

When preparing a recording:

1. Open HLAE Studio's **Capture** workspace.
2. Find the **Global demo playback speed** section.
3. Enable **Enable global demo playback speed and pitch**. This checkbox must be enabled before recording; it is disabled while a recording is active.
4. Set the desired speed using the `mirv_timescale` console command.

You can also set the speed directly with the console command before starting a take:

```text
mirv_timescale 0.5
```

The command controls actual demo playback. It does not start, resume, or seek the demo for you.

## Choose a playback speed

Use `mirv_timescale` with a numerical value:

| Command | Result |
| --- | --- |
| `mirv_timescale 1` | Normal playback speed |
| `mirv_timescale 0.5` | Half speed |
| `mirv_timescale 2` | Double speed |
| `mirv_timescale 0.25` | Quarter speed |
| `mirv_timescale 0` | Freeze the demo |

The supported numerical range is `0.05` to `8`, with `0` available for a native freeze.

Negative values are not supported. This is not a reverse-playback feature.

You can change the numerical speed while a recording is in progress. For example:

```text
mirv_timescale 1
mirv_timescale 0.5
mirv_timescale 1
```

This lets you move between normal speed and slow-motion within the same take. You do not need to stop and restart recording for each change.

## Keep your capture frame rate independent

Global Demo Playback Speed changes how quickly the demo simulation advances. It does not change your capture frame rate.

For example, suppose you want to record a five-second section of a demo at 60 FPS:

- At `1x`, the section takes approximately five seconds to play back, producing about 300 frames.
- At `0.5x`, the same section takes approximately ten seconds to play back, producing about 600 frames.

Keep your capture FPS, `host_framerate`, and output stream frame rate at the values you want for the finished video. You generally do not need to lower the recording frame rate to create slow motion.

Audio follows the changed playback speed as well. At half speed, for example, playback lasts longer and the pitch is lower. This is playback-speed adjustment, not pitch-preserving time stretching.

## Return to normal playback

To return to normal speed without disabling the feature, use:

```text
mirv_timescale 1
```

To restore the stock engine behavior and turn the feature off entirely, stop any active recording first, then run:

```text
mirv_timescale off
```

You can inspect the current feature state and actual demo speed with:

```text
mirv_timescale status
```

## Global playback speed and Scene Cache

These are two separate systems:

- **Global Demo Playback Speed** changes actual demo playback and affects recording.
- **Scene Cache preview speed** changes how you browse previously captured scene history. Its cached speed and reverse controls do not change the actual demo playback speed.

Use Global Demo Playback Speed when you want the recorded demo itself to run slower or faster. Use Scene Cache when you want to inspect or navigate already captured scene history.

## Troubleshooting

If the demo continues at normal speed or the command reports that the engine build is not recognized:

1. Check that the feature is enabled in the Recording controls when recording.
2. Run `mirv_timescale status` and inspect the reported state and actual demo scale.
3. Check the supported-build information in the technical reference.
4. Where available, use `mirv_timescale scan` for a read-only signature scan when investigating build compatibility. The technical reference documents its supported configurations.

The scan command does not enable the feature or make an unsupported build compatible. Do not attempt to force the patch on an unrecognized engine build.

For detailed compatibility information, signature verification, and the validation procedure, see the [Global Demo Playback Speed technical reference](CINEMATIC_TIMESCALE.md).

# Recording Your First Video

HLAE Studio's Capture workspace does more than record ordinary gameplay footage. It also supports custom native recording resolutions, temporal sampling, and separate render passes for compositing.

This guide covers the essentials, including the features that are particularly useful when preparing footage for video editing.

## 1. Install FFmpeg before recording

Make sure FFmpeg is installed in HLAE's files before attempting to record. This is a required prerequisite regardless of the selected recording profile.

Without it, HLAE may still produce the separate audio WAV file but fail to produce the video output. If a recording contains audio but no video, check the FFmpeg installation before troubleshooting profiles or other capture settings.

## 2. Open the Capture workspace

Start TF2, open HLAE Studio with **F8**, and switch to **Capture**.

The workspace keeps recording status and the **Start Recording** and **Stop** controls visible above its settings. The sections can be expanded individually, and the navigation shortcuts take you directly to each section.

## 3. Choose an output location and recording profile

Under **Output**, set **Record path** to the directory where your recordings should be stored. Use **Browse...** to select a directory or enter a path and press **Set**. **Open recordings folder** opens the current destination.

The **Output naming** section provides two optional fields:

- **Folder name** determines the subfolder used to organize recordings. Leave it empty to place completed video files directly in the record directory.
- **Video file name** determines the base filename. You do not need to include the extension; HLAE retains the extension specified by the recording profile.

Both fields support naming variables. For example, use `{demo}` as the folder name and `{map}_{startTick}_{index}` as the video filename to organize recordings by demo and identify each take. The index starts at 1 within its destination folder.

Under **Profiles**, choose a **Record screen profile**. This determines the output format and encoding settings. HLAE provides built-in profiles, and you can duplicate a built-in profile to create an editable copy later.

For your first recording, start with a suitable built-in profile rather than changing encoder options immediately.

## 4. Configure capture FPS and temporal sampling

Under **Recording**, set **Capture FPS (input)** to the rate at which HLAE should capture gameplay frames.

It is important to distinguish this from a sampler profile's **Output FPS**. Capture FPS controls the input sampling rate, while Output FPS determines the final frame rate produced by the sampler.

For example, capturing at 480 FPS with a sampler output of 60 FPS gives the sampler eight input frames for each output frame. The sampler's exposure and strength settings determine how those samples are combined.

This makes higher input rates useful for temporal supersampling and smoother motion effects without requiring the final video to have an extremely high frame rate. The game still has to produce the frames; HLAE cannot force the engine to render frames faster than it is capable of.

For an ordinary recording, you can use a non-sampler profile and keep the capture rate appropriate for your desired output.

Capture FPS is separate from demo playback speed. On supported TF2/TF2C builds, the **Enable global demo playback speed and pitch** option controls demo speed and pitch independently. See the [Global Demo Playback Speed guide](CINEMATIC_TIMESCALE.md) for details.

## 5. Record at a custom native resolution

One of the most useful Capture features is **Recording resolution**.

Rather than recording at your usual game resolution and scaling the footage afterward, HLAE can request a custom engine-native windowed resolution. The captured video uses that actual resolution; it is not simply an upscaled recording.

To use it:

1. Run TF2 in **windowed mode**.
2. Expand **Recording resolution**.
3. Choose a preset or select **Custom** and enter the desired width and height.
4. Keep **Fit preview to monitor** enabled if you want the larger render to fit on your monitor.
5. Click **Apply resolution** and wait for HLAE to confirm the requested dimensions.
6. Start recording once the resolution has been applied successfully.

Use **Restore original resolution** when finished. **Refit preview** is available if the preview window needs to be fitted again.

This feature is session-local and cannot be changed while recording. The requested dimensions must also be supported by the game, GPU and selected recording profile. A GPU's maximum texture size does not guarantee that a particular encoder can handle the same dimensions.

## 6. Record separate render passes for compositing

The **Passes** section is particularly valuable when preparing footage for editing and compositing.

Instead of recording only the finished game image, HLAE can capture selected parts of the scene as separate outputs:

- **Base / world** contains the remaining scene after selected elements are isolated.
- **Players** isolates players and related models.
- **Viewmodel** separates the first-person weapon and arms.
- **HUD** captures the game's HUD separately.
- **Depth** records auxiliary scene-depth information.
- **Record full scene reference** optionally records an untouched version of the scene alongside the other outputs.

Selecting an isolate automatically enables Base by default. You can disable Base for an isolate-only setup, or use **Reset separate outputs** to return to ordinary recording.

Every enabled pass is written into its own named subfolder within the same take. The passes share the recording clock and selected screen profile, so they correspond to the same demo frames rather than advancing the demo independently.

### Transparent isolated passes

For compositing, enable **Transparent isolated passes** to produce transparent versions of the supported isolated outputs.

Choose a recording profile that can preserve alpha. For example, HLAE's **ProRes 4444** profile supports alpha, while ordinary H.264/H.265 profiles may discard it.

There is also an NVIDIA NVENC profile that writes a color video alongside a synchronized grayscale alpha-mask video. In an editor, the mask can be used as a luma matte for the corresponding color footage.

The **Isolated pass background** setting lets you choose the background used by isolated outputs when transparency is disabled.

The Depth pass is auxiliary grayscale distance data, not a floating-point depth buffer: nearer surfaces are darker and farther surfaces are lighter. Shadows are not separated into their own pass.

**Important:** Separate passes are useful compositing isolates, not a perfect mathematical decomposition of every game frame. Some effects depend on the original scene background, and shadows are not separated. Reconstructing the untouched scene from the individual layers can therefore differ from the full-scene reference.

These pass features are experimental and depend on the available game interfaces, depth support and selected output profile. Check the recording result in your editor rather than assuming every effect will composite perfectly.

## 7. Configure audio and recording behavior

Under **Audio**, enable **Record separate WAV audio** to capture the game's audio alongside the video.

When the selected screen profile supports it, **Merge WAV audio into video** combines the audio with the video output without re-encoding the video. This option is not available for every profile or output arrangement. The separate WAV is retained when merging is unavailable or unsuccessful.

Under **Recording**, you can also enable **Hide HUD** and configure a **Record hotkey**.

The **Recording behavior** options automate common actions:

- **Auto-resume demo on start** resumes demo playback when recording begins.
- **Auto-pause demo on stop** pauses playback when recording ends.
- **Close menu on start** closes the overlay when recording begins.
- **Stop recording when opening menu** stops the recording when you open the overlay.

These are particularly useful when recording demos and keeping the overlay out of the footage.

The optional GPU screen-capture backend is experimental and supports a narrower set of recording configurations. It does not currently support separate render passes, depth or matte capture. See the [GPU screen capture guide](GPU_SCREEN_CAPTURE.md) before enabling it.

## 8. Start recording and check the result

Click **Start Recording** when everything is ready. If the overlay closes automatically, reopen it with **F8** and click **Stop** when finished.

HLAE finalizes the output after recording stops. Check the destination directory for the video, any separate audio, and any pass folders you enabled.

If an output is missing or an encoder fails, open **Diagnostics** and inspect **Recording log / timings**. The log reports output paths, encoder messages and exit codes, which can help identify problems such as a missing FFmpeg installation or an unsupported output configuration.

---

Once you are comfortable with ordinary recording, experiment with custom resolutions, temporal sampling and separate passes. They open up considerably more control in post-production than a conventional gameplay recording.

For more detailed information, see the specialized guides in the [Documentation Index](../DOCUMENTATION.md), including [Native recording resolution](TF2_RECORDING_RESOLUTION.md), [Separate-pass compositing](TF2_PASS_COMPOSITING.md) and [Experimental GPU screen capture](GPU_SCREEN_CAPTURE.md).

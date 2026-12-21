# Scene Cache: Capturing and Previewing a Demo

Scene Cache lets you record selected information about the game world while watching a demo, then inspect that captured history independently of normal demo playback.

This is especially useful for reviewing player movement, inspecting object positions, previewing camera paths against previously captured scenes, and navigating moments that would otherwise require repeatedly playing through the demo.

## 1. Open Scene Cache

Start a TF2 demo and open HLAE Studio with **F8**.

Switch to **Playback Tools → Scene Cache**.

Scene Cache is divided into four sections:

- **Capture setup** controls what information gets recorded.
- **Preview** controls how recorded history is displayed and navigated.
- **Memory** manages the history budget and shows how much data is retained.
- **Diagnostics** provides information about capture performance and recorded data.

Capture and preview are separate operations. You must record an interval before you can inspect its history.

## 2. Choose what to capture

Open **Capture setup** and choose the categories you want to record.

Scene Cache can capture much more than basic player positions:

- **Player models** records animated character poses, including bone transformations. This is optional and uses more memory than basic player snapshots.
- **Projectiles** records visible networked projectile models and their movement. Particle trails and explosions are not captured as historical projectile models.
- **Weapons** and **Cosmetics** capture visible held and loose items. First-person viewmodels, hidden inventory weapons and particle-only cosmetic effects are not included.
- **Ragdolls** records character corpses.
- **Gibs** records detached body parts and recognized debris.
- **Buildings** records buildings such as sentries, dispensers, teleporters and sappers.
- **Props / objectives** captures supported objects such as model-based doors, payload carts, pickups and other visible model entities.

You can also use **Player filter (optional)** to restrict player bodies and their held gear to selected players. This can reduce memory usage when you only need to inspect a particular player. The filter does not restrict projectiles, ragdolls, gibs, buildings, props or loose items.

Start with the categories relevant to your shot. You do not need to record everything. Changing capture options affects future frames only; record the interval again to add categories that were not enabled earlier.

## 3. Record a section of the demo

Once your capture options are configured:

1. Position the demo before the section you want to capture.
2. Press **Start recording** in Scene Cache.
3. Play the actual demo forward through the section.
4. Stop the capture once the desired interval has been recorded.

Scene Cache continues recording with the overlay closed.

You can also configure **Capture tick range** when you know the interval you need. Set its inclusive start and end ticks, then press **Start recording** and play the actual demo from before the start tick. Capture waits until the starting tick and stops at or beyond the ending tick.

The range does not start playback or seek the demo for you. You must still play through the interval.

**Important:** Avoid fast-forwarding or jumping around while capturing, since discontinuous playback can leave gaps in the recorded history. Backward capture begins a new interval. For a clean new capture after seeking, stop recording, seek to the desired starting point, clear the old history, and start again.

## 4. Preview recorded history

After capturing the section, pause or freeze actual demo playback.

Enable **Cached preview** above the timeline.

You can now scrub the Sequencer playhead or enter a tick using **Go to tick** to inspect the recorded scene at that time.

The cached playhead and actual demo position are independent:

- Moving the cached playhead inspects recorded history without seeking the real demo.
- The gray marker on the Scene Cache track indicates the actual demo position.
- **Seek actual demo here** explicitly seeks normal demo playback to the selected cached tick.

This distinction is important. Cached preview is not simply another way of seeking the demo. It evaluates recorded information without asking the game to recreate the entire scene at that historical moment.

### Previewing models and movement

Enable **Draw cached models** to display captured character and object poses as wireframes. This works independently of **Show path**, and the live game models remain visible.

If you want to inspect player positions, enable **Show path** to draw the cached player boxes.

**Smooth cached animation** is enabled by default. It interpolates recorded character poses between captured samples. Disable it to compare against the nearest recorded poses. Smoothing cannot fill missing capture intervals or recreate animation data that was never recorded.

For additional movement visualization, enable **Movement trails**. You can choose the trail duration and which captured categories to display. Trails use existing cached data, so enabling them does not require another capture.

**Draw cached bounds** is a separate option from model drawing and path display. It can show the recorded bounds even when wireframe models are disabled.

## 5. Use Scene Cache with camera tools

Scene Cache is especially useful when working on camera shots.

Enable **Preview path** to evaluate the active camera path using the recorded client time while navigating cached history. This lets you inspect how a shot moves through the captured scene without replaying the demo.

Camera attachments can also use cached entities. Create the attachment while viewing the live demo, then record the target entity. For a bone attachment, enable **Player models** so the required bone poses are captured. Afterward, enable Cached preview and select the attached camera to inspect it against the recorded target.

If the target was filtered out, is missing from the captured interval, or does not have the required bone data, the attachment may be unavailable at that cached time.

## 6. Manage memory and capture duration

Scene Cache retains a limited amount of history rather than storing an unlimited recording.

The default **Scene budget MiB** is 64 MiB. When the cache reaches its budget, the oldest frames are evicted to make room for newer ones.

The **Memory** section shows payload usage and the retained time span. Increase the budget when you need to retain a longer interval or capture more detailed model poses. More active entities and additional capture categories can use the budget faster.

The displayed payload usage is an estimate of retained cache data, not the game's total memory consumption.

Use **Clear** when you want to discard the current history and begin a fresh capture. Opening or restarting a demo also clears the cache.

## 7. Understand the limitations

Scene Cache records observed information; it does not recreate the full game simulation.

It does not restore historical audio, particles, physics simulation or every visual effect. Dormant or missing entities may have gaps in their history, and some models or bones may not be available for capture or smooth interpolation.

Supported brush doors and moving map geometry can also be represented using cached surface wireframes when the map's BSP geometry is available in a supported format. Unsupported geometry may fall back to recorded bounds.

The **Diagnostics** section can help identify capture cost, unavailable model data and animation interpolation issues. It is worth checking when something does not appear as expected.

Scene Cache is best understood as a way to inspect and visualize recorded scene information, rather than a complete reconstruction of the original game at every instant.

---

Scene Cache becomes particularly powerful when combined with HLAE's camera tools. You can capture an interval, inspect its historical scene, and use camera paths or attached cameras to evaluate shots without repeatedly replaying the same section.

For more advanced information, see [Camera Editing and Sequencing](CINEMATIC_CAMERA.md), which covers Scene Cache behavior, camera integration, memory management and navigation commands.
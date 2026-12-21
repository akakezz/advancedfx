# Experimental: Player Repair

Player Repair is an experimental tool for correcting corrupted player movement during demo playback.

It can reconstruct a selected player's **position** and **eye angles** over a marked interval using original samples captured before and after the problem. It does not modify the demo file or repair character animations, bones, or other player state.

This feature is intended for specific playback problems, not general-purpose movement editing.

## 1. Collect the player's original movement

Open HLAE Studio with **F8**, then navigate to **Playback Tools → Player repair**.

The workflow is organized into three stages: **Collect**, **Mark & inspect**, and **Compare**.

In **Collect**:

1. Select the affected player using **Repair player**.
2. Make sure the correct demo is loaded. Use **Choose playing demo file...** when necessary. Selecting the file identifies the demo for the repair session; it does not restart playback.
3. Start with **Start new player collection**.
4. Let the actual demo play through the affected section, including some good movement before and after the problem.
5. Press **Stop player collection** when you have collected enough samples.

Starting a new collection replaces the previous samples and repair marks.

You do not need to index the demo in the Demo Library. Player Repair collects the selected player's movement directly during playback.

**Important:** Collect original movement from the same demo you intend to repair. The tool relies on samples surrounding the affected interval. A collection containing only the corrupted section may not provide enough information to reconstruct it.

## 2. Mark and inspect bad samples

Open **Mark & inspect**.

The Player Repair timeline displays the collected samples and marked repair intervals. Drag across the timeline to select the interval you want to investigate.

You can also use the **Sample inspector** to examine individual recorded samples:

- Enable **Follow demo tick in samples** to follow the current playback position.
- Disable it to inspect a specific tick manually.
- Use **Previous sample** and **Next sample** to move between collected samples.
- **Use sample as repair range** creates a single-tick selection for closer inspection.

Under **Repair range**, specify the first and last ticks to exclude. You can also use **Start at playhead** and **End at playhead** to use the current demo position.

Choose the channels you want to reconstruct:

- **Position** replaces the player's recorded position.
- **Eye angles** replaces the player's recorded pitch and yaw.
- **Position + eye angles** reconstructs both.

Enable **Smooth bounded reconstruction** for a smoother interpolation between the original samples surrounding the excluded interval. Disable it to use linear interpolation instead.

Click **Exclude marked player samples** to add the range.

The timeline and marked-repair list report whether each range is **Ready**, **Partly blocked**, or **Blocked**. Hover over timeline ranges for more information.

### Understanding repair boundaries

Player Repair needs valid original samples on both sides of an excluded interval.

It will refuse to reconstruct a channel when the surrounding samples cannot safely be connected. Common reasons include:

- Missing original samples before or after the interval.
- An anchor gap exceeding the configured maximum bridge.
- A recorded life-state boundary.
- A manually protected discontinuity.

Open **Advanced repair boundaries** to inspect and adjust the **Maximum bridge (ticks)** setting.

You can also select a sample and use **Toggle discontinuity at sample** to prevent reconstruction across an intentional jump or teleport. This protects genuine movement changes from being mistaken for corrupted data.

Use **Undo player repair** and **Redo player repair** to revise your edits.

## 3. Compare original and repaired playback

Open **Compare** once your marked ranges are ready.

Enable **Apply marked player repairs** to activate the reconstruction during playback.

Use the comparison buttons:

- **Compare original from before range** disables the repairs and plays through the selected interval.
- **Compare repaired from before range** enables the repairs and plays through the same interval.

Both comparisons seek to 66 ticks before the marked interval and begin playback at normal speed.

Watch the selected player and compare the two results. You can check the status counters to see how many player updates were substituted and how many actually changed numerically.

These counters confirm that replacement is occurring, but they do not establish that the result looks correct.

**Whenever you change a repair range or its settings, compare the result again.** Changes to the repair definition do not retroactively rebuild playback that has already occurred.

## 4. Save and load your work

Player Repair can save collected samples and repair edits to an XML file.

In **Collect**, use **Save player repair** to save your work or **Load player repair** to restore a previous collection.

The saved file includes the original samples, the associated demo and player identity, excluded intervals, reconstruction settings, and protected discontinuities.

This lets you revisit and refine repairs without collecting the same section again. Continue working with the matching demo and player.

## 5. Important limitations

Player Repair is experimental and should be used with care.

It only reconstructs player position and eye angles. It does not repair bones, animation sequences, or other recorded player state.

Reconstruction is bounded by the available original samples and safety checks. Large gaps, intentional discontinuities, life-state changes and missing samples can prevent a repair from being applied.

Most importantly, Player Repair changes the rendered playback state; it does not rewrite the original demo. Keep your original demo and saved repair files so you can revisit your work.

---

For now, treat Player Repair as an experimental correction tool rather than a guaranteed fix for corrupted demo data.
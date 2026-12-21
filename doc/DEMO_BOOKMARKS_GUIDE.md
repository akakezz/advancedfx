# Saving and Using Demo Bookmarks

Demo bookmarks let you mark specific ticks in a TF2 demo so you can return to important moments later.

Bookmarks use TF2's native bookmark files, so they remain separate from HLAE's event index and collections. They mark a single point in a demo; use [Collections](DEMO_COLLECTIONS_GUIDE.md) when you want to save a longer moment or range.

## 1. Create a bookmark

Open the demo you want to annotate, then open the **Events** tab in HLAE Inspector.

Expand **Demo bookmarks** to see the bookmark editor.

To add a bookmark:

1. Enter a short label in **New description**.
2. Set **New bookmark tick** to the tick you want to mark.
3. Click **Use playhead** to use the demo's current position.
4. Click **Add bookmark**.

The tick is initialized from the current playhead when the editor is opened. If you leave the description empty, HLAE uses **General** as the label.

## 2. Browse bookmarks across your demos

To find bookmarks without opening each demo individually:

1. Open the **Demo Library** workspace.
2. Select the **Bookmarks** tab.
3. Choose **All source folders** or a specific folder from **Bookmark source folder**.
4. Use the search field to find a label, demo name, folder, or tick.

The list includes native bookmarks from your configured source folders. It does not require the demos to be indexed first.

Single-click a bookmark to select it and open its demo's bookmark editor. Double-click a result to open the demo and seek to that bookmark.

If TF2 or another application has changed the bookmark files while HLAE is open, click **Refresh bookmarks** to reload the browser.

## 3. Edit or remove a bookmark

Select a bookmark to open its editor.

You can change its **Description** or **Bookmark tick**, then click **Apply bookmark edits** to save the changes.

To remove it, click **Delete bookmark...** and confirm the deletion.

The **Seek with lead-in** option is useful when you want to land a little before the bookmarked moment. It is off by default; when enabled, adjust **Lead-in (ticks)** to choose how far earlier to seek.

## A note about your demo files

HLAE updates TF2's bookmark support files when you add, edit, or delete a bookmark. It does not modify the original `.dem` recording.

If TF2 or another application changes those files while HLAE is open, HLAE detects the change and prevents an outdated editor from overwriting it. Reload the TF2 files before trying again.

**Tip:** Use bookmarks for individual points you want to revisit. Use [Collections](DEMO_COLLECTIONS_GUIDE.md) to gather demos and longer in/out ranges for a future video.

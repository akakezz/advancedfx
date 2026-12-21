# Organizing Demos and Moments with Collections

Collections help you keep track of demos and gameplay moments you might want to use in a video later.

A collection can contain entire demos or individual moments. These are references to your original recordings, not copies, so organizing a collection does not modify your `.dem` files or native TF2 bookmarks.

## 1. Create a collection

1. Open the **Demo Library** workspace.
2. Select the **Collections** tab.
3. Enter a name in **New collection name...**.
4. Optionally add a description.
5. Click **Create collection**.

Select the collection in the list to view and edit it.

## 2. Add a gameplay moment

You can save a moment from an event, a bookmark, or the current demo playhead.

**From Event search:**

1. Open **Event search** and select the event you want to keep.
2. Open **Collections**.
3. Select the collection where you want to save it.
4. Click **Add selected event as moment**.

**From a bookmark:**

1. Open the **Bookmarks** tab and select the bookmark.
2. Open **Collections**.
3. Select the collection.
4. Click **Add selected bookmark as moment**.

You can also click **Add active playhead as moment** to save the current position in the playing demo.

By default, a moment is saved as a single tick. To save a range instead, set **Moment out tick (-1 = point)** before adding it. The range includes both its In and Out ticks.

## 3. Add an entire demo

Collections can also hold references to full demos.

You can add the playing demo with **Add playing demo**, use **Add full demo from selected event** or **Add full demo from selected bookmark**, or choose a file with **Browse for demo file...**.

This is useful when you want to keep a whole match alongside the individual moments you plan to use.

## 4. Edit and revisit saved items

Select an item under **References** to edit its details.

You can change its **Reference title**, add **Description / notes**, and give it a **Rating**. For moment references, you can also adjust the **In tick** and **Out tick**.

Click **Save reference details** to apply your changes. You can also change a reference's star rating directly from its row.

To revisit an item:

- A moment uses **Open and seek** to open its source demo and seek to its In tick.
- A full-demo reference uses **Open demo** to open the recording.

Moment ranges are inclusive. The Out tick is a saved boundary; opening a moment seeks to its In tick and does not automatically play through the range.

## 5. Keep your collections organized

Select a collection to edit its name or description. You can also reorder references using **Move up** and **Move down**.

If a source demo has been moved, select its reference and use **Locate / relink source...** to point HLAE to the new file.

Removing a reference only removes that item from the collection. Deleting a collection removes its references, but never deletes the original demos, native bookmarks, or event caches.

For more about how collections are stored and how their references are tracked, see the [Collections reference](DEMO_COLLECTIONS.md).

**Tip:** Keep collections focused on the material you want to use later. For example, you could make one collection for a particular video, then add the moments and full demos that belong to it.

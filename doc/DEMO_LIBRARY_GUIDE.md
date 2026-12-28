# Demo Library: Finding Gameplay Moments

The Demo Library helps you find interesting moments in your TF2 demos without having to watch every match from beginning to end.

You can search across multiple demos, narrow down the results using filters, inspect individual events, and save moments you want to revisit later.

## 1. Add your demos

Before searching, you need to add the folders containing your demos to the library.

1. Open HLAE Studio and select the **Demo Library** workspace.
2. Open the **Library** tab.
3. Click **Add demo folder...** and select the folder containing your TF2 demos.
4. The library will scan that folder and its subfolders for `.dem` files.

Folder discovery runs in the background, including the first scan when you open the Library tab and later scans started by **Refresh folders**. The overlay remains usable while HLAE searches the configured folders and their subfolders for `.dem` files. The **Scanning demo folders...** status indicates that discovery is still running. Use **Cancel folder scan** to stop an active discovery pass; an incomplete scan is not published as a new catalogue.

Once the scan completes, your demos appear under **Source folders and cache management**. Expand a source folder to see its demos. Folder discovery is separate from event indexing; wait for the scan to finish before starting an indexing batch.

Each demo has a checkbox controlling whether it should be included in future indexing batches. Demos are enabled by default, but you can uncheck individual files or use **Enable all** and **Disable all** for an entire folder.

## 2. Index your demos

The library needs to process your demos before it can search their gameplay events.

Click **Index enabled pending demos** to start indexing.

HLAE will show the current file and indexing progress. You can also cancel the batch if necessary.

The first indexing pass may take some time, depending on the number and size of your demos. Once completed, the results are cached, so unchanged demos don't need to be processed again.

**A useful tip:** When you add new demos to an already registered folder, click **Refresh folders** to discover them before starting another indexing batch.

## 3. Search for gameplay moments

Once your demos have been indexed, open the **Event search** tab.

Start by choosing your search scope:

- **All source folders** searches every configured demo folder.
- Selecting an individual folder restricts the search to that exact source folder.

Enter a search term in the text field. You can search for player names, weapons, event names, or other text found in the indexed event information.

When you're ready, click **Search indexed demos**.

![Demo Library Event search showing filters, search results, and selected event details](images/demo-library-search.png)

The results appear on the right, with information such as the map, source folder, demo filename, tick, event category, and event description.

## 4. Narrow down your results

Having trouble finding exactly what you're looking for?

Expand **Advanced filters** to narrow the search.

You can filter by:

- Demo filename or map.
- Event name or status effect.
- Player name or weapon.
- Attacker, victim, and assister.
- Player class and team.
- Gameplay moment, damage source, critical status, and kill method.
- Event categories and tick range.

You don't need to use every filter. Start with one or two useful criteria and add more only when necessary.

The available results depend on the information retained during indexing. Some routine activity can be excluded by the selected indexing profile.

## 5. Inspect and open an event

Selecting a result lets you inspect its recorded information in the **Selected event** panel.

There is an important distinction between selecting and opening a result:

- **Single-click** selects the event for inspection.
- **Double-click** opens the corresponding demo and seeks to that event.
- **Open and seek to event** performs the same navigation explicitly.

This lets you browse results without constantly interrupting your current demo playback.

## 6. Save a moment for later

Found something worth keeping?

With an event selected, look below its details for **Add to collection**.

Choose an existing collection and click **Add moment**. The selected event will be saved as a moment reference at its tick.

You can also click **New collection...** to create a collection and add the moment in one step.

Collections are useful for gathering material you might want to use in a video later. They reference your original demos rather than copying or modifying them.

For more information, see the [Collections guide](DEMO_COLLECTIONS_GUIDE.md).

## A few more things to explore

The Demo Library has more than just event search:

- **Bookmarks** lets you browse and manage native TF2 demo bookmarks. See the [Demo Bookmarks guide](DEMO_BOOKMARKS_GUIDE.md).
- **Collections** lets you organize demos and interesting moments into named groups. See the [Collections guide](DEMO_COLLECTIONS_GUIDE.md).
- **Browse indexed events by category** helps you discover the types of events available in your indexed demos.

For more detailed information about event categories, indexing behavior, and search filters, see the [Demo Library search reference](DEMO_LIBRARY_SEARCH.md).

**Happy hunting!**

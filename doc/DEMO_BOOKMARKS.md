# Native TF2 demo bookmarks

This document describes Milestone 6, Stage 1 of the HLAE Demo Library.
Native TF2 bookmarks remain compatible with the game's existing demo support
files; HLAE does not replace them with a private bookmark database.

## Native file layout

TF2 uses two related text/data files in the demo recording folder:

- `_events.txt` is a folder-wide, human-readable listing. A bookmark line has
  the form `[YYYY/MM/DD HH:MM] Bookmark <label> ("<demo basename>" at <tick>)`.
  The `>` lines in the supplied examples are preserved as separators. Each
  bookmark record contains its demo basename and tick, so the library does not
  rely on the separators to identify a demo.
- `<demo basename>.json` is the per-demo event document. Bookmark records are
  objects in its `events` array with `name` equal to `Bookmark`, a native
  `value` field (commonly `General`), and `tick` equal to the demo tick. Other
  event types can share this array. The JSON `value` is not treated as the
  user-facing description; `_events.txt` carries that description.

The bookmark browser reads both sources. Matching entries are combined into
one result by demo basename and tick (the JSON event index is retained for
precise selection), while JSON-only and master-list-only entries remain
visible. The master listing's label is authoritative when a matching entry
exists. JSON-only entries use `General` as a neutral fallback because their
JSON `value` is category metadata rather than a reliable custom description. `_events.txt` provides
the display/recording timestamp. If the JSON does not exist, the library can
recover bookmarks from the master listing. If one file has extra entries, the
library retains those entries and merges them during the next save rather than
silently discarding them. Duplicate bookmarks at the same tick are allowed and remain separate entries.
When duplicate JSON events share a tick, they are paired with matching master
entries in original order, so different master descriptions are preserved. When editing an existing bookmark, HLAE updates
its original `_events.txt` line in place; it does not group all of one demo's
bookmarks together, because the master listing can interleave entries from
multiple demos in chronological order. New master-list records are appended.

## Editing and file safety

Creating, editing or deleting a bookmark updates the per-demo JSON and the
folder's `_events.txt`. Existing master-list timestamps are retained when a
bookmark is edited; newly created bookmarks receive the current local date and
time. Non-bookmark objects in the JSON event array, unknown JSON properties,
other demos' master-list entries, killstreak or other event lines, and
separator lines are preserved. The JSON serializer may normalize whitespace
when it writes the file, but it retains the parsed data and object members.

Before saving, the library compares the current file contents with the
fingerprints captured when the files were loaded. If TF2 or another application
has changed either file, the library refuses the edit and asks the user to
reload. This prevents an old editor view from overwriting newer changes.

Both output files are prepared before either is replaced. Existing files are
backed up temporarily as `.hlae-bak`, and writes use `.hlae-tmp` files followed
by replacement. If the second replacement fails after the JSON was written,
the JSON is rolled back from its backup. If rollback itself fails, the recovery
backup is retained and its path is reported. Stale `.hlae-tmp` or `.hlae-bak`
files are never overwritten automatically; the editor warns when it finds
these files, and they must be inspected before attempting another save. A
process or power failure between the two replacements is not a
fully atomic multi-file transaction, so the retained backup is the recovery
path for that case.

The library modifies bookmark records only. It does not delete or rewrite the
source `.dem` file. New labels have control characters and line breaks
normalized to spaces so one bookmark cannot corrupt the line-oriented master
listing.

## Library and active-demo interfaces

The Demo Library's **Demo bookmarks** panel has its own bookmark-results list.
It reads the folder-wide `_events.txt` and each per-demo JSON file from every
configured source root, so it includes JSON-only bookmarks and bookmarks for
demos that have not been indexed or cached. Entries found in both files are
combined rather than duplicated. Each result
shows its source folder, demo filename, label, tick and recorded timestamp;
users can filter the list by exact source root and search across those fields.
This browser does not depend on selecting a demo in the indexed-file list, and
similarly named demos from different games remain distinguishable by source
folder. Selecting a result loads the per-demo JSON editor for that demo.

The panel can add a bookmark at a search-result tick or the current playhead,
edit its label/tick, delete it, and open the demo at that bookmark. Double-
clicking a result opens the corresponding demo and seeks to the bookmark.
Within the selected bookmark's Edit section, **Seek with lead-in** controls
whether that action seeks earlier; **Lead-in (ticks)** adjusts the amount. The
lead-in tick amount is shared with the active-demo Events tab's event lead-in
setting. The checkbox is off by default, preserving exact-tick navigation.
Refresh reloads the folder-wide lists when TF2 or another program changes them
outside HLAE.

The active-demo **Events** tab exposes the same bookmark editor for the
currently indexed demo. It uses the current playhead as the suggested tick and
can seek without reopening the demo.

The Sequencer draws bookmark pins directly in the fixed tick header, below
the zoom bar and above the timeline lanes. Bookmark positioning is independent
of Work range, Demo events, and every other lane. NeoSequencer owns the shared
tick-to-screen transform and exposes small helpers for the clipped header
rectangle, tick-to-X conversion, and the inverse X-to-tick conversion. The
bookmark overlay uses those helpers for both drawing and dragging; it does not
create keyframes, invisible anchors, or a separate timeline row.

NeoSequencer normally clips caller drawing below the header when
`BeginNeoSequencer` returns. It now captures the Sequencer child's original clip
before applying that lane clip, and `GetNeoSequencerHeaderRect` intersects the
fixed header with the saved child clip. The bookmark overlay can therefore
replace the lane clip with the actual header clip without escaping the
Sequencer or drawing over the timebase controls. Bookmarks never add a timeline
row, whether the Demo events lane is shown or hidden. The Demo events lane
remains independently selectable from the Sequencer's Tracks menu.

Each pin has a distinct color and hover tooltip. Pins can be dragged
horizontally to change their tick; the edit is written to the native files on
release, with the same external-change checks used by the bookmark editor.
Double-clicking a pin opens/seeks to its demo and tick, respecting the selected
bookmark's lead-in setting. The pins are user annotations, not evidence that a
game event occurred, and are shown only for the demo currently represented by
the Sequencer.

The Demo events track is visible by default. Older saved layouts that hid the
track are migrated to Shown once; subsequent user visibility choices are
retained.

## Design boundaries

Native bookmarks are separate from indexed events and future Milestone 6
curation data. A bookmark may exist without a reconstructed gameplay event,
and a reconstructed moment does not automatically become a bookmark. The
Demo Library and active-demo Events tab share the same bookmark file service.

Native TF2 bookmarks are point markers because the native JSON event records
contain a single `tick`. A future HLAE curation layer may support in/out ranges
for longer moments, including duration metadata for possible batch recording.
Such ranges must be stored separately rather than invented in the TF2 files.
They are deferred until the collections/curation stages so native bookmark
editing remains fully compatible with TF2.

Future collections, ratings, labels and notes must be stored separately from
the `.didx` event cache. Re-indexing must never delete or overwrite native
bookmarks or other user curation data.

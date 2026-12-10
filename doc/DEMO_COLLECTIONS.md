# Demo Library collections and curation

The collections layer sits above the event index and native TF2 bookmark files.
It stores user-selected material without changing either source.

## Persistent storage

Collections are stored in the HLAE roaming application-data directory at
`DemoLibrary/Curation/collections.dat`. The file is versioned and independent
of `.didx` cache files, `library.roots`, index profiles, and TF2's native
`_events.txt` / per-demo JSON bookmark files. Re-indexing, changing an indexing
profile, clearing a demo cache, or unregistering a source folder does not
remove collection records.

Writes use a temporary file and preserve the previous store as a recovery
backup while replacing it. A leftover recovery backup is not silently
overwritten: HLAE reports it and refuses another write until it is inspected.
If the primary store is missing after an interrupted replacement, startup
restores the backup when possible. The store validates its header, version,
record counts, string bounds, IDs, tick ranges, and ratings before loading.

## Collections and references

A collection has a unique name, an optional description, an optional source
label used only for presentation, and an initial source-folder scope. When a
collection is created while a source folder is selected, that folder is captured
as its initial scope. While the collection is empty, the scope supplies its
automatic label and visibility-filter membership. Once references are added,
the references' actual source folders become authoritative: a single folder
gets its disambiguated label, multiple folders show `Mixed sources`, and a
collection without either references or an initial scope shows `Unassigned`.
A custom source label can be entered without changing any source path or folder
identity.

Collections can be filtered by actual source folder, `Mixed sources`, or
`Unassigned`. This is a visibility filter only: it never moves, deletes, or
rewrites collections. It deliberately uses the references' stored source-root
paths rather than the editable source label, and its selection is remembered
across sessions. A collection with references from more than one source folder
appears under `Mixed sources`, not under an individual folder filter.

A collection contains an ordered list of references. Entries can be:

- **Demo** — a reference to an entire `.dem` file.
- **Moment** — a reference to a single tick or an inclusive in/out tick range.
  An end tick of `-1` means a point moment.

Every reference stores the normalized full demo path and its source-folder
identity, not just a filename. For a file beneath a configured library root,
the deepest matching root is recorded; a manually selected file outside the
configured roots uses its containing directory as the location anchor. This
distinguishes identically named demos in separate game installations. The
record also stores a file-size / modification-time fingerprint, the demo name,
optional map and timing metadata, the reference origin, a user title, notes,
and a 0–5 rating. These fields belong to the curation record, not to the event
cache or native bookmark files.

Changing a file's size or timestamp is reported as a changed source, but does
not destroy the reference or prevent opening it. A missing source is retained
and can be relinked to another `.dem` file. Relinking updates the stored path,
source-root identity, and fingerprint while preserving the moment ticks, title,
notes, and rating. When the replacement is a different path, old map and length
metadata are cleared rather than being presented as facts about the new file.
If the original path is no longer available, HLAE does not silently guess which
similarly named demo is the replacement.

## Library workflow

The **Collections and curated moments** panel supports collection creation,
renaming, description editing, deletion, and reference browsing. Entries can
be added from indexed search results, the selected native bookmark, the active
playhead, or a file picker. A search result or bookmark can be stored as a
point moment; an inclusive out tick can be supplied when adding it or edited
later. Full-demo references can be added independently of indexing and
bookmark existence.

Reference titles, notes, ratings, moment in/out ticks, and ordering can be
edited. Collection and reference descriptions are previewed beneath their names
in the lists. Five-star ratings can also be changed directly from a reference
row; the rating is committed to the collection store immediately. The reference
editor keeps its description field directly below its title. Moment ranges are
inclusive; opening a moment seeks to its In tick, while
Out remains a curation boundary and does not start automatic playback. Entries
can be opened, moments can be sought to their start tick, and missing source
files can be located and relinked. Removing a reference affects
only its collection entry. Deleting a collection removes its references but
never deletes a demo, native bookmark, or event cache.

Native TF2 bookmarks remain separate point annotations. Renaming or deleting a
bookmark does not erase a collection moment that was created from it; the
collection retains its own title and tick range. Conversely, adding a moment
to a collection does not create a native TF2 bookmark.

## Boundaries and future extensions

The first curation version intentionally does not copy footage, extract video,
create new TF2 bookmark records, or modify `.dem` data. A collection reference
is a durable pointer plus curation metadata, not a cached copy of the source.
The collection store format is currently version 3. It reads version 1 and 2
stores without modification, treating newly introduced source-label and
initial-source-scope fields as empty when they are absent. The next successful
write upgrades those files to version 3 while preserving existing
collection/reference content. Future
curation features must preserve this separation and should add explicit
migration/versioning when the on-disk schema changes.

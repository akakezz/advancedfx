# Demo Library taxonomy and search rules

This document is the design contract for the Demo Library's event categories,
search facets, gameplay moments, reconstruction records, autocomplete and cache
behavior. Code changes that affect these areas should update this document and
keep the global Demo Library search and active-demo Events tab in sync.

Native TF2 bookmark file handling and the current bookmark browser are specified
in [DEMO_BOOKMARKS.md](DEMO_BOOKMARKS.md). Bookmark changes must not be mixed
into the indexed event cache or its fingerprint.

## 1. Categories

Every retained event has exactly one primary category. Categories describe the
kind of activity represented by a record; they are not a list of every concept
that may be related to it.

| Category | Includes |
| --- | --- |
| Status effects | Player condition transitions such as Jarate, Mad Milk, Gas Passer, afterburn, bleeding, stun, cloak, invulnerability and buffs |
| Rounds | Round lifecycle, timers, game start/end and results |
| Objectives | Control points, payload, flags and game-mode objectives |
| Players | Connection, spawn/respawn, class/team changes and player lifecycle |
| Buildings | Construction, completion, upgrades, sapping, repair and destruction |
| Combat | Damage, direct hits, projectile deflections and other combat interactions that are not deaths |
| Deaths | Native `player_death`, `medic_death` and `environmental_death` records; reconstructed `player_became_dead` and Medigun charge-drop records |
| Support | Healing, Medigun activity, charge deployment and support abilities |
| Movement | Meaningful movement/gameplay events, not every position or state change |
| Special | Achievements and game-mode-specific or uncommon events |
| Other / unclassified | Events whose meaning cannot be assigned confidently |

A record belongs to one category only. Deaths remain separate from Combat so a
user can browse a kill-feed-like death list and inspect preceding damage records
in chronological context. Explicit event mappings take precedence over family
fallbacks. Recognizable prefixes such as `player_`, `projectile_`, `building_`,
`object_`, `medic_`, `medigun_`, `controlpoint_`, `teamplay_point_`,
`teamplay_flag_` and `pass_` should be mapped to their closest category instead
of defaulting automatically to Other.

## 2. Death facets

Death filters answer different questions and must not duplicate the same
classification across lists. Facets apply to `player_death` records, not to
nonlethal `player_hurt` records.

### Damage source

Damage source answers **what delivered the lethal damage**. Supported choices
are:

- Projectile / explosive
- Hitscan / bullets
- Melee
- Sentry
- Fire / afterburn
- Fall damage
- Bleeding
- Self-inflicted / suicide
- World / environmental
- Unknown source

A non-Sentry building source may be kept internally as `building` when a known
building inflictor is available, but it is not exposed as a routine filter choice
until there is a demonstrated use case. There is no **Other weapon** choice:
the separate Weapon field is the correct way to search for a particular weapon.

### Critical status

Critical status is independent of source and kill method: full critical,
mini-crit, not critical or unknown. Do not infer critical status from a weapon
name or kill method when the demo does not record it.

### Kill method

Kill method answers **what special technique or classification was used**.
Its user-facing groups are:

- Headshot
- Backstab
- Decapitation
- Taunt kill
- Telefrag
- Shield charge kill
- Deflection kill
- Other special kill

These groups should be mutually exclusive. The combined
`headshot_decapitation` custom-kill code belongs to Headshot, not also to
Decapitation. Headshot and Backstab are kill methods, never damage-source
choices. Custom-kill codes that describe a damage source or weapon attribution
must not be copied into the Kill method facet. `player_hurt.custom` describes
nonlethal damage and must not be treated as a death method.

### Weapon

Weapon is an independent text/suggestion field backed by weapon names, log
class names and available item identifiers. Do not add generic weapon choices
to Damage source when Weapon can express the specific search.

A generic self-inflicted death may be classified as suicide. Do not claim that
it was specifically caused by a kill bind unless the demo provides that
explicit evidence. When a source cannot be determined confidently, use Unknown
rather than guessing.

## 3. Status effects

Selected network condition transitions use one canonical stored event type,
`derived_player_condition_changed`. A transition carries the player identity,
condition ID, friendly condition label, active/inactive state and a native
semantic alias when one exists. Users should be able to find effects such as
Jarate, Mad Milk, Gas Passer, afterburn, bleeding and stun through the Status
effect autocomplete or by entering the effect name in general text search.
They must not need to know the canonical event name or internal condition ID.

Only a curated set of gameplay-relevant conditions becomes a searchable
transition. Other condition bits may remain internal state. Condition
transition summaries are generated from their structured fields when displayed;
unique player/action summary strings should not be stored for every transition.
The active-demo Events tab and global Demo Library search must expose the same
condition labels and matching behavior.

## 4. Gameplay moment hierarchy

A Gameplay moment is a parent occurrence. Its type-specific qualifiers are
shown only when that parent is selected; do not add parallel top-level choices
for a subtype.

- **Medigun charge drop** is one moment. The Medigun type subfilter narrows it
to Standard Medigun (ÜberCharge), Kritzkrieg, Quick-Fix, Vaccinator or Unknown.
A standard Medigun drop is an Über drop; it is not a separate moment option.
Vaccinator details may include ready 25% charge segments and resistance type
when observed. Native-only indexing may identify a charged Medic death without
identifying the equipped item, in which case the type remains Unknown.
- **Direct hit** is the parent for direct-hit moments. The **Airshots only**
qualifier narrows it to hits with explicit airborne evidence. Airshot is not a
peer moment beside Direct hit.
- **Projectile deflection** and **Shield charge impact** remain independent
moments because they describe different interactions.

Changing the parent moment clears any incompatible subfilter. The active-demo
Events tab and global search must use the same parent/qualifier semantics.
Only show a moment when its required evidence is present. Direct-hit geometry
is an estimate corroborated by a same-tick damage event; actor context and
confidence depend on the available player/entity mappings and trajectory data.

## 5. Events versus reconstruction state

Not every network state transition should become a heavyweight searchable
Event. Reconstruction should retain only the state needed to support useful
moments and filters.

- Airborne/landing transitions remain in compact player-state snapshots used
  for direct-hit and airshot analysis. They are not emitted as ordinary event
  records for every jump/landing transition.
- Curated status-effect transitions remain searchable, but use a lean payload:
  tick, user/player identity, condition ID/label, active state and any required
  semantic alias. Avoid repeating full class/team/life/airborne context in each
  record when it can be recovered from player-state snapshots.
- Projectile ownership, team, critical state, weapon changes, world effects,
  sounds and other transient properties are reconstruction evidence, not
  automatically user-facing events. Persist a record only when it represents a
  useful gameplay occurrence or is required to reproduce a searchable moment.
- Native events remain authoritative when a reconstructed observation
  corroborates the same occurrence. Merge the reconstructed context into the
  native record instead of retaining two results. Keep a derived record when
  no corresponding native occurrence exists and the derived event is useful.

Event summaries should preserve useful actor, victim, attacker and weapon
context. Use ASCII punctuation for visible separators because the overlay font
may not contain glyphs such as en/em dashes. Search and timeline displays should
use the same summary-formatting function, including for older cached records.

## 6. Categories, autocomplete and the Event Browser

The Event Browser is the technical catalogue. It may show native event
definitions even when they have zero cached occurrences, clearly identifying
them as definition-only.

Autocomplete and search suggestions are different: they should offer only event
types with one or more cached occurrences. A zero-occurrence native definition
must not appear as a selectable event suggestion. Manually entering its name
may still find reconstructed records through `event_alias` or corroboration
fields. Friendly labels should accompany internal event names wherever the UI
has room; the raw name remains available for advanced users and diagnostics.

Filter values should be derived from values that are actually present in the
indexed data where possible. Avoid offering empty choices or mutually
redundant classifications. When a new filter is added, implement the same
semantics in global search, active-demo Events filtering, search-session
fingerprints, clear/reset behavior and autocomplete where appropriate.

## 7. Indexing performance and diagnostics

Full uninterpreted-property coverage audits every changed entity property and
can add substantial cost. This diagnostic is opt-in and must remain off for
ordinary indexing. Enable it for explicit parser/property audits only.

The reported `parser.run(handlers)` duration includes the external parser and
HLAE entity/direct-hit callbacks; do not describe it as parser-only time. Cache
serialization/write and entity finalization should remain separately measured.
When optimizing indexing, first measure actual work in callbacks and diagnostic
passes before replacing or rewriting the external parser. The normal indexing
path should avoid building property-name strings or doing unmapped-property
bookkeeping when property diagnostics are disabled.

Storage optimizations should preserve useful search coverage while avoiding
full entity-property histories, per-tick snapshots and unique strings for
high-frequency state transitions. Keep native-only indexing available for
baseline comparisons.

## 8. Source folders and cache management

Configured source folders are independent library roots. A demo entry must
retain the most specific configured root that contains its canonical file
path. This source-root provenance is shown in library management and search
results, and can be used as a source-folder search filter. If roots overlap,
the most specific (deepest) matching root wins; a physical demo path is still
represented only once in the library.

Index inclusion is controlled per demo. Each entry has an **Index enabled**
setting, persisted independently of the event cache. Folder-level Enable all
and Disable all operations update the entries currently discovered beneath
that root. The normal Index enabled pending demos action must process only
enabled entries whose cache is missing, stale or failed. Disabling indexing
does not silently delete an existing cache: an already indexed demo remains
searchable until its cache is explicitly cleared.

Cache deletion is separate from source-file management. Users can clear one
demo's cache, every cache beneath one source folder, or caches for all enabled
demos. These operations delete only the library's derived `.didx` cache files;
they never delete or modify original `.dem` files. After clearing a cache for
an existing demo, that entry becomes pending/discovered and can be indexed
again. Cache-deletion actions must be explicit and report failures.

Removing a source folder unregisters that root from scanning and search. It
does not delete the source folder, demo files or cache files. If a demo remains
covered by another configured root, it remains in the library and is assigned
to the most specific remaining root. Orphaned cache files are harmless and can
be reused if the folder is added again.

The cache filename is derived from the canonical full source path, not the
display name or source-root label. Adding source-folder provenance and
per-entry index inclusion therefore does not require a cache-format change or
re-indexing existing entries. Persist index-disabled paths in a separate
library-management manifest; do not mix user selection state into the event
cache or index fingerprint.

Global search must preserve the source-root reference on each result and
display at least the source-folder name beside the demo filename. The Search
scope selector offers **All source folders** or one exact configured root.
When a root is selected, event results, the event-type browser, and every
autocomplete catalogue (event names, demos, maps, players, weapons and status
effects) must be restricted to entries assigned to that root. The backend
filter compares canonical source-root identities, not folder-name or path
substrings: selecting `TF2` must never match `TF2C` merely because the names
share characters. Empty scope means all configured roots. Overlapping roots
retain the existing most-specific-root ownership rule, so each demo belongs to
exactly one scope. A folder-management **Search this folder** action should set
the same scope selector rather than implement a separate search path.
Never rely on a demo filename alone to disambiguate identical names from
different installations. The active-demo Events tab is already scoped to its
single loaded demo and must not inherit or be changed by the global library
scope.

## 9. Compatibility and change checklist
The category layout has a distinct Deaths slot in cache format 26. Readers of
older formats 20–25 can remap their old category counters/event kinds when the
cache is otherwise compatible; new writes use the new category layout.
Index-option configuration version 6 stores the 11 category switches and the
property-audit option.

Changes to category assignment, retained event families, condition payloads
and searchable facets change the index-options fingerprint. An index produced
with a different fingerprint is stale and must be rebuilt, even when its cache
file is structurally readable. The current cache writer uses format 26; readers
also understand compatible older formats 20–25. An older cache can be migrated
without reparsing only when its stored fingerprint still matches the active
indexing options.
When implementing such a change:

1. Update this taxonomy contract and `doc/CINEMATIC_CAMERA.md` when appropriate.
2. Update `EventCategory` and ensure every retained event has one primary category.
3. Update both search surfaces and keep facet semantics identical.
4. Update suggestions, reset behavior and search fingerprints. When adding a
   source-root filter, compare canonical root identity and scope suggestions as
   well as returned results.
5. Review cache/category compatibility and bump the appropriate cache/fingerprint revision.
6. Add focused tests for category/facet matching, derived/native reconciliation, cache migration and cross-root isolation.
7. State clearly which Windows/parser-dependent builds and real-demo tests were actually run.

## Native bookmark browsing

The Demo Library's native bookmark browser is independent of indexed demo
entries and cache state. It reads `_events.txt` and per-demo JSON files from each
configured source root, merging matching entries and retaining JSON-only records.
Every result keeps the exact source-root path. This is
important when different game installations have similarly named demos. The
bookmark browser can filter to one exact source root or show all configured
roots, and it can search the demo name, folder, label, tick and recorded time.
Bookmark editing still loads the selected demo's JSON event array and updates
only its `Bookmark` records plus the matching master-list entries.


## Collections and curation references

Collection data is a separate user-curation layer stored beneath
`DemoLibrary/Curation`, outside the `.didx` event-cache files. A collection can
contain full-demo references and independent point/range moments. Each record
uses the canonical demo path plus its source-folder identity (the deepest
configured root, or the containing folder for a manually added file outside
registered roots); a filename or folder display label is never sufficient to
identify its source.
References also preserve their own title, notes, rating, tick range, source
fingerprint, and ordering. Re-indexing, cache deletion, and folder
unregistration must not mutate these records. Missing files remain visible and
can be relinked explicitly; do not automatically bind them to another file
with the same basename. Native TF2 bookmarks are still separate annotations
and are not used as the collection database. See
[DEMO_COLLECTIONS.md](DEMO_COLLECTIONS.md) for the curation-store format and UI
workflow.

## 9. Demo Library workspace preferences

The Demo Library keeps user-interface preferences separate from indexed demo
caches and curation data. Workspace choices are serialized by the overlay's
`HLAEOverlayPaths` settings handler in the existing ImGui settings file. This
is explicit persistence; it does not rely on `CollapsingHeader` or `TreeNode`
implicitly remembering their state.

The saved workspace state includes:

- Expanded/collapsed state for the three main Demo Library sections, their
  nested diagnostics and filter sections, each configured source-folder node,
  and each per-demo native bookmark editor.
- The selected Sequencer details tab, so the last-used Camera clips, Scene
  Cache, Commands, Events, Demo Library, or Player repair tab is restored.
- Global Demo Library search text, event facets, player/weapon/role filters,
  tick range, selected source-folder scope, event-browser category, and the
  bookmark browser's search and source-folder scope.
- The selected indexed-event result, stored by exact demo path, source-root
  path, tick, event name, and event summary. It is selected again only if that
  same result still exists after the search is rerun; if the query no longer
  finds it, the first available result is selected instead.
- The active demo Events tab's search text, category switches, recorder-death
  switch, condition and player/role filters, class/team filters, and advanced
  filter section state.
- The selected bookmark and its demo identity, selected collection and
  reference, moment out-tick field, event lead-in, and bookmark seek preference.

Indexing-profile options are stored separately in the library settings file,
and per-demo index inclusion remains part of the library's persisted source
metadata. Collection contents remain in `DemoLibrary/Curation`. None of these
preferences are written into `.didx` event caches or the collections store.

Playback position, active seek operations, in-progress indexing/search jobs,
and temporary modal dialogs are not restored: they represent actions in
progress rather than durable workspace preferences, and restoring them could
seek or modify a different demo after a restart. Saved selections are
validated against current data before being re-applied.

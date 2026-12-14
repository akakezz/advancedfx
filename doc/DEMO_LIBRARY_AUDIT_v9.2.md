> **Historical snapshot — superseded.** This is the v9.2 source audit and
> verification record from an earlier Demo Library implementation. Its cache
> version, implementation details and verification limitations are not the
> current specification. For current taxonomy, search, indexing and cache
> compatibility, see [DEMO_LIBRARY_SEARCH.md](DEMO_LIBRARY_SEARCH.md); for
> present automated coverage, see
> [tests/fork_features/README.md](../tests/fork_features/README.md).

# HLAE Demo Library — v9.2 code audit

## Executive summary

The Demo Library implementation is internally coherent across its main layers: demo parsing (`DemoTimeline`), temporal/player/building enrichment (`DemoTimelineAnalysis`), persistent storage and search (`DemoLibrary`), and the CameraOverlay UI. The audit found two remaining autocomplete defects and one indexing-worker failure-state problem; these are corrected in v9.2.

No further release-blocking defect was identified in the shared indexing, cache, enrichment, or search paths covered by this review. This is a source-level audit, not a claim that the complete Windows HLAE application or every TF2 demo variant has been runtime-tested.

## Changes in v9.2

### Autocomplete completion is shared by every text field

The Event and string autocomplete widgets now call the same `DemoLibraryAutocompleteInputText` helper. Each caller supplies a unique, explicit field key. A clicked suggestion is queued by that key and copied into the field after the next `InputText()` call has processed focus loss. This avoids relying on different `ImGuiID` calculations in the two widgets and retains the select-on-mouse-down behavior that fixed the original popup dismissal issue.

All Library text fields use this shared path: general query, demo, map, event, player, weapon, attacker, victim, and assister. The Events-tab event search uses it as well.

### Weapon catalog no longer treats kill-icon text as a weapon

`player_death.weapon` can contain a kill-icon token such as `deflect_rocket`. That describes how the death was attributed, not a normal weapon classname. These `deflect…` values are now omitted from weapon suggestions and from unprefixed weapon-name matching. The original event field remains in the cached event and is still available to general text search.

### Numeric identifiers remain available without dominating the list

Numeric values are retained in the cache. They are hidden in the ordinary weapon suggestion list and shown when the user types `#`. The UI now labels them `Identifier #N`, not `Weapon #N`, because the cache currently gathers values from multiple fields:

- `weapon_def_index`
- `projectile_weapon_id`
- `deflection_weapon_id`
- `weaponid`
- `itemdefindex`

A `#N` search is an exact numeric-value match, so `#1` does not match `#10`. However, the source field is not encoded into the suggestion value yet; the same number in two different fields is indistinguishable. The label is deliberately generic to avoid implying a single shared ID namespace.

Unprefixed weapon searches now compare only the human-readable `weapon` and `weapon_name` fields. They no longer accidentally match numeric identifiers. Kill-icon tokens filtered from the suggestions are also excluded from this weapon-name match.

### Demo suggestions only refer to searchable demos

The demo-name suggestion list now includes only entries whose cache header is valid and whose state is Indexed. Discovered, stale, failed, or otherwise unsearchable demos are not offered as though they could return results.

### Indexing worker no longer strands a file in Indexing after an exception

`DemoTimeline::Read` already converts parser exceptions into an error result and discards partial events. An exception can also occur outside the parser, for example during filesystem or cache operations. Previously, such an exception could escape the per-file worker loop; `Poll()` suppresses the future exception, leaving the current entry marked Indexing. Each file is now guarded so an unexpected exception marks that file Failed, records an error message, advances completion, and lets the worker proceed to the next file.

## Areas reviewed

| Area | Result |
|---|---|
| Directory discovery, remembered roots, and manifest persistence | Reviewed |
| Async indexing, progress, cancellation, and per-file failure state | Reviewed; exception-state issue fixed |
| Cache headers, size limits, source freshness, and index-profile fingerprinting | Reviewed |
| Event parsing and category assignment | Reviewed |
| Player state and building lifecycle reconstruction | Reviewed |
| Airshot, Über drop, direct-hit, deflection, and shield-charge moments | Reviewed |
| Special-kill versus direct-hit classification | Reviewed |
| Category, player, weapon, class/team, tick, and moment filters | Reviewed |
| Search pagination and continuation fingerprinting | Reviewed |
| Autocomplete catalog and selection behavior | Reviewed; final known selection/catalog defects fixed |
| Custom-map POV event seeking | Reviewed; exact playback-path matching and startup resume are present |
| UI rendering and full application integration | Source-reviewed; full Windows build/runtime not available in this environment |

## Correctness and safety properties confirmed

- Cache reads have explicit caps for cache bytes, event count, field count, event types, suggestion values, dictionary strings, and individual strings.
- A cache is tied to its source demo by canonical path, file size, last-modified timestamp, and index-options fingerprint. Search checks the source again and marks an index stale if the demo changed.
- Search continuation includes a fingerprint of the active filters, so a cursor from a different query is not silently reused.
- `DemoTimeline::Read` clears partial events on parse failure; an incomplete parse is not represented as a successful complete index.
- Unknown *named* game events with a known descriptor are retained in `Other / unclassified`, rather than silently discarded.
- State reconstruction relies on observed transitions. It does not invent health, conditions, or airborne state. An airshot is only tagged when airborne state is explicitly known at the relevant hit/death event.
- `object_deflected` with `weaponid == 0` is treated as a player push, not a projectile reflection. A non-zero weapon ID is treated as a deflection.
- A projectile direct hit remains a Combat moment, rather than being added to the special-kill taxonomy. A Demoknight charge impact is treated separately.
- POV seeking first checks the canonical playback file path and total tick count. Map-name matching is only the fallback when an exact playback path is unavailable.
- v9.2 does not change the serialized cache layout. Cache version remains 7, so this patch does not force re-indexing.

## Remaining limitations and follow-up candidates

These are known boundaries rather than regressions introduced by v9.2.

1. **The TF2 demo parser is deliberately protocol-bounded.** It accepts Source demo protocol 3 with network protocol values 15–24 and a known set of network message layouts. A newer protocol or unsupported network message returns a clear indexing failure. Continuing blindly would risk losing bit alignment and producing false events.
2. **An event without a descriptor cannot be decoded safely.** Unknown event names with known field descriptors are preserved as Other; a game-event ID with no descriptor causes that demo to fail indexing. The payload has no self-describing field layout, so inventing a generic decoded event would be unsafe.
3. **Airshots are conservative.** A victim who is airborne but whose jump/airborne transition was not present in the recorded event stream will not be labelled an airshot. This avoids false positives but means not every real airshot is guaranteed to be found.
4. **Numeric IDs share one visible namespace.** `Identifier #N` can represent different source fields, as described above. A future cache-format revision could retain the source field alongside each ID and expose separate filters if this becomes important.
5. **The player-role field allowlist is intentionally narrower than every possible event field.** It avoids treating arbitrary entity/display names as player names, but some less-common role fields (for example `target_name`, `damaged_name`, `carrier_name`, or `source_name`) are not all included in the current suggestion allowlist. Expanding that list would improve coverage; existing v7 cache headers would not gain new autocomplete values until those demos are re-indexed.
6. **Cache metadata validation is lighter than full payload validation.** A metadata-only refresh validates the header and source identity. A truncated/corrupt event payload is detected when the cache is fully loaded for search, at which point the entry is marked stale. A checksum or eager full validation could detect that earlier, at the cost of extra I/O during refresh.
7. **Cache replacement has a small crash window.** The writer completes a temporary file, removes the previous cache, and renames the temporary file. A process or machine failure between removal and rename could lose the previous cache; the original demo remains untouched and the cache can be regenerated. A platform-specific atomic replace would harden this.
8. **The event taxonomy and TF2 custom-kill table are explicit mappings.** New game events or custom-kill values may need to be added as TF2 evolves. Unclassified named events remain available under Other in the meantime.

## Verification performed

- `DemoTimeline.cpp`, `DemoTimelineAnalysis.cpp`, and `DemoLibrary.cpp` compile with `g++ -std=c++17 -Wall -Wextra -Werror`.
- Synthetic Demo Library tests pass for cache round-trip, indexed-only demo suggestions, player-name filtering, kill-icon exclusion, weapon-name filtering, exact `#N` matching, and player search.
- Synthetic timeline analysis tests pass for player-state reconstruction, known-airborne airshots, Über drops, push-versus-deflection classification, and building-owner context.
- `git diff --check` passes.

## Verification not performed

- No full Windows HLAE build was run; CameraOverlay depends on HLAE/ImGui/Windows integration dependencies not present in this source-only test environment.
- No in-game TF2 runtime test was run for the shared autocomplete helper or the POV startup-resume behavior.
- No representative corpus of real POV, STV, custom-map, and unusual-server demos was available for an end-to-end indexing audit. Synthetic tests verify logic, not event coverage across every real demo.

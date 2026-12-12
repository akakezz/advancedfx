# Code cleanup log

## Initial state

- Date started: 2026-12-10
- Branch created: `feature/code-cleanup`
- Base: `feature/cinematic-campath` at `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7`
- Initial branch creation did not modify the base branch.
- No source-code cleanup or test execution has been claimed at this point.

## Audit observations

- `AfxHookSource/CameraOverlay.cpp` is approximately 16,181 lines / 708 KB and contains several major UI areas, including Demo Library, bookmark, and collection UI.
- Demo Library core responsibilities are already distributed across `DemoTimeline.cpp`, `DemoTimelineAnalysis.cpp`, `DemoEntityState.cpp`, `DemoLibrary.cpp`, `DemoBookmarks.cpp`, and `DemoCollections.cpp`.
- Existing tests cover camera math, project persistence, recording, sampler paths, scene cache, and several UI interactions.
- A standalone test target for Demo Library cache persistence, native bookmarks, and collection storage was not found in the audited tree.
- `tests/cinematic/test_overlay.py` builds a generated translation unit from selected production source ranges and uses test stubs for the two parser-backed network-enrichment entry points. This is useful UI coverage, but it is not network parser coverage.
- The camera regression workflow currently runs on `feature/cinematic-campath`; source path filters did not include all Demo Library persistence/parser files.
- The most recent baseline camera regression run was #263, commit `58f5ed41`, and both jobs passed. This is an Ubuntu regression result, not a full Windows HLAE build or TF2 runtime test.

## Stage status

- [x] Audit and isolated cleanup branch creation.
- [x] Stage 1 — Dedicated Demo Library persistence tests implemented; Linux CI passes.
- [x] Stage 2 — Overlay source extraction helpers are independently tested; the generated overlay harness retains its existing interaction coverage and passes.
- [x] Stage 3 — Demo Library, bookmark, and collection UI extracted to a same-translation-unit include; the extracted UI harness passes.
- [x] Stage 4 — Cache serialization separated into `CacheStorage`; the unchanged version-26 cache format round-trips in the storage regression suite.
- [x] Stage 5 — Scoped include cleanup, workflow coverage, and developer test documentation completed.
- [x] Stage 6 — Linux regressions, full Windows Staging build, focused Windows storage tests, and final diff review passed. User handoff is ready; live TF2/TF2C runtime checks remain.

## Stage 1 — Testing foundation (implementation)

Added `tests/cinematic/test_demo_storage.cpp` and the `demo_storage_tests` CMake/CTest target. Coverage exercises:

- Native TF2 bookmark loading/saving, preservation of unrelated JSON/master-list records, conflict detection, and missing per-demo JSON recovery.
- Collection creation/edit/delete, multiple and duplicate references, ordering, persistence/reopen, changed-source detection, relinking, interrupted-save backup recovery, and corrupt-store rejection.
- Demo Library `.didx` round-trip, cached event and player-state data, autocomplete values, replacement writes, persisted index options, and truncated-cache rejection.
- Source-root identity with overlapping parent/nested roots, one-entry deduplication, deepest-root ownership, and root-scoped event search that does not cross-contaminate TF2 and TF2C roots.
- Folder-wide bookmark enumeration that merges master and per-demo JSON records without double-counting shared entries, and retains bookmarks for demos outside the indexed list.
- Per-demo indexing enable/disable choice and source-folder manifests across library reinitialization.

The parser-backed network reconstruction entry points deliberately throw if called from this storage-only suite. This makes the test boundary explicit rather than implying that network parsing has been tested.

The initial CI run #270 passed both the storage suite and the headless overlay suite before the subsequent cache-module extraction. The cache split is being revalidated separately; see the current validation notes below.

## Stage 2 — Overlay test architecture (implementation)

- `test_overlay.py` now inlines `CameraOverlayDemoLibrary.inl` before applying its widget instrumentation, so the extracted code remains covered by the same UI interaction test.
- Added named marker helpers with descriptive errors and consolidated the C++ brace-matching extractors into a bounds-checked helper.
- Moved those helpers into `overlay_source_extract.py`; its brace scanner ignores C++ strings, character literals, raw strings, and comments.
- Added `test_overlay_source_extract.py` with independent tests for valid ranges, nested braces, escapes, comments, raw strings, and missing/unterminated markers. Registered it with CTest and the camera regression workflow. Its test script passed a local Python execution check.
- Direct source range extraction in `test_overlay.py` now routes through the shared validation helpers.

The harness still assembles a generated C++ translation unit from production source ranges. This is an incremental hardening step, not a complete replacement of source extraction. Its explicit compile source list includes `DemoLibraryCache.cpp`, matching the CMake storage target and production target after the cache-module split. The independent extraction-helper test and full generated overlay harness both passed in camera regression run #313.

## Stage 3 — CameraOverlay decomposition (first extraction)

Extracted the Demo Library, bookmark, and collections implementation block from `CameraOverlay.cpp` into `CameraOverlayDemoLibrary.inl`. It is included at the same location in the original translation unit, preserving the existing private state and linkage. The previous UI CI run (#270) passed with the extracted include expanded by the test harness.

This reduces the main overlay source file by approximately 4,100 lines, but does not create a separately compiled `.cpp` module. A deeper interface/state refactor is still deferred because it would require a broad interface for private overlay state. The extracted UI continues to be included once at its original location in the same translation unit, and its headless interaction harness passed in run #313.

## Stage 4 — Demo data layer cleanup (implementation)

- Introduced `DemoLibraryCache.h/.cpp` to separate persistent `.didx` cache serialization from folder/index/search orchestration in `DemoLibrary.cpp`.
- The cache format remains version 26. `CacheStorage::CacheVersion` is defined in the cache module and a compile-time assertion ties it to the existing Deaths category layout version.
- During the first namespace extraction, one cache-version comparison in `DemoLibrary.cpp` remained unqualified. The resulting Linux storage-target compile failure was isolated to `DemoLibrary.cpp:1379`; the secondary symbol-inspection failure occurred because compilation had not produced its object file.
- Commit `2c9f706c59173cdb17c85d40f435d01a7935988f` fixed that single stale reference by qualifying it as `CacheStorage::CacheVersion`. No cache serialization or version change was made.
- Linux storage regression run #312 passed after the fix, including cache serialization, replacement, truncated-cache rejection, options-fingerprint checks, source-root scoping, bookmark reconciliation, and collection persistence.
- The headless overlay test's separate compiler source list includes `DemoLibraryCache.cpp`, so the extracted cache module is linked into that harness as well.

Bookmarks and collections remain separate production modules. Their persistence behavior is independently covered by the passing storage suite.

## Stage 5 — Remaining maintenance (implementation)

- Removed cache-only and otherwise unused includes from the touched modules where confirmed by the implementation.
- Added `tests/cinematic/README.md` documenting the focused storage target, overlay helper and headless UI test commands, and coverage boundaries.
- Expanded camera-workflow branch/path filters for the cleanup branch, cache/bookmark/collection sources, extracted overlay include, and tests.
- Removed the temporary cache-object symbol diagnostic after run #312 successfully built and inspected the object; the normal persistence and overlay checks remain in the workflow.
- Added `CODE_CLEANUP_LOG.md` to the Windows workflow's path filter so the final verification record triggers a build. The unrelated upstream HLAE subsystems were intentionally left untouched.

## Stage 6 — Final verification and handoff

Linux and Windows CI verification are complete.

- Camera regression run #313 passed both Ubuntu jobs: storage persistence, extraction-helper unit tests, the generated overlay UI build/execution (48,923 headless checks), and camera/project regression checks.
- Windows run #179 passed on commit `1452cbeaf3de8139945bdcea8fee2b8ece38af5f`. The full HLAE Staging build succeeded; the focused Windows storage target configured and built; CTest reported `100% tests passed, 0 tests failed out of 1`.
- The exact Windows-tested production source tree is the same as the current branch. The only subsequent code change was the CI workflow path-filter adjustment; Windows run #180 passed on that workflow-only revision, and the later changes were documentation-only.
- Final comparison against base `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7` shows 18 changed files and no changes to the base branch.

The cleanup stages and user handoff validation are complete. The user reports pulling this branch, running the Staging configure/build with:

```sh
cmake -DAFX_MULTIBUILD_CONFIGURE=ON -DAFX_MULTIBUILD_STAGING=ON -P cmake/MultiBuild.cmake
```

They then tested the suggested runtime areas, including real TF2/TF2C demos, caches, native bookmarks, Demo Library search/collections, overlay interactions, Sequencer, and cinematic camera behavior, and reported zero observed regressions. This is user-reported local runtime validation; it is not an automated result or an exhaustive guarantee beyond the test coverage performed.

## Validation record

- Baseline camera regression run #263 on base commit `58f5ed41`: both Ubuntu jobs passed. This was not a full Windows HLAE build or TF2 runtime test.
- Cleanup run #270 on `f3b882dbe36a4c04f51b956eb09e4b29aac26842`: both Ubuntu jobs passed before the cache serialization split.
- Run #279 initially exposed a link failure because the generated overlay harness's explicit compiler source list omitted `DemoLibraryCache.cpp`. The source list was corrected.
- Runs #287–#311 subsequently failed at the storage-target build because `DemoLibrary.cpp:1379` still referenced the cache version without the new `CacheStorage::` namespace. The symbol-inspection step also failed secondarily because the object was not produced.
- Commit `2c9f706c59173cdb17c85d40f435d01a7935988f` made the one-line namespace qualification fix. Camera regression run #312 on that commit passed both Ubuntu jobs. The storage target and cache object built; the temporary object-symbol inspection passed; the independent extraction-helper test passed; and the generated overlay harness compiled and ran successfully.
- Commit `d873d625af0feb8665c77bb8e442e158c6dc71ac` removed the temporary symbol diagnostic. Camera regression run #313 on that commit passed both Ubuntu jobs again. This is the latest successful Linux regression run.
- Windows run #178 (`48596946109`) on `c30749563ddfc4b3cfb3fb75b20b2231895962a3` passed both the full Staging build and focused storage tests. The final Windows run #179 (`48598228380`) then passed the same checks on the exact `1452cbeaf3de8139945bdcea8fee2b8ece38af5f` revision.
- Final diff audit against base `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7`: cleanup branch is 71 commits ahead, zero behind, with changes limited to 18 intended files. No change was made to `feature/cinematic-campath`.
- User local validation: after pulling `feature/code-cleanup`, the user ran the Staging configure/build command documented above and reports testing the suggested real-demo, cache, bookmark, Demo Library, overlay, Sequencer, and cinematic camera areas with zero observed regressions.
- Remaining limitation: automated storage/overlay suites still deliberately do not claim isolated parser-level coverage of the Source network-entity reconstruction implementation. The user's in-game/demo testing supplements the CI coverage, but no separate parser-focused test target was added in this cleanup.


## Extended cleanup continuation — started

The user requested that all remaining cleanup be completed before any merge, and asked that documentation be updated whenever useful. The completed initial roadmap is therefore treated as a foundation, not as the end of all maintainability work.

### Continuation A: CameraOverlay module extraction — dependency audit

- Current branch at start: `b424ce27659ddc0c54e5a08b7c3065d17e3d0700`.
- `CameraOverlayDemoLibrary.inl` is approximately 4,119 lines / 218 KB and is included inside `CameraOverlay.cpp` at its original location.
- The include inherits all headers and private names from `CameraOverlay.cpp`; it has no explicit includes.
- Direct cross-boundary state references include `g_OverlayPaths`, `g_SequencerTimeline`, `g_LockKeyTimes`, and `g_VEngineClient`. Their types are currently private to `CameraOverlay.cpp` except the engine client type.
- The module also depends on private preference saving, client-command, demo-seek, timeline-indexing, and timeline-match helpers.
- The UI owns its own Demo Library instance, collection store, bookmark editor state, search state, and ImGui dialogs. These should remain module-owned.
- Six module functions are called from elsewhere in `CameraOverlay.cpp`: `EnsureDemoLibrary`, `PollDemoLibraryPendingSeek`, `DrawSequencerBookmarkRuler`, `ApplyDemoLibraryOverlaySettings`, `CaptureDemoLibraryOverlaySettings`, and `DrawDemoLibraryTab`.
- The full dependency inventory and proposed migration sequence are recorded in `CAMERA_OVERLAY_DEMOLIBRARY_EXTRACTION.md`.
- No production code has been moved in this audit step. The next implementation step is to introduce an internal shared-state/context header, then route the existing implementation through it while it is still in the original translation unit. This creates a compile-checked boundary before the more consequential translation-unit move.

### Guardrails for the continuation

- Keep `feature/cinematic-campath` untouched; all work remains on `feature/code-cleanup`.
- Do not merge until Continuations A–E and the user's final local runtime pass are complete.
- Preserve existing interaction tests until equivalent tests compile the actual production implementation.
- Do not claim parser reconstruction is tested until a test invokes the real parser/network reconstruction path.


### Continuation A: shared state header introduced

- Added `AfxHookSource/CameraOverlayDemoLibraryContext.h` as a private AfxHookSource header. It now owns the definitions of `DemoLibraryOverlaySettings`, `OverlayPathsSettings`, and `SequencerTimeline`, plus the proposed `DemoLibraryOverlayContext` dependency bundle.
- `CameraOverlay.cpp` includes the header and retains the existing `g_OverlayPaths` and `g_SequencerTimeline` objects at their original initialization locations. Only the type definitions moved; the objects, defaults, destructors, and runtime ownership remain unchanged.
- The context currently describes references to overlay preferences, Sequencer state, lock state, and the engine client, plus callbacks for preference saving, client commands, demo seeking, preview seeking, timeline indexing/matching, and library initialization. The current UI implementation has not yet been switched to use this context.
- Registered the header in the AfxHookSource CMake source list, added it to the camera regression workflow path filter, and included it in the generated headless harness preamble so the existing extracted test can still see the moved types.
- A source comparison against the pre-change `CameraOverlay.cpp` confirms the only production changes are the new include and removal of the two moved type definitions, replaced by the same two static state-object declarations. No UI function bodies, preference values, or runtime algorithms were changed.
- The dependency design document was extended to include the camera-preview seek helper and the public APIs that can remain linked normally.
- Validation is pending on the CI run triggered by these source/header/test-build changes. Do not proceed to the context call-site conversion until the header move compiles in the production target and headless overlay harness.


### Context interface refinement

- Refined the initial context scaffold to use plain function pointers instead of `std::function`: every current adapter is a non-capturing static overlay function, so type erasure and per-context allocation are unnecessary.
- Removed the proposed `EnsureDemoLibrary` callback from the context because initialization is owned by the Demo Library module itself. The module should not call back into itself through its adapter.
- The context remains a private, explicit dependency bundle; it is not yet wired into the UI functions.


### Continuation A: explicit context wired through the existing UI

- Added `MakeDemoLibraryOverlayContext()` in `CameraOverlay.cpp`. It binds the existing overlay state objects and private operations to the context using non-capturing function pointers.
- Added explicit context parameters to the 15 UI/helper functions that directly use cross-boundary state or callbacks. Updated nested calls and the seven call sites in the rest of `CameraOverlay.cpp` to supply a fresh context.
- Replaced direct references in the UI to `g_OverlayPaths`, `g_SequencerTimeline`, `g_LockKeyTimes`, and `g_VEngineClient` with the context fields. Private operations for preference saving, command execution, demo seeking, preview seeking, timeline indexing/matching, and event lead-in calculation now go through callbacks.
- Context is passed by const reference and constructed as a temporary at each synchronous entry point. The UI does not retain it or capture it in worker tasks. The asynchronous indexer remains owned by the module and uses its existing cancellation state.
- The context-free `EnsureDemoLibrary` initialization routine and pure formatting/filter helpers remain internal and do not receive a context.
- A source-level audit confirms no direct references to the four external state globals or the private callback function names remain in `CameraOverlayDemoLibrary.inl`.
- Linux CI is pending on the context-routing commits; no translation-unit move has happened yet.


### Context and module-owned catalog cleanup

- Replaced the context's concrete engine-client pointer with two function pointers: `IsPlayingDemo` and `PlayingDemoTotalTicks`. The adapters remain in `CameraOverlay.cpp`, where the engine client is already available. The extracted UI no longer requires or forward-declares `WrpVEngineClient`.
- Moved all 14 Demo Library filter label/value arrays into `CameraOverlayDemoLibraryContext.h` as inline constexpr catalogs. Both the Demo Library UI and Sequencer event-filter UI continue using the same names and values; the duplicate static definitions were removed from `CameraOverlay.cpp`.
- Moved `DemoLibrarySettingsStringHash` from `CameraOverlay.cpp` into the Demo Library implementation file, since it is only used by the Demo Library's persisted UI settings.
- The context-routing build passed on run #326 before these catalog/helper moves. Runs #327/#328 are validating the catalog/hash relocation.


### Context and catalog relocation validation

- Run #326 (`48652548995`, commit `b62a8ce1`) passed both Ubuntu jobs after replacing the concrete engine pointer with playback callbacks.
- Run #327 temporarily failed due to duplicate filter-catalog definitions while the header and source updates were being committed separately. Run #328 temporarily failed because the settings-hash helper had been removed from `CameraOverlay.cpp` before its move into the UI source was committed.
- Run #329 (`48652888914`, commit `99e74bb4`) passed both Ubuntu jobs after both sides of those moves were present. No behavior change was intended; the 14 catalog arrays retain their exact values, and the hash function body was moved without modification.


### Continuation A: standalone source created (validation pending)

- Created `CameraOverlayDemoLibrary.h` with the narrow module API. `GetDemoLibrary` and `EnsureDemoLibrary` are exposed for the existing Sequencer indexing/cache code; the UI entry points used from `CameraOverlay.cpp` are declared with explicit context parameters.
- Created `CameraOverlayDemoLibrary.cpp` as a real translation unit containing the implementation and its explicit includes. The externally consumed functions now have external linkage; internal UI helpers and state remain private.
- `CameraOverlay.cpp` now includes the API header and no longer includes `CameraOverlayDemoLibrary.inl`. Its old private forward declarations for the library accessor and initializer have been removed.
- AfxHookSource CMake now lists the new `.cpp` and API header instead of the `.inl`; camera workflow path filters track the new files.
- The headless test now appends the actual `.cpp` implementation source to its generated test translation unit before ImGui instrumentation. This preserves current interaction coverage while Continuation B later replaces the generated-TU architecture.
- The old `.inl` remains temporarily as an unused backup. It must be deleted after the standalone module passes CI, so the repository does not retain duplicate implementations.
- Linux standalone-module verification and Windows Staging build are pending. No user testing is requested at this stage.


### Standalone module Linux verification and cleanup

- The first standalone-module test compile found two additional functions used directly by the Sequencer event-filter UI: `DemoLibraryEventAutocomplete` and `DemoLibraryStringAutocomplete`. They were added to the private module API and exported from the new implementation; they do not require the context.
- Camera regression run #335 (`48654151105`, commit `9a2ed0ec`) passed both Ubuntu jobs after that API correction. The storage regression reported `100% tests passed out of 1`; the independent extraction-helper test passed; the headless overlay reported `48,923 headless Paper overlay checks passed`; project persistence and transition regressions passed.
- Deleted the superseded `CameraOverlayDemoLibrary.inl`. CMake and the headless harness now reference only `CameraOverlayDemoLibrary.cpp`.
- Expanded the Windows workflow path filter to trigger the full Staging build and focused storage tests when the new module, its API/context headers, or AfxHookSource CMake file changes. Windows verification is pending on the workflow run triggered by this change.


### Standalone module API audit

- The standalone build exposed that `CameraOverlay.cpp` also calls `DemoLibraryEventAutocomplete` and `DemoLibraryStringAutocomplete` for the Sequencer's event filters. Both were added to the module API without a context parameter because they are pure UI/input helpers.
- Re-audited all functions defined by the former `.inl` against references from `CameraOverlay.cpp`. The remaining cross-translation-unit functions are now declared in `CameraOverlayDemoLibrary.h`: library accessor/initializer, seven context-aware UI entry points, and the two context-free autocomplete helpers.
- Run #335 passed after these API additions. Windows run #181 is currently executing the full Staging build and focused storage tests on the module-extraction source tree.


### Continuation B1: separate-TU headless harness implementation (validation pending)

- Added `tests/cinematic/overlay_test_hooks.h` declaring the existing ImGui tracking wrappers with matching signatures/defaults. Their definitions remain in the generated CameraOverlay fixture.
- Changed `test_overlay.py` so it no longer appends `CameraOverlayDemoLibrary.cpp` to the generated CameraOverlay translation unit. It now creates an instrumented copy of the production module source, includes the hook declarations, and compiles that copy as a separate source file in the same compiler invocation.
- The generated CameraOverlay fixture continues to own the fake engine/overlay state and constructs the real `DemoLibraryOverlayContext`; the module receives it through the production API. This now tests the actual separate-TU API/link boundary while retaining the same UI tracking hooks.
- The existing camera workflow already watches all of `tests/cinematic/**`, so the new hook header is covered without an additional path-filter change. Linux validation is pending on the new test architecture.


### Continuation B1: separate-TU headless test passed

- Camera regression run #339 (`48655739500`, commit `99a12016`) passed both Ubuntu jobs with the module compiled as a separate source file.
- The test now builds `CameraOverlayDemoLibrary_test.cpp`, an instrumented copy of the production module, as a separate object and links it with the generated CameraOverlay fixture. The fixture supplies the fake engine and context; `overlay_test_hooks.h` supplies declarations for the ImGui tracking functions implemented in the fixture.
- The same `48,923 headless Paper overlay checks passed`; the storage regression CTest and overlay source-extraction helper tests also passed.
- The first attempt exposed missing Linux test declarations for `INT_PTR`, `SW_SHOWNORMAL`, and `ShellExecuteW`. These were added to the test-only hook header under `#ifndef _WIN32`; no production code was changed for that failure.
- B1 is complete. B2 remains: the broader CameraOverlay test fixture still extracts bounded source regions, and those should be replaced incrementally with proper production seams without losing existing coverage.


### Continuation B2: source-extraction inventory

- Audited all source-region extraction in `test_overlay.py` after B1. The remaining copied production areas are the whole CameraOverlay namespace body, selected TF2 command/control blocks from `MirvCommands.cpp`, preview/attachment/collision stages from `RenderView.cpp`, label layout from `CampathDrawer.cpp`, optional collision code from `MirvCalcs.h/.cpp`, the collision command from `MirvCam.cpp`, render-cache manager from `Gui.cpp`, and command-marker update logic from `main.cpp`. NeoSequencer is instrumented to expose label/span data.
- Recorded the inventory, dependency problem, priorities, acceptance criteria, and guardrails in `OVERLAY_TEST_ARCHITECTURE.md`.
- First B2 priority is the remaining Sequencer indexing/seek/marker boundary in `CameraOverlay.cpp`, because the new Demo Library module already has an explicit context for the shared Sequencer state. Avoid a second owner of `SequencerTimeline` and do not capture context references in worker threads.


### Continuation B2.1 — Sequencer state and indexing extraction

- Added `CameraOverlaySequencer.cpp/.h` as the owner and API for the Sequencer timeline singleton and non-UI operations: asynchronous index lifecycle/cancellation, persistent cache load/save, automatic indexing of the active demo, playback/index identity matching, event filtering, and event seek lead-in calculation.
- Removed the Sequencer-owned `g_SequencerTimeline` definition from `CameraOverlay.cpp`. The remaining overlay and Demo Library UI use `GetSequencerTimeline()` / the existing `DemoLibraryOverlayContext`; the singleton has one definition in the Sequencer module.
- The indexing worker captures only the demo path and shared cancellation/progress state. It does not retain the overlay context or references to UI state.
- The headless overlay compiler already linked `CameraOverlaySequencer.cpp` as a separate source, but its fixture still referenced the former file-local `g_SequencerTimeline` and called `AutoIndexRequestedDemo()` without the now-required context. Camera regression run #345 failed at that stale test boundary; the storage, extraction-helper, and project/transition checks passed.
- Commit `9bfb6efa57d81854e640848de49d16c132dfe5a4` updated the fixture to acquire state through `GetSequencerTimeline()` and pass `MakeDemoLibraryOverlayContext()` to all four automatic-indexing test calls. No production algorithm or assertion was changed.
- Camera regression run #346 (`48670236936`) passed both Ubuntu jobs on commit `9bfb6efa`. The storage regression CTest and source-extraction helper test passed, the project/transition job passed, and the headless overlay reported `48,923 headless Paper overlay checks passed`.
- Windows run #186 (`48656976570`) passed the Sequencer module verification on parent commit `e2a7b0a1`; the commits after that point through the fixture repair changed tests/documentation only, not the production Sequencer module.
- Updated `CODE_CLEANUP_PLAN.md`, `OVERLAY_TEST_ARCHITECTURE.md`, and `tests/cinematic/README.md` to reflect the completed Sequencer extraction and the remaining generated-source boundaries.

### Next B2 priority — world-label layout helper

The next candidate is the CPU-only world-position label allocator currently embedded in `CampathDrawer.cpp` (`g_WorldLabelCells` and `PlaceWorldLabel`). `test_overlay.py` still copies this block into its generated fixture and directly manipulates its static map. Extract it into a small production helper with a reset/placement API, retain D3D drawing and projection in `CampathDrawer.cpp`, and test the real helper translation unit independently and through the headless harness. Preserve current placement behavior; this is a structural extraction, not a layout redesign.


### Continuation B2.2 — world-position label layout extraction (implementation and Linux verification)

- Added `CampathLabelLayout.cpp/.h` as a CPU-only production helper. It owns the world-position cell map and three-row slot allocator; its API exposes `Reset()` and `PlaceWorldLabel(...)`.
- `CampathDrawer.cpp` now calls `AfxHookSource::CampathLabelLayout::PlaceWorldLabel`. Camera projection, depth handling, text rendering, and D3D integration remain in `CampathDrawer.cpp`. The old inline allocator and its `bitset/map/tuple` includes were removed.
- Removed the `CampathDrawer.cpp` source-region extraction from `tests/cinematic/test_overlay.py`. The overlay fixture calls the production helper API and compiles `CampathLabelLayout.cpp` as a separate source file.
- Added `campath_label_layout_tests` / `campath_label_layout_regressions`. Direct tests cover coincident stack allocation, independent and neighboring world cells, base-offset rounding, invalid/non-finite input, reset, and exhaustion of all 64 three-row slots.
- Added the helper to AfxHookSource CMake and both Linux/Windows regression workflow path filters. CI builds the focused helper target alongside Demo Library storage tests.
- Camera regression run #353 (`48671073812`) passed both Ubuntu jobs on commit `80c4fd5c`. The focused CTest run reported `100% tests passed out of 2`; it compiled the actual `CampathLabelLayout.cpp` into both the focused test and headless overlay. The overlay again reported `48,923 headless Paper overlay checks passed`; project/transition regressions also passed.
- Windows run #188 (`48671080923`) is still executing the full Staging build on commit `ebdd22b3`; its focused MSVC persistence/layout target configure/build/CTest steps are queued after the Staging build. B2.2 remains pending until those Windows checks finish.
- Updated `CODE_CLEANUP_PLAN.md`, `OVERLAY_TEST_ARCHITECTURE.md`, and `tests/cinematic/README.md` with the new module boundary, test command, and remaining B2 work.



### Continuation C — Demo Library implementation organization (initial audit)

- Re-audited `shared/DemoLibrary.cpp` after the cache serializer extraction. It is approximately 1,405 lines and its methods cluster into four responsibilities: persisted library roots/index selection/index options; per-root event/autocomplete catalogs and aggregate network diagnostics; root discovery/cache maintenance/index worker lifecycle; and paginated event search.
- The shared `Library` state explains some coupling: a single mutex protects entries/settings, catalog caches share `m_CatalogGeneration`, paginated search has a reusable-index session, and indexing has a worker/cancellation/progress lifecycle. Those ownership relationships should remain explicit; splitting individual methods without considering them would merely scatter state access.
- Candidate low-risk boundaries are a catalog/diagnostics implementation file (event catalog, autocomplete catalog, and network diagnostics) and a search implementation file (filter fingerprint and paginated search). Library settings persistence is already a coherent group, but it interacts with cache fingerprints and catalog generation; the exact split boundary still needs a dependency audit before moving it.
- Folder discovery and asynchronous indexing should remain one cohesive ownership unit unless a narrower seam can be introduced without separating worker cancellation from entry-state updates.
- No production code was changed during this audit. The next step is to inspect the catalog/search helper dependencies and existing tests, then choose the smallest extraction that improves ownership and independent testability.


### Continuation C — paginated Demo Library search extraction (verification pending)

- Moved `Library::Search(query)`, `Library::SearchNext`, and `Library::Search(filters)` from `shared/DemoLibrary.cpp` into the new `shared/DemoLibrarySearch.cpp`. The full matching logic, pagination cursor behavior, reusable-index session, source-root scoping, and stale-cache handling are unchanged.
- Added `shared/DemoLibraryInternal.h` for the small private helpers shared by catalog generation and search: ASCII lowercase normalization and filtering kill-icon deflection labels out of human-readable weapon matching. The search-filter fingerprint remains private to `DemoLibrarySearch.cpp`.
- Kept all mutable state on the existing `Library` instance: mutex, entries, cache directory, search-session index, filter fingerprint, and source-file identity. The moved methods continue to access the same private state as class member definitions; no second owner or new locking layer was introduced.
- Added `DemoLibrarySearch.cpp` and its internal helper header to the production AfxHookSource target, the focused storage-test target, and the manually assembled headless overlay compiler source list. Updated Linux and Windows workflow filters.
- Expanded `test_demo_storage.cpp` with a cache-backed synthetic demo covering ordered results, search-page continuation, text/event/player/attacker/victim/weapon/numeric-weapon/category/tick filters, and the existing deflection kill-icon exclusion. These tests exercise the public `Library` API with the actual new search translation unit.
- Linux and Windows CI verification for this refactor is pending. The preceding Campath reset fix is also awaiting the fresh run results on commit `fda84c34`; the prior Windows run had failed only on the stale `g_WorldLabelCells.clear()` reference at the render-pass reset call, now replaced by `CampathLabelLayout::Reset()`.


### Continuation C — cached catalogs and network diagnostics extraction (verification pending)

- Moved `Library::EventCatalog`, `Library::AutocompleteCatalog`, and `Library::NetworkDiagnostics` from `shared/DemoLibrary.cpp` into `shared/DemoLibraryCatalog.cpp`.
- Preserved their current behavior and ownership: all methods still use the same `Library` mutex, catalog generation, per-root event/autocomplete caches, global network-diagnostic cache, cache directory, and index-option fingerprint. No state was copied into the new translation unit.
- The shared private normalization and deflection-kill-icon helper is defined once in `DemoLibraryInternal.h` and used by both the Search and Catalog modules.
- Added the catalog implementation to production AfxHookSource CMake, the focused storage-test target, and the manually assembled overlay compiler list. Both Linux and Windows workflow path filters watch the new file.
- Expanded the storage fixture to exercise source-scoped event catalog aggregation, player/weapon/condition autocomplete values, exclusion of the `Deflect Rocket` kill-icon token, and aggregate network diagnostics read from cache headers.
- The Search implementation's convenience `Search(query)` overload also now has an explicit regression assertion. The new tests still compile and invoke the same public `Library` API.
- Linux and Windows verification for this combined Catalog/Search module layout is pending.


### Continuation C — settings and manifest persistence extraction (verification pending)

- Moved `Library::Initialize`, root manifest load/save, per-file index-selection load/save, indexing-option load/save, and the index-option getter/setter into `shared/DemoLibrarySettings.cpp`.
- Kept the existing binary formats and compatibility logic byte-for-byte. The manifest/selection magic values now live in the settings translation unit; index-options file version and category migration logic were moved without changing their field order, defaults, or supported versions.
- The existing `Library` instance remains the sole owner of the cache directory, roots, disabled-file set, index options, mutex, and catalog/search generation state. The moved member functions use that same state and retain the previous locking/order of operations.
- Registered the settings implementation in production AfxHookSource CMake, the focused storage-test target, and the generated headless overlay compiler source list. Updated the Windows and Linux workflow path filters.
- Existing tests already cover roots-manifest persistence, nested-root identity across restarts, per-demo indexing enabled/disabled persistence, indexing-option persistence, and compatibility/fingerprint rejection. The split intentionally adds no new storage format.
- Linux and Windows verification of this Settings/Search/Catalog module layout is pending.


### Continuation B2.3 — pure demo playback clock and seek-state helpers (verified)

- Added `shared/DemoPlaybackClock.cpp/.h` with explicit-input calculations for current interpolated demo time, client-time to demo-time mapping, and demo-time to nearest tick conversion.
- Updated `MirvCommands.cpp` to call the helper from its existing engine-facing wrappers. The wrappers still acquire `WrpVEngineClientDemoInfoEx` / `WrpGlobals`, preserve their previous missing-interface checks and return behavior, and compose the client-time conversion in the same order.
- The extracted formulas preserve the original arithmetic, including `std::round` behavior for positive and negative half-tick values. This is a dependency seam, not a timing-policy change.
- Added `demo_playback_clock_tests` / `demo_playback_clock_regressions` for exact-tick conversion, interpolation, client/demo clock offsets, positive and negative rounding boundaries, and composition of the helper calls.
- The headless overlay harness now links `DemoPlaybackClock.cpp` as a separate production source and includes its header. The existing extracted `GetCurrentDemoTime` engine wrapper uses the shared helper, retaining tests for missing demo information/globals and valid-engine behavior.
- Registered the helper in production AfxHookSource CMake, focused test CMake, Linux and Windows regression commands/path filters, and the manual headless compiler list.
- Camera regression run #385 (`48707714346`) passed both Ubuntu jobs on commit `d8fea35c`. The focused storage, Campath-label, and demo-playback-clock CTests reported `100% tests passed out of 3`; the headless overlay reported `48,923 headless Paper overlay checks passed`. The project/transition regression job also passed.
- Windows run #205 (`48707721007`) is still executing the full Staging build; focused MSVC persistence, Campath-label, and demo-playback-clock tests are queued after it. No Windows success is claimed yet.
- Remaining adapter candidates (seek observer, preview timing, POV/player-repair command boundaries) are still under review; no command registration or engine interface was moved.


### Continuation D1 — generated parser-backed TF2 entity-state fixture (verification pending)

- Confirmed the HLAE repository has no checked-in `.dem` fixtures. The pinned parser dependency (`davenonymous/tf-demo-parser-cpp`, commit `b2195ca9ded8ab3b8d16c8b09775857d8418e2fb`) already provides small synthetic demo helpers for send tables, string tables, player userinfo and PacketEntities.
- Added `tests/cinematic/test_demo_entity_state.cpp`. It generates a small valid Source demo in the temporary directory with a `CTFPlayer`, a RED Medic userinfo identity, player-state properties, and a subsequent update of TF2 condition bit 17 (shield charge).
- The test invokes the actual `DemoTimeline::EnrichEntityState` entry point, which opens the generated file through `tfdemo::DemoParser` and executes HLAE's real `EntityStateCollector`. It asserts parser diagnostics, player identity, class/team/alive/grounded snapshots, and the derived shield-charge condition event.
- Added the dedicated `demo_entity_state_parser_tests` CMake/CTest target. It links the pinned parser library and production `DemoEntityState.cpp`, `DemoTimeline.cpp`, and analysis implementation. It is deliberately separate from `demo_storage_tests`, whose throwing enrichment stubs remain intact.
- Updated the Linux and Windows workflows to build and run the new parser-backed target. The parser source revision and build options match the production AfxHookSource CMake configuration.
- Camera regression run #392 (`48710194377`) passed both Ubuntu jobs on commit `5c855342`. The new parser-backed CTest passed alongside storage, Campath label and playback-clock tests (`100% tests passed out of 4`); the headless overlay reported `48,923 headless Paper overlay checks passed`.
- Windows run #209 (`48710194398`) is executing the full Staging build on the same test revision; focused MSVC parser/persistence/helper tests are queued after Staging. No Windows success is claimed yet.
- This first fixture covers one deterministic network reconstruction path; projectile deflections, Medic charge drops, airshots/self-damage distinction, and native/reconstructed event reconciliation are not yet claimed covered.

### Continuation D1 — parser-backed TF2 EntityState fixture expansion (verified)

- Expanded `tests/cinematic/test_demo_entity_state.cpp` using the pinned production `tfdemo::DemoParser` and the actual HLAE `EnrichEntityState` / `EntityStateCollector` implementation.
- The parser-backed target now generates and exercises three deterministic network reconstruction cases:
  - `CTFPlayer` player state plus TF2 condition bit 17, asserting the derived shield-charge condition event.
  - A rocket projectile's networked deflection counter transition, asserting exactly one `derived_projectile_deflected` event, its common `object_deflected` alias, tick/category, and counter evidence.
  - A `CTFPlayer` with an owned `CWeaponMedigun`, full standard Medigun charge (item definition 29), and subsequent death, asserting `derived_medic_uber_drop`, tick/category, player identity, charge/item metadata, `uber_drop`, `medic_death` alias and evidence source.
- The Medigun fixture required send tables for two server classes and a static instance baseline for each. A parser callback trace verified the wire values and owner handle independently. The final assertion uses the actual reconstructed namespace (`derived_medic_uber_drop`) and context field (`player_name`), rather than the native event name/field.
- Linux camera run #399 (`48740078878`) passed on commit `4a452fb3dc92e48c88146e9e949305b8ee752d10`: all four focused CTests passed, overlay source-extraction tests passed, the headless interaction executable reported `48,923 headless Paper overlay checks passed`, and the project/transition job passed.
- Windows run #216 (`48740078875`) passed on the same commit: full CMake Staging build succeeded, focused persistence/parser/Campath/playback-clock targets configured and built, and CTest reported `100% tests passed, 0 tests failed out of 4`.
- The intermediate Medigun fixture attempts failed because of a missing class baseline and then a test lookup using the native rather than derived event name. Both were corrected; the final Linux and Windows runs above are the acceptance results.
- Still not covered by deterministic parser fixtures: airborne/landing-to-airshot interpretation, self-damage exclusion, headshots/backstabs, shield/stomp classification, and native/reconstructed event reconciliation. Do not treat these as verified.



## Fork-wide feature architecture reconnaissance (documentation-only)

- Reviewed the current `feature/code-cleanup` source tree at `4d55e7109fad3b02937032da13978618da21fa87`, the cleanup roadmap/log, the overlay test architecture, the cinematic-camera documentation, the Camera interaction audit, the Demo Library documentation, and the existing cinematic test targets.
- Recorded the agreed project direction: this is intended to be an independently maintained derivative based on a fixed HLAE foundation, with no routine upstream synchronization obligation. The cleanup scope is limited to fork-introduced or substantially extended features and the narrow inherited-code interfaces they require. Attribution, credits, dependency licenses and source provenance remain required.
- Added `FORK_FEATURE_ARCHITECTURE_AUDIT.md` as the first-pass inventory and follow-on review plan. It covers the Cinematic Camera/Sequencer, camera paths and rig evaluation, Scene Cache, recording/GPU capture/TF2 pass integration, TF2/TF2C-specific behavior, and Demo Library. It distinguishes candidate work from approved refactors and documents explicit non-goals.
- The reconnaissance confirms that the repository already has tests beyond the Demo Library: camera/path core, campath visualization, camera interactions, project transitions, Sequencer, Scene Cache, scene-pose capture, TF2 attachment/native-render paths, GPU capture, recording outputs/fast path/profile persistence/resolution, recorder sound and sampler backends. These test sources are present under `tests/cinematic`; some are registered as CTest targets while others are standalone scripts or are invoked by specific workflows. Their presence must not be confused with every test running in the latest focused CI jobs or with live game validation.
- Important structural observations recorded: `shared/CamPath.cpp` is large but already a standalone, directly tested domain module; `shared/SceneCache.h` is a substantial header with existing direct tests and needs an ownership/lifecycle review before any split; `CinematicProject.inl` is a candidate for a persistence-boundary audit; and the very large `MirvCommands.cpp`, `MirvCalcs.cpp` and `AfxStreams.cpp` mix inherited code with fork-specific integration and are not targets for wholesale cleanup.
- Added a follow-on candidate sequence: F1 Scene Cache ownership/lifecycle; F2 cinematic project persistence; F3 camera evaluation/engine adapters; F4 recording/capture integration; F5 game-specific compatibility boundaries. These are audits first, not automatic module-extraction commitments. TF2 POV visibility continuity remains a separate research proposal.
- Updated `CODE_CLEANUP_PLAN.md` to state the independent-fork boundary, restrict inherited-code changes, point to the new audit and record the F1–F5 review workstream plus separate 1.0 release-preparation gates.
- Rewrote `OVERLAY_TEST_ARCHITECTURE.md` to correct stale B2.2 and parser-fixture status, record B2.3/B2.4 accurately, and clarify which source extractions should remain conditional.
- This pass changed documentation only. No production source, test code, project/cache format or CI workflow was changed, and no new test result is claimed. The audit began from branch HEAD `4d55e7109fad3b02937032da13978618da21fa87`; all commits in this reconnaissance pass are documentation-only. The latest verified production-code result remains Linux run #399 and Windows run #216 on `4a452fb3dc92e48c88146e9e949305b8ee752d10`.


### Continuation B2.3 / B2.4 — seek-state boundary and render-cache audit (implementation added; CI pending)

- Extracted pure campath seek progression from `AfxHookSource/MirvCommands.cpp` into `shared/DemoSeekState.cpp/.h`. The helper owns the pending seek snapshot and evaluates inactive, pending, completed, cancelled and timed-out states from explicit tick/time inputs.
- Preserved the existing forward/backward arrival predicate, backward one-tick tolerance, missing-tick behavior, 120-second timeout and unsigned millisecond-counter wrap-around. The Source wrapper still owns engine acquisition, collision reset, native command execution, tick-marker begin/end/cancel and post-seek playback commands.
- Added `demo_seek_state_tests` / `demo_seek_state_regressions` and documented the focused command in `tests/cinematic/README.md`. The headless overlay harness links the same production helper and continues exercising the actual extracted campath-seek adapter.
- Registered the source/header in the production AfxHookSource target, the focused test target, the manually assembled overlay compiler command, and Linux/Windows workflow path filters, build targets and CTest filters.
- Completed the B2.4 render-cache audit. `CImGuiRenderCacheManager` remains in `Gui.cpp`: its D3D9 buffer ownership, font texture, presentation sizing and render-thread lifecycle do not form a safer independent module boundary. The real source region is already compiled by the headless harness against a fake D3D9 device, including queue concurrency, CPU snapshot ownership, target checks, state restoration, failure, reset and recreation coverage. The `main.cpp` marker integration and test-only NeoSequencer instrumentation also remain bounded.
- Updated the cleanup plan, overlay test architecture and fork-wide architecture audit to record the decisions and remaining boundaries.
- Linux camera regression run #404 (`48781815187`) passed both Ubuntu jobs on commit `5d235aa12e4bea84cce2a60841ac322553b064a8`, including the extracted seek-state CTest and the headless overlay harness. Windows Release run #219 (`48781815208`) passed on the same commit: the full CMake Staging build and all focused persistence/camera helper tests succeeded. These runs verify B2.3/B2.4; they predate the later D2 parser-backed gameplay-moment work.

### Continuation D2 — parser-backed gameplay moments and native/network reconciliation (Linux verified; Windows pending)

- Expanded `tests/cinematic/test_demo_entity_state.cpp` with generated `SVC_GameEventList` and `SVC_GameEvent` messages encoded through the pinned `tf-demo-parser-cpp` API. The test first checks that the pinned parser itself decodes the native `player_hurt` and `player_death` records.
- Added a two-player `CTFPlayer` fixture whose victim network state transitions from grounded to airborne and back to grounded. The complete `DemoTimeline::Read` path verifies that an enemy `TF_CUSTOM_ROCKET_DIRECTHIT` against the airborne player matches the airshot moment, while same-player damage and a hit after landing do not.
- The same native death stream covers custom-kill codes for headshot, backstab, shield-charge impact, Boots stomp and Cleaver. It verifies the expected special-kill/moment filters and ensures Cleaver damage is not accidentally treated as a special kill.
- Extended the projectile fixture with a native `object_deflected` event and the Medic fixture with a native `medic_death` event. Full indexing asserts each corroborating network reconstruction is merged into the native event, carries the network evidence fields, and leaves exactly one visible native event.
- Fixed a production interpretation gap in `EnrichNetworkEventContext`: native rocket-direct-hit `player_hurt` records are now promoted to airshots only when the network snapshot shows the victim airborne and the attacker is a known, distinct player. The geometry-inferred projectile direct-hit path also now requires a known, distinct attacker before adding airshot flags, preventing self-inflicted hits from appearing as airshots.
- Updated `tests/cinematic/README.md`, `CODE_CLEANUP_PLAN.md`, and `FORK_FEATURE_ARCHITECTURE_AUDIT.md` to describe the new cases, evidence requirements and remaining live-demo limitations.
- Linux camera regression run #406 passed on commit `9173af7`, including the expanded parser-backed CTest and the headless overlay job. Windows Build Release run #221 (ID `48806488920`) was still in its full Staging build at this log update; focused MSVC tests are queued after it. Re-run both platform gates on the final audit commit before D2/E acceptance. No merge has been performed.

### Continuation E / F1 — ownership and lifecycle review (audit in progress)

- Reviewed the Demo Library asynchronous index worker. `Library::~Library` requests cancellation and waits before object members are destroyed; the worker consumes copied file/options inputs and communicates through the owner's mutex plus shared cancellation/progress atomics. The `StartIndexing`/`Cancel`/`Poll`/`Progress` lifecycle is controlled by its owning UI thread, not offered as a general concurrently callable API.
- Verified the overlay search worker captures only copied filters/cursor and a pointer to `g_DemoLibrary`. `g_DemoLibrary` is declared before `g_DemoLibraryUi`, whose `SearchWorker` future therefore joins during reverse static destruction before the Library object is destroyed. The Sequencer worker captures its file and shared cancellation/progress tokens by value, never `this`; its state destructor requests cancellation and its first-declared future is destroyed last, joining before the state storage disappears.
- Removed the empty `Internal::Lower` alias block from `shared/DemoLibrary.cpp` and made its remaining use explicit as `Internal::Lower(...)`; the required `DemoLibraryInternal.h` declaration remains included. Removed unused `<thread>` from `CameraOverlayDemoLibrary.cpp` and unused `<climits>` from `CameraOverlaySequencer.cpp`. Added comments beside the owning fields/globals to preserve the verified lifetime and owner-thread contracts. No scheduling, synchronization, cache or persistence behavior changed.
- Completed F1 Scene Cache ownership/lifecycle audit; see `FORK_FEATURE_ARCHITECTURE_AUDIT.md`. `SceneCache.h` remains one CPU-owned cache/history implementation, while Source capture/submission, overlay synchronization/publication and focus/device notification retain separate existing adapters. Existing `scene_cache_core`, `scene_pose_native`, `scene_capture_stage` and related camera tests already exercise the meaningful boundaries. No production split was justified.
- Expanded `tests/cinematic/README.md` with the exact Scene Cache test names and commands. Updated the plan and architecture audit to record F1's keep-together decision.
- D2 Linux run #406 passed the expanded parser-backed suite and headless overlay on code commit `9173af7`. Windows run #221 (ID `48806488920`) remained in the full Staging build at the time of this log update; focused MSVC tests follow it. The low-risk include/comment and audit documentation changes above require fresh Linux/Windows checks before E is accepted.
- No merge has been performed. E remains in progress until the final candidate's automated checks and diff review pass, followed by the user's local TF2/TF2C runtime test.

#### D2 / E audit candidate correction

- Linux camera regression run #407 (`48809763935`) failed in the focused `demo_storage_tests` build: `DemoLibrary.cpp` still calls `Lower` once in `Library::Refresh`, and the first cleanup attempt had removed its required `DemoLibraryInternal.h` declaration along with an unused alias. No test executed beyond that compile failure.
- Corrected the source by restoring `DemoLibraryInternal.h`, removing only the empty alias block, and qualifying the call as `Internal::Lower`. The separate unused `<thread>` and `<climits>` removals are unchanged. Fresh Linux/Windows CI on the corrected commit is required before E acceptance.


### Continuation F2 — Cinematic project persistence ownership audit (complete; no production split)

- Traced \`CinematicProject.inl\` as included at the end of \`MirvCam.cpp\`. It contains both project serialization/loading and the runtime camera/sequence/campath bake operation. The save/load code directly uses private \`MirvCam.cpp\` state (\`g_CameraMutex\`, \`NamedCameraRig\`, paths, clips, modifiers, selected rig/demo/sequence and undo/redo lifecycle), and coordinates \`g_CommandSystem\` tick markers, \`TimelineTimebase\`, recovery callbacks, preview teardown and Source custom-aim codecs.
- Confirmed load's transaction shape: it parses and validates local path/rig/clip/marker/modifier/timebase replacements, checks \`END\` and trailing whitespace, then changes live state only after all validation succeeds. The writer enforces a 64 MiB limit and replaces via a temporary file and platform replacement/rename. Current saves write project version 11; the loader accepts versions 1–11.
- \`MirvCam_Bake\` is not persistence: it uses the same lock and live evaluators (\`EvaluateIndividualCamera\`, \`EvaluateSequence\`, \`EvaluatePlaybackPose\`), samples optional immutable Scene Cache frames, inserts transition/path/adjustment boundaries, and restores camera runtime state through a local RAII snapshot. It should remain in the camera runtime owner.
- Reviewed \`tests/cinematic/test_camera_project.py\`: it includes the exact production \`.inl\` in an isolated fixture, with only Source/overlay dependencies stubbed at the boundary. Existing tests cover v11 round-trip, v10/v9 backward reads, command markers/modifiers/timebase, unsupported custom aim serialization without overwriting an existing file, malformed/truncated project rejection without partial live state replacement, individual/campath/sequence baking and runtime-state restoration. It is registered as Unix CTest \`camera_project_transitions\`; Windows compiles the production inl through the full \`MirvCam.cpp\` translation unit but does not run this Python fixture.
- Decision: retain \`CinematicProject.inl\` in \`MirvCam.cpp\`. A useful separate persistence module first needs a value-owned \`CameraProjectState\` contract and explicit adapters for custom aim codecs, marker state, recovery and preview teardown. Simply moving the inl or exporting the anonymous namespace's state would widen coupling and put the existing transaction order at risk. No project format, recovery or production code changed.
- Updated \`CODE_CLEANUP_PLAN.md\`, \`FORK_FEATURE_ARCHITECTURE_AUDIT.md\` and \`tests/cinematic/README.md\` with the decision, current ownership, transactional invariants and test invocation.

 
### Continuation F3 — camera evaluation and engine adapters (audit complete; CI integration added)

- Traced the fork-specific camera path across `MirvCalcs.cpp`, `MirvCam.cpp`,
  `RenderView.cpp`, `MirvCommands.cpp`, `MirvCalcs.h` and
  `CameraCollisionSettings.h`. The shared attached controller owns legacy and
  saved-camera follow/orbit/framing state; Source tracing and swept collision remain
  part of that same engine-backed controller.
- Confirmed separate owners for global free/path collision history, legacy attached
  history, each saved rig's `Follow` state and follow-cache checkpoints, camera
  definitions/targets/clip modifiers, render-frame override order and native
  seek/preview command lifecycle.
- Decision: no additional production extraction. A separate controller would need
  a new trace-query API plus explicit ownership for Source entity identity, reset
  generations, render time and saved-rig checkpoints. Extracting a small one-caller
  interpolation helper or demo-clock adapter would not create a valuable independent
  module. The pure demo-clock and seek-state seams already extracted in B2.3 remain.
- Documented the ownership graph, trace/thread boundaries, preserved render order,
  test coverage and the reason to retain the controller in
  `FORK_FEATURE_ARCHITECTURE_AUDIT.md`.
- Added a camera test section to `tests/cinematic/README.md`. The pre-existing
  `camera_interactions`, `tf2_attachment_sampling` and `camera_motion_core`
  tests were registered with CTest but were not part of the focused camera workflow.
  Added them to that Linux workflow so future changes to the attachment/controller
  sources run the same production-function/fake-engine regressions automatically.
- Verification pending on this commit. These are headless Unix tests; the Windows
  Staging build compiles the production Source adapters but does not run the two
  Python/g++ fixtures. Live TF2/TF2C camera behavior remains unverified here.



### Continuation F4 — recording and capture integration (audit complete; CI integration added)

- Traced the fork-specific recording additions across `GpuScreenCapture.cpp/.h`,
  `GpuCaptureFifo.h`, `GpuSamplerSchedule.h`, `RecordingTiming.h`,
  `RecordingResolution.inl/.h`, `Tf2RenderPass.inl`, `Tf2PovSpectate.inl`,
  `AfxStreams.cpp`, `d3d9Hooks.cpp` and the TF2 frame-stage hook in `main.cpp`.
- Confirmed the pure resolution-planning seam is already in
  `shared/RenderResolution.h`; the Win32/engine resolution controller, D3D resource
  backend, TF2 ABI/render pass hooks and inherited stream/worker coordinator have
  distinct owners and lifecycle contracts. No additional production module split
  was justified.
- Documented the D3D9Ex surface-device probe, LUID-matched D3D11 adapter, bounded
  three-slot rings, query synchronization, reset invalidation, pre-activation CPU
  fallback vs. post-activation take failure, and reference-counted CPU-only worker
  handoff. Also documented the ordinary capture-node GPU-release queue and shutdown
  drain, saved/restored TF2 render targets/depth/viewport, and frame-scoped POV
  observer field restoration.
- Added a test guide to `tests/cinematic/README.md` for GPU device probing, sampler
  scalar/SSE equivalence, output policy, FFmpeg packing/writes, native TF2 pass/POV
  adapters, scene-capture frame-stage ordering and resolution planning.
- Added those pre-existing focused tests to the Linux camera regression workflow and
  added their source/test paths to its triggers. The tests use fake devices/engine
  services; they do not stand in for real D3D9Ex/D3D11 driver behavior, pixel output,
  Windows window-manager behavior or live TF2/TF2C runtime.
- Verification pending on the new workflow commit. The current F3 run #411's
  project/transition job passed; its overlay/storage job was still running during
  this F4 audit.



### F4 CI fixture correction

The first run of the newly added F4 group exposed two stale test fixtures rather
than production failures. `tf2_native_render` was compiling the updated
`Tf2RenderPass.inl` without stubbing the new scene-preview and guarded-cvar
interfaces; `scene_capture_stage` extracted the live frame hook but did not stub
the new `RecordingResolution::Frame` call. Added narrow fixture declarations and
an assertion that resolution publication occurs at FRAME_START, before natural
rendering. The other four tests in the capture group passed on the initial run.
The corrected group is being rerun; no production source was changed.



The rerun showed that the remaining `tf2_native_render` failure was a link mismatch:
the production `Mirv_Tf2_RenderGroups` API had gained its scene-preview boolean,
but the render fixture still supplied the previous two-argument mock. Updated the
fixture to the current three-argument contract. The other five F4 tests passed in
that run; the corrected TF2 render fixture is being rerun.


### Continuation F5 — TF2 / TF2 Classified compatibility and ABI inventory (audit complete)

- Compared the Source SDK routing and hook setup in main.cpp, the Source SDK
  version enum, Tf2Flex.cpp, Tf2RenderPass.inl, Tf2PovSpectate.inl,
  ClientToolsTf2.cpp and the client-DLL address discovery in addresses.cpp.
- Recorded that both TF2 and TF2 Classified enter the common adapter family, but
  actual render-pass support additionally requires VClient017 and the expected
  model/render interfaces. POV spectating probes supported engine-client factories
  and depends on observer receive-table fields. Flex/eye features use fixed
  Source SDK 2013 vtable slots and architecture-specific function-pointer types.
- Recorded the C_BaseAnimating::RecordBones signature discovery and deferred
  Detours install path: separate TF2 Win32/x64 signatures, a distinct Classified
  x64-style signature, and an optional-hook warning if resolution or attach fails.
  Normal executable detection recognizes tf2classified_win64.exe; forced Source
  SDK selection must not be mistaken for binary validation.
- Identified the narrower preview cvar branch: Tf2SceneDrawVisibility is
  _WIN64 + TF2 only, so its cached-scene live-effect cvar scope does not run for
  TF2 Classified or Win32. This does not impose that restriction on all the
  other TF2/TF2C pass hooks.
- Cross-checked MultiBuild.cmake / AfxBuildScript.cmake: the default Windows
  Staging configuration builds both Win32 and x64 presets. Windows run #224
  passed the full Staging build; this is compile evidence, not live execution.
- Corrected the README architecture wording: tf2_native_render explicitly defines
  _WIN64; scene_capture_stage compiles both non-_WIN64 and _WIN64 preprocessor
  branches using the host compiler, not a genuine 32-bit executable. The actual
  Win32 compile check is the Windows Staging Win32 preset.
- Reconfirmed that doc/CINEMATIC_TIMESCALE.md and shared/CinematicTimeBuilds.h
  list exactly three TF2 engine images. Without TF2_ENGINE_X64 / TF2_ENGINE_X86,
  CI skips PE-image validation and checks table sanity only. TF2 Classified is
  not in that patch table.
- Decision: no common runtime-version abstraction, blanket support claim or
  additional production extraction. Preserve per-feature gates and fail-closed
  behavior; new build support requires explicit ABI/image evidence and a focused
  regression fixture.
- F4's corrected Linux camera workflow on the final render-fixture signature
  correction is still pending; F5 itself is documentation/inventory only.
  Final verification and branch diff review remain in E.



The latest render fixture run confirmed the POV observer, TF2 pass dispatch,
recording worker and capture-functor checks all executed successfully. The remaining
compile failure was in the independent model-grouping fixture at the bottom of the
same script: its three test calls still used the earlier two-argument grouping API.
Updated all three assertions to pass the current scene-preview boolean explicitly
(false), keeping the existing grouping expectations unchanged. The corrected
workflow is being rerun.



### Continuation E — final audit and automated verification (complete; local runtime handoff remains)

- Reviewed the complete compare from base `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7`
  through the final tested candidate `8ca0d8dc0d648d1fa5add3759e6bcabd6d876cd6`.
  It contains 46 expected files (11,004 additions / 6,484 deletions): Demo Library
  and overlay module extraction, cache/search/catalog/settings splits, camera/seek
  helper extraction, parser-backed TF2 event tests, focused workflow wiring and
  cleanup/architecture/test documentation. No unrelated subsystem files were
  changed.
- Verified the final camera regression workflow run #416
  (`48922907732`) on `8ca0d8dc`: both jobs passed. The project job passed custom
  resolution planning, movie audio clock, build-table checks, project transitions,
  F3 attachment/collision/pose-sampling checks and all six F4 recording/GPU/TF2
  render-adapter tests. The overlay job passed musical timeline, clip gestures,
  storage/campath label tests, source-extraction helper tests and the complete
  headless Sequencer/Bezier overlay harness.
- D2 parser-backed event coverage was already green in Linux run #410
  (`48811775685`) on `79adc872`; Windows run #224 (`48810456162`) on
  `3f17e1f` passed the complete Win32+x64 Staging build and focused persistence/
  camera tests. The Git comparison between `3f17e1f` and `79adc872` contains
  only four documentation files, so the tested production source is unchanged.
  Subsequent F3–F5 changes add only workflow, test-fixture and documentation
  changes; no production translation unit changed after that Windows build.
- Closed the stale D2 Windows-pending note in the plan, updated F4/F5 verification
  status, and recorded the exact CI evidence and remaining manual runtime gaps.
- Remaining user-owned validation: real TF2 demo playback and capture, TF2
  Classified where available, actual D3D9Ex/D3D11 device reset/pixel behavior and
  Windows window-resolution changes. The headless/fake-device checks and Windows
  compilation do not replace these.
- No merge or merge request was performed. The branch remains isolated until the
  user has completed their runtime pass and explicitly authorizes any merge.



### Final coverage audit correction — run every registered portable regression before handoff

A second pass compared every `add_test` registration in
`tests/cinematic/CMakeLists.txt` against every active workflow. It found seven
registered regressions that were present in CMake/README but not executed by the
targeted workflows: `camera_core`, `sequencer_core`, `scene_cache_core`,
`scene_pose_native`, `overlay_input_native`, `dense_path_drawer` and
`campath_visualization`. They cover important pre-existing math, Sequencer,
Scene Cache, render-pose, native overlay input, draw-path and Campath behavior.
This did not indicate a known code defect, but it was an automation gap and made
the prior "all automated gates" statement too broad.

- Expanded the Linux camera workflow to build every native test executable and
  run the entire registered Unix CTest suite. This also executes all Unix-only
  fake-engine, parser, capture and overlay-source tests in one final pass.
- Expanded Windows CI to build and execute every portable native C++ CTest,
  including camera/Sequencer/Scene Cache/Campath visualization, in addition to
  Demo Library persistence and parser-backed event tests.
- Expanded Windows workflow path filters to include the F3/F4 production adapter
  sources and the source files used by the portable tests, so future changes to
  these reviewed areas keep their Windows build/test gate active.
- Updated the test README with full Linux and Windows commands and explicit
  platform coverage limitations.
- The final verification gate has been reopened until the expanded CI runs pass.



### Final recording regression inventory correction

The full source-tree test inventory found seven additional self-contained recording
fixtures that were not registered in CTest: readback-pool lifetime, FFmpeg
diagnostics, image matte, NVENC color/alpha graph, player holdout, recorder sound
mute, and recording-profile persistence. These exercise production functions via
deterministic fake D3D/engine services; only the NVENC graph test additionally uses
FFmpeg/ffprobe with a CPU encoder substitute. They are now registered as Unix CTests
and included in the full-suite workflow. CI installs FFmpeg tools explicitly.
This closes the remaining self-contained recording-test automation gap.

The classic XML stock-bake comparison remains intentionally fixture-driven:
`test_stock_bake.py` requires an external XML file plus a historical HLAE Git ref,
and the repository contains no classic-bake XML fixture. It is documented as an
optional compatibility check rather than silently skipped or treated as a green
automated gate. Real Valve engine binaries for the recorder-sound resolver are also
not in CI; its fake-interface resolver test runs, while the optional binary scan
remains dependent on a local installed engine directory.



The first expanded full-suite run compiled most native targets but exposed a stale
assertion in the previously unbuilt sequencer_tests: it referenced the removed
Event::Search cache member. The current implementation intentionally avoids
persisting duplicate joined search text and uses DemoTimeline::TextMatcher over
event names, summaries and fields. Updated the regression to exercise the actual
matcher against the resolved attacker-name field while retaining the punctuation
check on Summary. No production source change was needed.


The next full-suite link exposed that sequencer_tests also needed explicit test
doubles for the two network-enrichment entry points moved into DemoEntityState.cpp.
Kept this target parser-independent as intended: its indexing fixture now disables
network reconstruction explicitly, and the two test doubles throw if that boundary
is crossed unexpectedly. The dedicated demo_entity_state_parser_tests target
continues to link and exercise the real parser and reconstruction code. This avoids
silently stubbing the parser-backed regression or pulling the external parser into
the unrelated Sequencer command/index test.


A follow-up compile caught that the optional command-line demo loop is outside the
Indexing() helper. Added its own explicit parser-independent IndexOptions in main,
so it uses the same no-network-reconstruction scope and the throwing test stubs
remain a guard against accidentally crossing into the network path.


The full-suite link now isolated the last missing parser-independent dependency:
`EnrichEvents` is implemented in `DemoTimelineAnalysis.cpp`, which the old
Sequencer target had omitted when that analysis was split out of `DemoTimeline.cpp`.
Added the real analysis translation unit to the Sequencer target. The test still
uses throwing stubs only for the two network reconstruction entry points and
explicitly disables that path in its synthetic demo fixture.


A final standalone-source scan identified test_sampler.cpp as a separate C++
correctness program, not merely a helper for test_sampler.py. Added it as the
sampler_core CTest and included it in Linux and Windows native target/test lists.
It covers randomized scalar/SIMD kernels, temporal sampling, CPU-vs-GPU schedule
semantics, FIFO ordering and timing/log behavior; it does not claim actual GPU
shader or driver execution.



### Full-suite fixture updates after the first 30-test run

The newly enabled complete suite surfaced five dormant test issues, all in test
boundaries rather than production runtime paths:

- `sequencer_core` still read derived attacker/assister names directly from
  `Event::Fields`. Those values are now supplied by DemoTimeline's enriched-field
  overlay; changed the test to use the public `GetField` lookup and retained the
  rename/history assertions.
- `scene_cache_core` relied on side-effecting `assert(cache.Append(...))`
  expressions. CMake Release defines `NDEBUG`, removing those operations and
  causing a later invalid access. Re-enabled assertions for every native test
  target on MSVC and GCC/Clang so Release-mode CTest actually executes the checks.
- `scene_pose_native` extracted an older `CampathDrawer` dispatcher shape. Added
  the current transition-guide query, the extracted `CampathLabelLayout` header,
  and the two-bool render-functor constructor used by production.
- `overlay_input_native` lacked the current Win32 cursor API stubs and recording
  hotkey adapter declarations; supplied narrow deterministic fakes for those
  boundary calls.
- `nvenc_color_alpha` mocked the pre-capability `COutVideoStreamCreator`
  interface. Added the current default `GetGpuCaptureSettings` method and the
  leaf `GpuCaptureSettings::Output` field while keeping the CPU encoder substitute.

The initial complete run had 25 of 30 CTests pass; the failures above are being
rerun after the fixture corrections. No production source code was changed.



The scene-pose dispatcher fixture now links the real `CampathLabelLayout.cpp`
module referenced by the production render-frame callback, and adds a focused
assertion for the newer transition-guides-only draw path when normal camera guides
are disabled/empty.


#### Sampler test platform split

The first CTest registration attempt made sampler_tests a native CMake target on
both platforms. GCC rejected two MSVC-qualified member override declarations in
EasySampler.h; the established Unix test_sampler.py already applies those two
syntax-only changes in a temporary copy and compiles the same test_sampler.cpp
plus production EasySampler.cpp. Kept sampler_backend_equivalence as the Unix
CTest (it covers scalar/SIMD kernels, temporal sampling, GPU-schedule CPU
equivalence and FIFO), and made the direct sampler_core target conditional on
MSVC. Linux no longer tries to compile the unadapted source; Windows continues
to build/run it with its native compiler.


The next full CTest run passed 29/30 tests; the sole remaining failure was in
`scene_pose_native`'s consolidated camera-rig adapter, not the preceding scene
capture, entity label, scene-proxy dispatch, overlay input or recording tests.
The test evaluated a camera pose and immediately issued a manual blend without
mirroring that result into the fake render-view's LastCameraOrigin/Angles/Fov.
Production intentionally starts a manual transition from the last rendered view
(`RigCapture`), not directly from the logical outgoing rig definition. Added
`FixtureSetRenderedPose` and called it at the transitions where the test models
a just-rendered outgoing camera. The separate transition test that intentionally
starts from its preconfigured legacy live view remains unchanged. No production
transition behavior was modified.


The corrected camera-rig fixture now reaches the campath → saved-camera return
blend. The last stale assertion expected the outgoing campath to continue advancing
during that transition. Production explicitly freezes the outgoing rendered view
at command time for manual transitions; the correct midpoint at client time 113 is
therefore the average of the captured time-112 view and the incoming camera pose,
not the time-113 campath sample. Updated that single expected value and documented
the frozen-source invariant. No production code changed.


### Full-suite camera-rig fixture correction

The newly enabled complete Unix CTest suite reached 29/30 passing on camera run
#428. Its only failure was `scene_pose_native`, in the consolidated camera-rig
transition fixture. Immediately before a later manual campath blend, the fixture
evaluated the outgoing path pose but did not mirror it into the fake render-view
state. Production deliberately captures the last rendered view for the frozen
outgoing transition source; the old assertion instead expected an earlier stale
value from the unrelated attach/capture setup. The fixture now calls
`FixtureSetRenderedPose` after the outgoing path evaluation, snapshots that
position as `frozenTransitionSource`, and asserts the transition holds that pose
while paused and blends from it at the midpoint. This changes no production code.
The full 30-test Linux CTest suite is being rerun. Windows run #233 passed the full
Win32+x64 Staging build and all portable native C++ tests; `scene_pose_native` is
Unix-only.



### Expanded full-suite reruns — dormant scene-pose fixture reconciliation

The first full 30-test Linux CTest run (#429) reached the camera-rig transition
fixture and exposed an outdated expectation about the outgoing rendered pose.
The production behavior freezes the last rendered source at command time; the
fixture now mirrors the evaluated pose into the fake render-view before issuing
the transition and asserts against that captured source. This changed test code
only.

The next run (#430) passed the project/transition job and 29/30 CTests. It exposed
two more stale assertions in the long-standing Unix-only \`scene_pose_native\`
fixture:

- Sequence preview range intentionally includes a one-second tail after the
  final clip's transition end. For the fixture's final clip at 20 with a
  two-second blend, the upper bound is 23, not 22. Updated both the range and
  End-key assertions.
- The camera project regression explicitly supports overlapping transition
  envelopes: a later transition may begin while the previous transition is
  still active. The scene-pose fixture incorrectly expected the edit to fail.
  It now inserts an overlapping transition, checks the composed pose at client
  time 21.5 against the expected 142.1875, removes the temporary clip, and then
  continues the existing removal/undo/redo checks.

These are fixture corrections; no production translation unit changed. The
third full Linux camera workflow run (#431) is the verification gate for them.


### Final automated verification — complete

The expanded Linux camera regression workflow #431 (run ID
`48966168531`) completed successfully on test-fixture commit
`7b7923b188ad24049a86806172b1cdaa5f485bf7`. Both jobs passed:

- The project/transition job passed custom-resolution planning, the independent
  movie-audio clock, supported TF2 build-table checks, project persistence and
  blend transitions, attachment/follow/collision sampling, recording, GPU
  capture and TF2 render-adapter checks.
- The overlay job passed the complete registered Unix CTest suite: **30/30
  tests passed** in 108.70 seconds. Overlay source-extraction tests passed,
  the pinned Dear ImGui dependency was fetched, and the headless Sequencer/
  Bezier overlay harness compiled and exercised successfully.

The full suite includes the corrected `scene_pose_native` fixture. Its sequence
preview upper bound now reflects the one-second tail beyond the final transition,
and its overlap case verifies the composed result while two transition envelopes
are active. The production evaluator and transition rules were not changed for
these fixture corrections.

Windows Release run #233 is recorded as passing the full Win32+x64 Staging build
and all portable native C++ CTests. The later commits after production snapshot
`8ca0d8dc` modify only workflow wiring, test fixtures and documentation; no
production translation unit changed during the final Linux fixture corrections.

The only remaining checks are runtime validations that require the user's local
game and hardware environment: opening real TF2/TF2C demos and inspecting indexed
events, validating native bookmark synchronization against game-produced files,
and exercising actual GPU/device reset, pixel output and window-resolution
behavior. These limitations are recorded in the plan and test README.

No pull request or merge was created. The cleanup branch remains isolated pending
the user's runtime pass and explicit merge authorization.


### User runtime verification — accepted legacy `.hlae` compatibility break

On 2026-12-12 the user completed the local runtime pass. The tested TF2/TF2C
demo and Demo Library workflows, native bookmark synchronization, real scene
capture/preview, GPU/device behavior and window-resolution checks all appeared
to work as expected in the user's environment.

One compatibility exception was reported: older `.hlae` sequences no longer
work on `feature/code-cleanup`. The user considers this acceptable for the
cleanup branch and retains `feature/cinematic-campath` as a fallback for those
sequences. This is recorded as an accepted compatibility limitation, not as a
passed backward-compatibility test. No loader change or attempt to restore old
sequence support was made.

The runtime-validation gate is therefore recorded complete with this exception.
The cleanup branch remains unmerged; do not create or merge a pull request
without the user's explicit approval.

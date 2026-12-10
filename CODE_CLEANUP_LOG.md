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
- [~] Stage 1 — Testing foundation implemented; latest expanded storage suite awaits CI.
- [~] Stage 2 — Overlay source extraction hardened and cache translation unit added to the generated harness; a fully independent UI test architecture remains future work.
- [~] Stage 3 — Demo Library UI extracted to a same-translation-unit include; a separate compiled module with an explicit state/context interface is not yet safe.
- [~] Stage 4 — Cache serializer extracted to its own module; bookmarks and collections remain cohesive standalone modules with new regression coverage.
- [~] Stage 5 — Test documentation and an initial include/dependency cleanup completed; broader review remains.
- [ ] Stage 6 — Final verification and handoff.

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

The harness still assembles a generated C++ translation unit from production source ranges. This is an incremental hardening step, not a complete replacement of source extraction. Its explicit compile source list now includes `DemoLibraryCache.cpp`, matching the CMake storage target and production target after the cache module split. The extracted cache implementation was also added to the harness's separate compiler source list so it links after the cache-module split.

## Stage 3 — CameraOverlay decomposition (first extraction)

Extracted the Demo Library, bookmark, and collections implementation block from `CameraOverlay.cpp` into `CameraOverlayDemoLibrary.inl`. It is included at the same location in the original translation unit, preserving the existing private state and linkage. The previous UI CI run (#270) passed with the extracted include expanded by the test harness.

This reduces the main overlay source file by approximately 4,100 lines, but does not yet create a separately compiled `.cpp` module. A deeper interface/state refactor is still needed before that can be done safely.

## Stage 4 — Demo data layer cleanup (in progress)

- Introduced `DemoLibraryCache.h/.cpp` to separate persistent `.didx` cache serialization from folder/index/search orchestration in `DemoLibrary.cpp`.
- The current cache format version remains 26. A compile-time assertion keeps the header's current version aligned with the distinct Deaths category layout version.
- Cache I/O now has an explicit `CacheStorage` namespace and `DemoLibrary.cpp` calls that API with fully qualified names. The cache header exposes the unchanged format version (26) and shared primitive serializers.
- During the first split, the storage target had the new source file but the independent generated overlay test still linked only `DemoLibrary.cpp`; its hand-built compiler source list omitted `DemoLibraryCache.cpp`. That omission has now been fixed in `test_overlay.py`. The next CI run must confirm the link and the new persistence cases; no successful post-split run has been observed yet.

Bookmarks and collections remain separate production modules. Their persistence behavior now has independent regression coverage.

## Stage 5 — Remaining maintenance (initial pass)

- Removed cache-only includes from `DemoLibrary.cpp` after extracting cache serialization, and removed unused includes from the cache and bookmark implementations.
- Added `tests/cinematic/README.md` documenting the focused storage target, the headless overlay harness, and the boundaries of parser/runtime coverage.
- CI trigger/path coverage now includes this cleanup branch and the relevant Demo Library and helper-test files. Full Windows builds are scoped to build-configuration changes and the final verification trigger to avoid a full build for every source commit.
- A broader review of unrelated upstream HLAE modules has intentionally not been attempted.

## Stage 6 — Final verification and handoff

Not started. The branch must not be handed to the user for testing until the remaining refactoring and Linux/Windows verification are complete.

## Validation record

- Baseline camera regression run #263 on base commit `58f5ed41`: both jobs passed (Ubuntu); this is not a full Windows application build.
- Cleanup run #270 on `f3b882dbe36a4c04f51b956eb09e4b29aac26842`: both Ubuntu jobs passed, including the new storage suite and the extracted Demo Library UI harness. This was before the cache serialization split.
- Run #279 on `c3a6e356f2ab1e51998853b79d6eb6cec9896011`: the overlay interaction executable failed to link after the cache split. The failing path was the generated overlay harness: its explicit compiler source list had not been updated to include `DemoLibraryCache.cpp`. The source is now included in that list.
- The cache API has since been renamed to the explicit `DemoLibrary::CacheStorage` namespace, and calls in `DemoLibrary.cpp` are fully qualified. The cache-object symbol-inspection step remains temporarily enabled with a corrected demangled-name matcher.
- GitHub Actions camera regression runs through #309 are currently queued, not completed. No post-split Linux run has confirmed the cache module, expanded storage suite, or latest headless UI harness.
- Windows Staging run #177 is now in progress but checks out commit `a03ed75a`, before the latest test harness and storage-test additions. It can validate the production cache module build, but not the final branch head. A final Windows build and storage test run on the final commit remain required.
- The focused overlay source-extraction helper tests passed locally with Python. This is not a substitute for the full overlay executable or production build.
- The Windows Staging build and focused storage tests have been added to the cleanup branch workflow; no successful final Windows result has yet been recorded.


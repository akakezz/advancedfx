# Code cleanup plan

## Baseline

- Repository: `akakezz/advancedfx`
- Working branch: `feature/code-cleanup`
- Base branch: `feature/cinematic-campath`
- Base commit: `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7`
- Scope: maintainability and regression safety for the cinematic camera, Demo Library, bookmarks, collections, and their tests.

This branch is intentionally isolated from the feature branch. The first user-facing test handoff should happen only after the stages below have been implemented and verified to the extent available in CI and build environments.

## Non-negotiable compatibility rules

1. Do not invalidate or silently rewrite existing `.didx` cache files.
2. Preserve TF2 per-demo bookmark JSON and folder-wide `_events.txt` data, including non-bookmark records and records belonging to other demos.
3. Preserve `collections.dat` data and keep collection storage separate from indexed demo caches.
4. Keep source folder identity and demo paths meaningful; do not flatten TF2 and TF2C libraries together.
5. Do not change camera interpolation, collision, attachment, or timeline algorithms as part of cosmetic refactoring.
6. Keep production behavior and user-facing preferences intact. Any intentional behavior change needs its own explanation and regression coverage.
7. Keep existing useful tests until an equivalent or stronger replacement is running.

## Stages and acceptance gates

### Stage 1 — Testing foundation

- Add isolated tests for collection persistence, collection operations, reference identity, duplicate handling, missing/changed source detection, and relinking.
- Add isolated tests for native bookmark loading, saving, non-bookmark preservation, multi-demo master-list preservation, conflict detection, and recovery behavior where practical.
- Add cache round-trip/corruption tests for Demo Library persistence and persisted index options.
- Make the relevant test workflow run on this branch and trigger for the shared Demo Library sources.
- Acceptance: the new tests run in CI; failure output identifies the failing invariant rather than only reporting a generic compile failure.

### Stage 2 — Overlay test architecture

- Move source-region validation and C++ brace scanning into a small reusable Python module.
- Make brace scanning ignore string/character literals, raw strings, and comments; test the helper independently.
- Inline the extracted Demo Library implementation before ImGui instrumentation and include every production translation unit in the harness's explicit compiler source list.
- Keep the existing camera, Sequencer, interaction, and input assertions.
- Make test stubs explicit; document that parser/network reconstruction is not covered by the overlay harness.
- Deliberate boundary: the current test still assembles a generated C++ translation unit from validated production regions. Replacing that mechanism entirely is deferred until equivalent production seams and coverage can be introduced without losing the current interaction tests.
- Acceptance: helper unit tests pass, the overlay harness compiles, and existing UI interaction coverage remains intact.

### Stage 3 — CameraOverlay decomposition

- Extract the cohesive Demo Library UI block (index/search, bookmarks, and collections/curation) from `CameraOverlay.cpp` into `CameraOverlayDemoLibrary.inl`.
- Include it at the original location in the same translation unit to preserve private state, static helper visibility, and behavior.
- Keep the extracted block registered in the project and expand it in the headless test before widget instrumentation.
- Deliberate boundary: this stage is a physical source decomposition, not a new independently compiled UI module. A separate `.cpp` would require a larger explicit state/context interface across many existing private overlay functions; that higher-risk redesign is not required for this cleanup.
- Acceptance: the overlay source is materially smaller, the implementation remains in the same TU, and no user-facing behavior or persisted preferences change.

### Stage 4 — Demo data layer cleanup

- Separate `.didx` cache serialization into `DemoLibraryCache.h/.cpp`, leaving folder scanning, indexing orchestration, and search in `DemoLibrary.cpp`.
- Keep the cache version at 26 and retain a compile-time assertion tying it to the existing category-layout version.
- Preserve the already separate native bookmark and collection modules; add direct persistence, conflict, recovery, relinking, and corruption tests.
- Keep timeline native parsing, semantic analysis, and network entity reconstruction separated.
- Acceptance: storage regressions pass and existing cache/bookmark/collection data remains compatible.

### Stage 5 — Remaining maintenance

- Remove only clearly unused includes/dependencies from the touched modules.
- Document test targets, commands, and coverage boundaries in `tests/cinematic/README.md`.
- Keep relevant workflow branch/path triggers aligned with the touched sources while avoiding a full Windows build for every source-only commit.
- Avoid broad changes to unrelated upstream HLAE subsystems.
- Acceptance: every remaining cleanup is scoped, documented, and testable.

### Stage 6 — Final verification and handoff

- Run all relevant Linux regression workflows.
- Run the Windows test project and full Staging build where CI permits.
- Review branch diff for unintended format, settings, or behavior changes.
- Record which checks ran and what still requires local TF2/TF2C runtime testing.
- Acceptance: handoff notes contain exact commit, tested workflows, and unverified limitations.

## Change discipline

- Keep commits focused on one stage or one independently reviewable concern.
- Avoid combining formatting-only changes with functional edits.
- After each structural move, compare the moved implementation with its original behavior and run the narrowest relevant regression tests.
- Keep this plan and the cleanup log updated as work progresses.


## Extended cleanup continuation (after initial handoff)

The initial six-stage cleanup and the user's local zero-regression runtime check are complete. The branch remains isolated and must not be merged until this continuation is complete.

### Continuation A — Independently compiled CameraOverlay Demo Library module

- [x] Replace the same-translation-unit Demo Library include with the independently compiled `CameraOverlayDemoLibrary.cpp` and narrow internal API/context headers.
- [x] Keep Demo Library, bookmark, collection, and search UI state private to that module. Shared overlay/Sequencer dependencies are passed through `DemoLibraryOverlayContext`; only the required entry points and autocomplete helpers cross the boundary.
- [x] Move the UI implementation without changing ImGui identifiers, preference keys/defaults, bookmark behavior, collection behavior, search semantics, or worker cancellation/lifetime.
- [x] Compile the production module as a separate object in the headless interaction harness. The superseded `.inl` has been removed.

### Continuation B — Overlay regression test modernization

- **B1: compile the Demo Library UI module as a separate test translation unit.** [x] The harness compiles an instrumented copy of the production module as a separate object and links it with the CameraOverlay fixture. The 48,923 existing interaction checks are preserved.
- **B2.1: extract the Sequencer state/indexing boundary.** [x] `CameraOverlaySequencer.cpp/.h` now own the timeline singleton, indexing lifecycle, cache integration, demo identity matching, event filtering, and lead-in calculation. `CameraOverlay.cpp` uses the module API; the test fixture accesses state through `GetSequencerTimeline()` and passes the same explicit overlay context to automatic indexing. Camera regression run #346 passed both Ubuntu jobs on commit `9bfb6efa`, including all 48,923 headless overlay checks.
- **B2.2: extract the world-label layout helper.** [~] Moved the CPU-only world-position slot allocator into `CampathLabelLayout.cpp/.h`; the Campath drawer and headless overlay fixture now link the same production helper. Added focused tests for placement, neighbor cells, invalid inputs, reset, and exhaustion. Linux and Windows CI verification is pending.
- **B2.3: isolate command and engine adapters.** [~] First seam: moved pure client/demo clock conversions into `shared/DemoPlaybackClock.cpp/.h`. The Source-facing wrappers in `MirvCommands.cpp` still obtain demo/global interfaces and preserve their existing availability checks. A focused unit target tests the actual helper, and the headless overlay links it for wrapper-level coverage. Linux run #385 passed all three focused CTests and all 48,923 headless overlay checks; Windows Staging/MSVC verification is pending. Further seek/preview and player-repair adapters remain to be audited.
- **B2.4: isolate render-cache ownership and reassess legacy blocks.** [ ] Give the ImGui render cache manager an explicit queue/device boundary and compile it as a separate test object. Reassess the remaining `main.cpp` marker-update and NeoSequencer instrumentation blocks; retain extraction only where a safe production seam is not worthwhile.
- Preserve all existing camera, Sequencer, input, and UI interaction assertions; add equivalent tests before removing any generated source region.
- Keep parser/network reconstruction limitations explicit rather than hiding them behind permissive stubs.
- Acceptance: each extracted helper is compiled from its real production source, existing coverage is preserved, and remaining source extraction is reduced only when the alternative seam is safe and useful.

### Continuation C — Demo Library implementation organization

- **Search/pagination implementation split.** [~] Moved `Library::Search`, `Library::SearchNext`, and their filter fingerprint into `DemoLibrarySearch.cpp`; shared private string/weapon helpers live in `DemoLibraryInternal.h`. `Library` remains the single owner of search-session and cache state. Cache-backed filter and pagination tests are in place.
- **Catalog/diagnostics implementation split.** [~] Moved `EventCatalog`, `AutocompleteCatalog`, and `NetworkDiagnostics` into `DemoLibraryCatalog.cpp`. Generation counters, cached values, and invalidation remain on `Library`; tests now exercise scoped catalogs, suggestion exclusions, and diagnostics from cache headers.
- **Settings/manifest persistence split.** [~] Moved initialization, roots manifest, per-file index selection, indexing options and their getters/setters into `DemoLibrarySettings.cpp`. The `Library` instance still owns the persisted values and synchronization; formats and migration logic were moved unchanged. Restart/compatibility coverage already exists; Linux and Windows verification pending.
- **Remaining DemoLibrary core.** Keep folder discovery, cache maintenance, indexing worker/cancellation/progress and entry-state mutation together. They share the same state and lock; splitting them further without a narrower testable interface would scatter the ownership rather than improve it.
- **Settings/manifest persistence split.** [~] Moved initialization, roots manifest, per-file index selection, indexing options and their getters/setters into `DemoLibrarySettings.cpp`. The same `Library` mutex and persisted formats remain in use; storage tests already cover restart and option compatibility. Source/test linkage and CI verification pending.
- Audit `DemoLibrary.cpp` responsibilities after the cache split.
- Extract persistence/manifests, indexing orchestration, and search/catalog responsibilities only where dependencies and ownership become clearer.
- Preserve cache version 26 and all source-root, indexing-option, and search-scope behavior.
- Acceptance: focused tests cover each extracted seam; no format or behavioral changes are introduced without explicit need.

### Continuation D — Parser-backed regression coverage

- **D1: generated network-state fixture.** [~] Added `demo_entity_state_parser_tests`, which builds a minimal valid Source demo with the pinned production `tfdemo::DemoParser`, real send tables, instance baseline, userinfo and PacketEntities messages. It calls the actual HLAE `EnrichEntityState` / `EntityStateCollector` and asserts player-state plus shield-charge condition reconstruction. Linux run #392 passed 4/4 focused CTests and all 48,923 headless overlay checks; Windows Staging/MSVC verification remains pending.
- Add further parser-backed cases for projectile deflections, Medic charge drops, airborne transitions and native/reconstructed reconciliation. Do not claim these are covered by the first fixture.
- Prefer small, deterministic fixtures covering packet/entity reconstruction and representative TF2 events.
- Include airshots/self-damage distinction, projectile deflections, Medic Über drops, headshots/backstabs, shield/stomp actions, and native/reconstructed event deduplication where fixture data permits.
- Acceptance: tests invoke production parser/reconstruction code and fail on incorrect event interpretation; fixture provenance and untested cases are documented.

### Continuation E — Final maintainability audit and verification

- Review ownership, worker cancellation, error paths, include dependencies, duplicated helpers, and public/internal API boundaries across touched modules.
- Avoid unrelated repository-wide cleanup.
- Run Linux regression workflows, Windows focused tests, full Windows Staging build, and final diff audit.
- Acceptance: all changes documented, all automated gates green, then user performs a final local runtime pass. Merge only after that pass.


### Continuation B2 — remaining CameraOverlay and cinematic test seams

The source-region inventory and safe extraction order are recorded in `OVERLAY_TEST_ARCHITECTURE.md`. First priority is the remaining Sequencer indexing/seek/marker boundary in `CameraOverlay.cpp`, followed by pure camera math/layout helpers, command adapters, and render-cache ownership. Keep legacy extraction only where a testable production seam would otherwise require unrelated engine-wide changes.

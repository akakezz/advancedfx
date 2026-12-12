# Code cleanup plan

## Baseline

- Repository: `akakezz/advancedfx`
- Working branch: `feature/code-cleanup`
- Base branch: `feature/cinematic-campath`
- Base commit: `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7`
- Scope: maintainability and regression safety for this fork's own cinematic-camera, Sequencer, Scene Cache, TF2 recording/capture and Demo Library features, plus the narrow inherited-code interfaces those features require. This is not a general HLAE cleanup.

This branch is intentionally isolated from the feature branch. The first user-facing test handoff should happen only after the stages below have been implemented and verified to the extent available in CI and build environments.

## Independent fork direction and cleanup boundary

The intended long-term direction is an independently maintained derivative based on a fixed HLAE foundation. Routine upstream synchronization is not a project requirement. Upstream HLAE may still be used as a historical/technical reference, but new upstream changes are not automatically adopted.

Accordingly:

- Prioritize code introduced or substantially extended by this fork: cinematic camera/Sequencer/project work, Scene Cache, Demo Library/bookmarks/collections, and fork-specific TF2 recording/capture/render behavior.
- Touch inherited HLAE code only where a narrow integration boundary is needed by one of those features.
- Do not refactor unrelated HLAE systems, third-party libraries, other game hooks or generic recording infrastructure solely because they are large.
- Prefer a cohesive owner and explicit interface over splitting code by file size or panel name.
- Preserve upstream attribution, credits, dependency licenses and provenance. Independent maintenance does not imply original authorship.

A possible 1.0 release is a long-term motivation, not an assertion that this cleanup branch is release-ready. The initial fork-wide reconnaissance and later release checklist are recorded in [FORK_FEATURE_ARCHITECTURE_AUDIT.md](FORK_FEATURE_ARCHITECTURE_AUDIT.md).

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
- **B2.2: extract pure camera math/layout helpers.** [x] The world-position label slot allocator now lives in `CampathLabelLayout.cpp/.h`; CampathDrawer and the headless fixture compile and use the same production implementation. Its focused tests cover placement, adjacent cells, invalid inputs, reset, and exhaustion. Linux run #393 and Windows run #210 passed the focused target; Windows also passed the full Staging build.
- **B2.3: isolate command and engine adapters.** [x] `shared/DemoPlaybackClock.cpp/.h` owns pure playback-clock calculations, and `shared/DemoSeekState.cpp/.h` owns campath seek progression (pending/completed/cancelled/timed-out). Source-facing wrappers retain engine-interface acquisition, native callback detours, collision reset, tick-marker lifecycle and console command execution. The native seek observer and PlayerRepair engine integration remain at the Source boundary because they depend on callback ABI, engine state and shared repair ownership; no further extraction is justified without a narrower contract. The new helper has a focused CTest and is also compiled through the headless overlay harness. Linux camera regression run #404 and Windows Release run #219 passed on commit `5d235aa12e4bea84cce2a60841ac322553b064a8`; Windows included the full Staging build and focused tests.
- **B2.4: render-cache ownership and remaining harness seams.** [x] Audited `CImGuiRenderCacheManager` in `Gui.cpp`. The production implementation remains in the GUI/device translation unit because it directly owns D3D9 device buffers, font texture use, presentation sizing and render-thread lifecycle. The headless harness already compiles the actual manager region against a fake D3D9 device and tests producer/consumer separation, owned CPU snapshots, queue replacement, render-state restoration, target validation, device failures/reset and concurrent access. No safer independent production interface was identified. The `main.cpp` marker update remains a bounded engine-frame integration region; NeoSequencer instrumentation remains test-only vendor instrumentation. Retaining these boundaries is intentional, not unfinished extraction.
- Preserve all existing camera, Sequencer, input, and UI interaction assertions; add equivalent tests before removing any generated source region.
- Keep parser/network reconstruction limitations explicit rather than hiding them behind permissive stubs.
- Acceptance: each extracted helper is compiled from its real production source, existing coverage is preserved, and remaining source extraction is reduced only when the alternative seam is safe and useful.

### Continuation C — Demo Library implementation organization

- **Search/pagination implementation split.** [x] `Library::Search`, `Library::SearchNext`, and the filter fingerprint live in `DemoLibrarySearch.cpp`; shared private normalization/weapon helpers live in `DemoLibraryInternal.h`. The original `Library` still owns search-session/cache state. Cache-backed filtering and pagination tests pass.
- **Catalog/diagnostics implementation split.** [x] `EventCatalog`, `AutocompleteCatalog`, and `NetworkDiagnostics` live in `DemoLibraryCatalog.cpp`. Generation counters, per-root caches, invalidation and synchronization remain on `Library`; root-scoped catalog, suggestion and diagnostics tests pass.
- **Settings/manifest persistence split.** [x] Initialization, roots manifest, per-file index selection, indexing options, and their getters/setters live in `DemoLibrarySettings.cpp`. Binary formats and migration logic were moved unchanged; restart and compatibility tests pass.
- Linux run #393 and Windows run #210 both passed the Demo Library storage target. Windows run #210 also passed the full Staging build.
- **Remaining DemoLibrary core.** Keep folder discovery, cache maintenance, indexing worker/cancellation/progress and entry-state mutation together. They share one owner, mutex and lifecycle; a further split without a narrower independent interface would scatter ownership rather than improve it.
- Preserve cache version 26 and all source-root, indexing-option and search-scope behavior. No further core split is planned unless a concrete testability or ownership seam appears.

### Continuation D — Parser-backed regression coverage

- **D1: generated parser-backed TF2 EntityState fixtures.** [x] The dedicated `demo_entity_state_parser_tests` target links the pinned production `tfdemo::DemoParser` and HLAE's real `EnrichEntityState` / `EntityStateCollector`. It generates valid Source demos covering player-state and shield-charge condition reconstruction, networked projectile deflection, and a CTFPlayer owning a full-charge standard Medigun followed by Medic death. Each case asserts the derived event name plus relevant ticks, categories, identity, item/charge data, aliases and evidence. Linux run #399 and Windows run #216 passed all four focused CTests on commit `4a452fb3dc92e48c88146e9e949305b8ee752d10`; Windows also passed the full Staging build.
- **D2: native moment interpretation and reconciliation.** [x] The parser fixture emits native `player_hurt`, `player_death`, `object_deflected`, and `medic_death` game events alongside real PacketEntities state. It checks grounded → airborne → landed snapshots, distinct-enemy rocket direct hits versus self-damage, headshot/backstab/shield-charge/Boots-stomp filters, and that Cleaver damage is not promoted to a special kill. Full `DemoTimeline::Read` checks that native projectile-deflection and Medic-death events absorb corroborating network reconstructions without duplicate visible rows. Airshot promotion happens after the network snapshot is available; geometry-derived direct hits require a known, distinct attacker. Linux camera run #410 passed on `79adc87`; Windows Release run #224 passed the full Win32+x64 Staging build and focused tests on `3f17e1f`. The source diff from `3f17e1f` to `79adc87` is documentation-only.
- Linux camera regression run #406 passed on `9173af7`, including the expanded parser-backed CTest and headless overlay job. Windows Build Release run #221 is still executing the full Staging build; its focused MSVC tests are queued after that. The fixture uses generated Source demos and the pinned parser; no external `.dem` is required. Re-run both platform gates on the current cleanup commit after the final audit edits.
- Prefer small synthetic Source demos with explicit send tables, baselines, userinfo and PacketEntities updates; keep the storage test's throwing parser stubs separate.
- Acceptance: tests invoke the production parser/reconstruction code, assert meaningful fields/ticks/categories/evidence, and document fixture provenance and remaining untested interpretations.

### Continuation F — Fork-wide feature architecture review (initial reconnaissance recorded)

The first-pass inventory and candidate queue live in [FORK_FEATURE_ARCHITECTURE_AUDIT.md](FORK_FEATURE_ARCHITECTURE_AUDIT.md). This is a planning/audit workstream, not blanket approval to split every listed file.

The Scene Cache review is complete and recorded below. After D and E are verified, continue the remaining fork-owned reviews beyond the Demo Library:

- **F1 — Scene Cache:** [x] Audited model/pose/frame ownership, capture-to-preview lifecycle, device/thread boundaries, invalidation and existing tests. Keep `shared/SceneCache.h` as one CPU-owned history/cache module: it owns copied immutable model/pose snapshots, bounded retention, time sampling/interpolation and drawing geometry, without Source or D3D resources. Keep `Mirv_Tf2_CaptureScenePose` / `Mirv_Tf2_DrawScenePose` in `MirvCalcs.cpp` as Source capture/submission adapters; keep cache synchronization, focus/device epochs, immutable-frame publication and camera preview integration in `CameraOverlay.cpp`; device/focus notifications remain in `Gui.cpp` / `main.cpp`. No useful narrower production seam was found, so no extraction was made.
- **F2 — Cinematic project persistence:** [x] Audited the production owner and regression harness. Keep `CinematicProject.inl` included in `MirvCam.cpp` for now: it serializes the anonymous-namespace camera state (`NamedCameraRig`, paths, clips, modifiers and selected sequence state) under `g_CameraMutex`, coordinates tick markers, `TimelineTimebase`, recovery and live preview reset, and also contains `MirvCam_Bake`, which uses the live camera/sequence evaluator and Scene Cache samples. Moving only the file or exposing those globals through a broad context would not create an independent persistence module. A future split should begin with a value-owned `CameraProjectState` plus narrow adapters for custom aim codecs, marker state, recovery and preview reset; keep baking in the camera runtime. The current inl is already exercised directly by `test_camera_project.py`, which validates round-trip, legacy v9/v10 reads, transactional rejection and baking. No file-format or production-code changes were justified.
- **F3 — Camera evaluation and engine adapters:** [x] Audited attachment sampling, follow/orbit/framing, collision, clip-modifier safety, preview timing and seek behavior. Keep the shared attached-camera controller and trace-backed collision geometry in `MirvCalcs.cpp`; it consumes Source entities, `EngineTraceClient003`, per-camera state and `Afx::Math`, and is already exercised with a fake obstruction plane. `MirvCam.cpp` owns saved-rig state/checkpoints and clip/sequence integration; `RenderView.cpp` owns the ordered view-override pipeline and its final collision stage; `MirvCommands.cpp` owns the native seek observer and campath preview input/lifecycle, while `DemoSeekState` remains the pure extracted seek state. No smaller production extraction has a narrower contract than these existing seams. Added the existing attachment-sampling/controller regressions to the Linux camera workflow; Windows validation remains the full Staging build.
- **F4 — Recording/capture integration:** [x] Audited resolution planning/window ownership, GPU capture, reference-counted CPU handoff, device-reset teardown, FFmpeg output, TF2 render passes and native POV observer scopes. Keep `shared/RenderResolution.h` as the pure planner; keep the Win32/engine resolution controller in `RecordingResolution.inl`, the D3D9Ex/D3D11 drawing-thread backend in `GpuScreenCapture.cpp`, and the ABI/render-thread pass and POV hooks at their Source boundaries. `AfxStreams.cpp` retains stream/worker scheduling and output ownership. No production split is justified. Added the existing GPU, sampler, output, pass and frame-stage regressions to the Linux camera workflow; hardware capture and live TF2/TF2C runtime still require local validation.
- **F5 — Game-specific compatibility:** [x] Audited TF2/TF2 Classified detection, SDK interface gates, POV/render/flex/bone hooks, per-architecture signatures, timescale fingerprints and CI coverage. Recorded the exact per-feature matrix and the distinction between interface eligibility, compilation and live compatibility in FORK_FEATURE_ARCHITECTURE_AUDIT.md and tests/cinematic/README.md. mirv_timescale remains fail-closed to its three exact TF2 engine.dll fingerprints; TF2C and unsupported builds are not implied. Windows Staging compiles Win32 and x64; automated render fixtures remain mocks and do not certify either game's live runtime. No production change was justified.

For every candidate, document the current owner, dependencies, lifecycle/thread constraints, tests, proposed boundary and reason to split or keep together before making structural changes. Add focused regression coverage for any extracted production code. The TF2 POV visibility research document remains a separate feature/research proposal, not a cleanup task.

### Release preparation remains a later, separate gate

Before a public 1.0, separately record the exact HLAE foundation and dependency revisions, check attribution/licenses, define only tested game/build support, verify clean installation and upgrade behavior for persisted user data, document known limitations, and validate release packaging/build inputs. These are not claimed complete by the code-cleanup work.
### Continuation E — Final maintainability audit and verification

- [x] Completed the final diff/ownership/error-path audit, including worker cancellation, synchronization, include dependencies, duplicated helpers and public/internal API boundaries across the production changes actually made. The compare from base `58f5ed41` to the final tested source/workflow candidate `8ca0d8dc` contains 46 expected files (11,004 additions / 6,484 deletions) covering the planned Demo Library, Sequencer, camera helper, parser test, documentation and workflow work; no unrelated subsystem files were changed.
- [x] Demo Library worker ownership reviewed: the Library destructor cancels and waits for its index task; the overlay search future is destroyed before the static Library it captures; Sequencer indexing captures the file and shared cancellation/progress tokens by value and requests cancellation during state destruction.
- [x] Removed the empty `Internal::Lower` alias block from `DemoLibrary.cpp` and made the one remaining helper use explicit as `Internal::Lower(...)`; `DemoLibraryInternal.h` remains included because it declares that helper. Removed the unused `<thread>` include from `CameraOverlayDemoLibrary.cpp` and unused `<climits>` include from `CameraOverlaySequencer.cpp`. Added comments documenting async lifetime and owner-thread contracts; no scheduling or locking behavior changed.
- [x] F1 Scene Cache ownership/lifecycle review completed; the domain/cache and Source/render adapters remain together at the current boundaries by design.
- Avoid unrelated repository-wide cleanup.
- [x] Final expanded Linux camera regression workflow run #431 (`48966168531`) passed both jobs on test-fixture commit `7b7923b1`. The project job passed project persistence/transitions, attachment/collision sampling, recording, GPU capture and TF2 render-adapter checks. The overlay job passed all 30 registered Unix CTests (100%, 108.70 seconds), the overlay source-extraction tests, the pinned Dear ImGui fetch, and the headless Sequencer/Bezier interaction harness. This includes the previously dormant `scene_pose_native` fixture after correcting its sequence-preview upper bound and explicitly testing overlapping transition composition.
- [x] Windows Release run #233 passed the full Win32+x64 Staging build and all portable native C++ CTests. The changes after the tested production snapshot `8ca0d8dc` are limited to workflow, test-fixture and documentation files; no production translation unit changed in that final verification pass. Unix-only Python fixtures remain covered by the Linux workflow and their platform boundary is documented in `tests/cinematic/README.md`.
- [x] Final compare from base `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7` to the final cleanup branch contains 50 expected files (11,491 additions / 6,512 deletions), covering the planned module extraction, regression tests, CI wiring and documentation. No unrelated subsystem files were changed.
- [x] User runtime verification completed on 2026-12-12: the tested TF2/TF2C demo and Demo Library workflows, native bookmark synchronization, real scene capture/preview, GPU/device behavior and window-resolution checks behaved as expected in the user's environment. **Accepted compatibility limitation:** older `.hlae` sequences no longer work on this cleanup branch. No compatibility repair was attempted; the existing `feature/cinematic-campath` branch remains the user's fallback for those sequences.
- Acceptance: automated gates are green and the user runtime pass is recorded with the legacy `.hlae` sequence limitation explicitly accepted. Keep this branch unmerged and do not create or merge a pull request without the user's explicit approval.


### Remaining overlay test seams

The Sequencer state/indexing module, Campath world-label layout helper, Demo Playback Clock, and pure campath seek-state helper are separate production translation units; the Demo Library UI module is independently compiled. The render-cache audit concluded that `CImGuiRenderCacheManager` should remain in `Gui.cpp`, with its real implementation region tested through the fake-D3D overlay harness. The native seek observer, player-repair engine integration, main.cpp marker update and third-party NeoSequencer instrumentation remain bounded Source/test integration seams. Do not expose unrelated private engine state merely to eliminate those test extractions.

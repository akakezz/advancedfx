# Fork-feature architecture audit

**Audit baseline:** `feature/code-cleanup` at `4d55e7109fad3b02937032da13978618da21fa87` (source-tree inventory; documentation commits may follow).

This is an initial reconnaissance pass, not a complete function-by-function review. It identifies the fork-owned feature areas that deserve further architectural inspection and records what is already tested. No production-code changes are implied by this document.

## Project direction and scope

The fork is intended to develop independently from the HLAE revision on which it was based. Routine upstream synchronization is not a maintenance requirement. HLAE remains a source of historical context and technical reference, but upstream changes do not automatically become this fork's changes.

The cleanup target is therefore **the features introduced or substantially extended by this fork**, plus the narrow inherited-code interfaces those features need. It is not a general cleanup of HLAE.

Independence does not change attribution or licensing obligations. Preserve upstream notices, credits, dependency licenses and source provenance, especially before any public release.

## Feature inventory

| Feature area | Main implementation locations | Existing tests / evidence | Initial assessment |
|---|---|---|---|
| Cinematic Camera overlay and Sequencer | `AfxHookSource/CameraOverlay.cpp`, `CameraOverlayDemoLibrary.cpp`, `CameraOverlaySequencer.cpp`, `CinematicProject.inl`, related UI/render hooks | Headless overlay interactions; camera interaction and project-transition tests; Sequencer tests | Demo Library UI and Sequencer indexing already have separate production modules. The remaining overlay is still a large, stateful integration point. Audit cohesive camera-editor, project-persistence and preview boundaries; do not split panels merely to reduce file size. |
| Camera paths, camera rigs and motion | `shared/CamPath.cpp/.h`, `shared/MirvCampath.cpp`, `AfxHookSource/MirvCam.cpp`, `MirvCalcs.cpp`, `RenderView.cpp`, `CampathDrawer.cpp` | `camera_core`, `campath_visualization`, `camera_interactions`, attachment-sampling and dense-path-drawer tests | `CamPath` is already a standalone domain module and is compiled by focused tests. Its interpolation, tangent/hold editing, modifiers, arc sampling and distance timing are related responsibilities; keep them together unless a real ownership boundary is demonstrated. The engine-facing rig, attachment, collision and preview adapters are stronger candidates for narrow seams. |
| Scene Cache | `shared/SceneCache.h`, with capture/evaluation/render integration in camera and Source-hook code | `scene_cache_core`, `scene_pose_native`, `scene_capture_stage`, plus related camera/render tests | The data model and operations currently live in an approximately 859-line header. There is already direct test coverage. Review whether model/pose/frame data, temporal lookup/interpolation, capture ownership and rendering responsibilities have a useful boundary. Do not assume a header-to-CPP move alone is an architectural improvement. |
| Recording, GPU capture and TF2 passes | `AfxHookSource/GpuScreenCapture.cpp`, `RecordingResolution.inl`, `Tf2RenderPass.inl`, `Tf2PovSpectate.inl`, selected integrations in `AfxStreams.cpp`, `RenderView.cpp` and `main.cpp`; shared recording/profile/sampler code | GPU-device, recording-fast-path, output, resolution, profile-persistence, matte/holdout, recorder-sound and sampler tests | This is a cross-layer feature: engine/render hooks, D3D device/resource lifetime, pass scheduling, capture buffers and output. Audit the fork-specific additions and their ownership/thread contracts. Do not refactor the whole inherited stream pipeline. Live Windows capture behavior still needs real runtime validation. |
| TF2 / TF2C-specific camera and playback behavior | TF2 movement interpolation, POV/deathcam behavior, attachment sampling, collision and supported-build tables in the Source-hook/shared code | TF2 attachment-sampling, native-render, recorder-sound, cinematic-timescale/build tests; parser-backed Demo Library fixtures | Keep game-specific ABI/layout discovery and runtime hooks at explicit adapters. Record exactly which game builds/architectures have been verified. TF2C behavior must not be inferred from TF2-only tests. |
| Demo Library, bookmarks and collections | `shared/DemoLibrary*.cpp/.h`, `DemoTimeline*.cpp/.h`, `DemoEntityState.cpp`, `DemoBookmarks.cpp`, `DemoCollections.cpp`, and the separate overlay module | Dedicated persistence/search tests and parser-backed EntityState tests | Search/catalog/settings and UI ownership have already been separated. Remaining parser-backed cases are listed below; avoid another core split without a concrete lifecycle or test seam. |

## Structural observations

The following sizes are useful navigation aids, not a ranking of what must be refactored:

- `CameraOverlay.cpp` is about 477 KB. The Demo Library and Sequencer indexing have already been moved out, but the remaining camera editor still combines substantial UI state and engine-facing operations.
- `shared/CamPath.cpp` is about 181 KB / 5,227 lines, with an approximately 26 KB / 882-line header. It is already a coherent shared module with direct test consumers; size alone is not a reason to fragment it.
- `shared/SceneCache.h` is about 31 KB / 859 lines and is directly exercised by `scene_cache_core`. Its internal ownership and capture/render boundary deserve review before changing its file layout.
- `CinematicProject.inl` is about 26 KB / 698 lines. It contains versioned project serialization/recovery as well as sequence/path-related operations. Project persistence is a promising audit candidate, but its dependency on overlay-owned state needs to be mapped before extracting it.
- `MirvCommands.cpp` (about 248 KB) and `MirvCalcs.cpp` (about 357 KB) contain a mixture of inherited HLAE behavior and fork-specific extensions. Only the fork-owned commands/calculations and their narrow adapters belong in this cleanup.
- `AfxStreams.cpp` is about 325 KB / 10,718 lines, but much of it is the existing shared recording pipeline. It is specifically **not** a target for wholesale refactoring. Touch only a demonstrated interface required by the fork's capture additions.
- `Gui.cpp` contains the ImGui render-cache manager near its beginning. The B2.4 audit is complete: retain it in the GUI/device translation unit because it owns D3D9 resources and render-thread operations, uses GUI/presentation state, and its actual source region is already exercised by a fake-D3D headless test.

## Current cleanup work that remains

The existing cleanup continuation still has concrete unfinished work:

1. **B2.3 — command/engine adapters:** the pure playback-clock and campath seek-state helpers are now separate production modules, verified by Linux run #404 and Windows run #219 on `5d235aa`; native seek callback detours and Source-facing PlayerRepair integration remain engine-owned in `MirvCommands.cpp`.
2. **B2.4 — render-cache and remaining harness seams:** audit complete with no production split. The render-cache manager remains in `Gui.cpp` because D3D9/font/presentation ownership is inseparable there and already has fake-D3D regression coverage. The `main.cpp` marker block and test-only NeoSequencer instrumentation remain bounded integration seams.
3. **D — parser-backed event coverage:** D1 covers the shield-charge condition, projectile deflection and Medic charge-drop network paths. D2 implementation now adds real native game-event messages for airborne/landing airshot distinction, headshots/backstabs, shield/stomp and deflection/Medic reconciliation; Linux and Windows verification is pending. Broader live-demo/game-build coverage remains a runtime task.
4. **E — final audit and verification:** review ownership, worker cancellation, error handling, synchronization, include/API boundaries and persistence compatibility across the production changes actually made. Run the full relevant Linux and Windows checks, review the complete diff, then complete the user's TF2/TF2C runtime pass before merging.

The latest recorded Linux run #399 and Windows run #216 passed the four focused CTests on code commit `4a452fb3dc92e48c88146e9e949305b8ee752d10`; Windows also passed the full Staging build. The source-inventory baseline above is later than that tested production commit. The audit and subsequent commits on this branch are documentation-only, with no intervening production-code changes. These focused checks are not equivalent to every test in `tests/cinematic` or a live in-game test.

## Follow-on architecture reviews

These are candidates to inspect after the current B2/D work, not pre-approved extraction tasks:

### F1 — Scene Cache ownership and lifecycle

Map the lifetime of captured models, poses, frames and associated resources from capture through cache lookup, preview, reset and shutdown. Identify which state is CPU-owned, render-thread-owned or device-dependent. Confirm cancellation/invalidation and bounded-memory behavior. Then decide whether any data/algorithm/adapter boundary warrants a separate translation unit. Keep the existing direct Scene Cache tests and add focused lifecycle tests where a gap is demonstrated.

### F2 — Cinematic project persistence

Map `CinematicProject.inl` dependencies on overlay globals, path collections, camera rigs, clip state, command markers, recovery and export. Consider a persistence module only if it can receive an explicit project-state object and keep file-format/version handling out of UI code. Preserve existing project versions, recovery behavior and round-trip compatibility; do not change the format as a side effect of extraction.

### F3 — Camera evaluation and engine adapters

Review the fork-specific pieces in `MirvCalcs.cpp`, `MirvCam.cpp`, `RenderView.cpp` and `MirvCommands.cpp`: attachment sampling, follow/orbit/framing, collision, clip modifiers, preview timing and seek behavior. Separate pure calculations/state transitions from Source ABI, tracing and render callbacks where the input/output contract is narrow. The existing camera-interaction audit and tests are the starting point; do not duplicate controller logic.

### F4 — Recording and capture integration

Trace the fork-specific additions through resolution changes, preview fitting, render passes, GPU capture, image buffers and recording outputs. Confirm device-loss/reset behavior, resource lifetime, render-state restoration, capture-thread handoff and pass time alignment. Prefer small explicit interfaces and tests over decomposing the inherited stream system. Live validation on the supported Windows/TF2 environment remains essential.

### F5 — Game-specific compatibility boundary

Inventory every fork-owned build/ABI-specific hook and its supported game/architecture combinations. Centralize verified build facts where it improves clarity, and fail closed when an interface/layout is not confirmed. Treat TF2C and other Source games as separate compatibility claims until they have their own build and runtime evidence.

The experimental POV visibility continuity work in `doc/TF2_POV_VISIBILITY_RESEARCH.md` remains a separate research/feature proposal, not a cleanup requirement or a currently implemented capability.

## Explicit non-goals

- No routine upstream HLAE merge or synchronization work.
- No general cleanup of inherited HLAE subsystems merely because their files are large.
- No broad rewrite of `AfxStreams.cpp`, `MirvCommands.cpp` or `MirvCalcs.cpp`.
- No refactoring of third-party Dear ImGui/NeoSequencer code except test instrumentation strictly needed to preserve current coverage.
- No promise of compatibility with every TF2 update, TF2C build or other Source game. Publish only verified support claims.

## Release preparation (later, separate from code cleanup)

A possible 1.0 release should have its own gate after the architecture and runtime work. At minimum:

- Record the exact HLAE base revision and dependency revisions used by the fork; retain all applicable attribution and license notices.
- Define the supported game builds and architectures from actual testing.
- Test a clean installation and an upgrade over an existing user data directory; verify project, bookmark, collection, settings and cache compatibility.
- Document installation, core workflows, known limitations and recovery/troubleshooting.
- Verify reproducible release build inputs, packaging and release notes.
- Freeze feature scope for a release-candidate pass and fix release-blocking defects before tagging 1.0.

This list is a planning checklist, not a claim that any of these release gates has already passed.

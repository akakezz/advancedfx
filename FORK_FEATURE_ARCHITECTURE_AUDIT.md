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
| Scene Cache | `shared/SceneCache.h`, with capture/evaluation/render integration in camera and Source-hook code | `scene_cache_core`, `scene_pose_native`, `scene_capture_stage`, plus related camera/render tests | The data model and CPU operations remain in the approximately 859-line `SceneCache.h`; F1 review confirms this is a cohesive history/cache owner, not an engine adapter. It stores owned immutable models/poses/frames, enforces bounded memory and samples/interpolates snapshots. Source capture/submission stays in `MirvCalcs.cpp`, and focus/device/frame publication/preview stays in `CameraOverlay.cpp` with lifecycle signals from `Gui.cpp` / `main.cpp`. No production extraction was justified. |
| Recording, GPU capture and TF2 passes | `AfxHookSource/GpuScreenCapture.cpp`, `RecordingResolution.inl`, `Tf2RenderPass.inl`, `Tf2PovSpectate.inl`, selected integrations in `AfxStreams.cpp`, `RenderView.cpp` and `main.cpp`; shared recording/profile/sampler code | GPU-device, recording-fast-path, output, resolution, profile-persistence, matte/holdout, recorder-sound and sampler tests | This is a cross-layer feature: engine/render hooks, D3D device/resource lifetime, pass scheduling, capture buffers and output. Audit the fork-specific additions and their ownership/thread contracts. Do not refactor the whole inherited stream pipeline. Live Windows capture behavior still needs real runtime validation. |
| TF2 / TF2C-specific camera and playback behavior | TF2 movement interpolation, POV/deathcam behavior, attachment sampling, collision and supported-build tables in the Source-hook/shared code | TF2 attachment-sampling, native-render, recorder-sound, cinematic-timescale/build tests; parser-backed Demo Library fixtures | Keep game-specific ABI/layout discovery and runtime hooks at explicit adapters. Record exactly which game builds/architectures have been verified. TF2C behavior must not be inferred from TF2-only tests. |
| Demo Library, bookmarks and collections | `shared/DemoLibrary*.cpp/.h`, `DemoTimeline*.cpp/.h`, `DemoEntityState.cpp`, `DemoBookmarks.cpp`, `DemoCollections.cpp`, and the separate overlay module | Dedicated persistence/search tests and parser-backed EntityState tests | Search/catalog/settings and UI ownership have already been separated. Remaining parser-backed cases are listed below; avoid another core split without a concrete lifecycle or test seam. |

## Structural observations

The following sizes are useful navigation aids, not a ranking of what must be refactored:

- `CameraOverlay.cpp` is about 477 KB. The Demo Library and Sequencer indexing have already been moved out, but the remaining camera editor still combines substantial UI state and engine-facing operations.
- `shared/CamPath.cpp` is about 181 KB / 5,227 lines, with an approximately 26 KB / 882-line header. It is already a coherent shared module with direct test consumers; size alone is not a reason to fragment it.
- `shared/SceneCache.h` is about 31 KB / 859 lines and is directly exercised by `scene_cache_core`; F1 confirms it should remain a single CPU-owned history/cache module. Engine pose capture and render submission are in tested Source adapters, while immutable-frame publication and device/focus lifecycle are owned by the overlay integration.
- `CinematicProject.inl` is about 26 KB / 698 lines. It contains versioned project serialization/recovery as well as sequence/path-related operations. Project persistence is a promising audit candidate, but its dependency on overlay-owned state needs to be mapped before extracting it.
- `MirvCommands.cpp` (about 248 KB) and `MirvCalcs.cpp` (about 357 KB) contain a mixture of inherited HLAE behavior and fork-specific extensions. Only the fork-owned commands/calculations and their narrow adapters belong in this cleanup.
- `AfxStreams.cpp` is about 325 KB / 10,718 lines, but much of it is the existing shared recording pipeline. It is specifically **not** a target for wholesale refactoring. Touch only a demonstrated interface required by the fork's capture additions.
- `Gui.cpp` contains the ImGui render-cache manager near its beginning. The B2.4 audit is complete: retain it in the GUI/device translation unit because it owns D3D9 resources and render-thread operations, uses GUI/presentation state, and its actual source region is already exercised by a fake-D3D headless test.

## Current cleanup work that remains

The existing cleanup continuation still has concrete unfinished work:

1. **B2.3 — command/engine adapters:** the pure playback-clock and campath seek-state helpers are now separate production modules, verified by Linux run #404 and Windows run #219 on `5d235aa`; native seek callback detours and Source-facing PlayerRepair integration remain engine-owned in `MirvCommands.cpp`.
2. **B2.4 — render-cache and remaining harness seams:** audit complete with no production split. The render-cache manager remains in `Gui.cpp` because D3D9/font/presentation ownership is inseparable there and already has fake-D3D regression coverage. The `main.cpp` marker block and test-only NeoSequencer instrumentation remain bounded integration seams.
3. **D — parser-backed event coverage:** D1 covers the shield-charge condition, projectile deflection and Medic charge-drop network paths. D2 adds real native game-event messages for airborne/landing airshot distinction, headshots/backstabs, shield/stomp and deflection/Medic reconciliation. Linux run #406 passed the expanded parser test and headless overlay suite on `9173af7`; Windows run #221 is still in its full Staging build, with focused tests pending. Broader live-demo/game-build coverage remains a runtime task.
4. **F3 — camera evaluation and engine adapters:** complete; see the F3 section below. Keep the trace-backed controller and render/command adapters at their existing owners, and run their focused Unix regressions in the camera workflow.
5. **E — final audit and verification:** Demo Library worker ownership, Scene Cache and Cinematic Project boundaries, and the camera controller/engine adapters have been reviewed. Final Linux/Windows checks and a complete diff review remain pending, followed by the user's TF2/TF2C runtime pass before any merge.

The latest recorded Linux run #399 and Windows run #216 passed the four focused CTests on code commit `4a452fb3dc92e48c88146e9e949305b8ee752d10`; Windows also passed the full Staging build. The source-inventory baseline above is later than that tested production commit. The audit and subsequent commits on this branch are documentation-only, with no intervening production-code changes. These focused checks are not equivalent to every test in `tests/cinematic` or a live in-game test.

## Follow-on architecture reviews

These remaining reviews are candidates for later work, not pre-approved extraction tasks:

### F1 — Scene Cache ownership and lifecycle — complete (retain current boundaries)

The cache data is CPU-owned. `Model`, `Pose`, `Entity` and `Frame` contain copied metadata, transforms, bounds, camera samples and immutable shared pose/model data; they do not retain Source renderables, studio headers, BSP pointers or D3D resources. `SceneCache::Append` validates input, enforces monotonic time (clearing on a backward seek), deduplicates equal poses only for the same stable entity/category/owner, accounts shared model/pose payloads and trims oldest frames to the configured budget. `Sample` owns the time-gap, travel and interpolation policy. `Drawing` builds CPU line geometry from a sampled frame.

The Source boundary is explicit: `Mirv_Tf2_CaptureScenePose` in `MirvCalcs.cpp` resolves live renderables, captures and copies bone/model data, and converts it into cache-owned poses. `Mirv_Tf2_DrawScenePose` runs on the engine thread, creates the Source studio/MDL-cache submission and pins the resources needed by the render callback. The render worker does not access the cache or UI; it returns completion records, and `Mirv_Tf2_SceneRenderFrame` retires/releases those resources on the engine thread. Outstanding submissions are bounded.

`CameraOverlay.cpp` owns `g_SceneMutex`, the cache, cursor/record/preview state, invalidation epochs and the atomically published `shared_ptr<const Frame>`. `SceneCacheFrame` captures after the original TF2 `FRAME_RENDER_END` hook has rendered natural bone poses; `test_scene_capture_stage.py` checks that ordering in x86 and x64 fixture builds. Camera evaluation, campath baking, tracking-camera samples and preview consume immutable cache snapshots. `main.cpp` reports focus changes and `Gui.cpp` reports D3D9 init/present/reset/shutdown through atomic lifecycle signals; these callbacks only invalidate readiness/epochs and do not perform cache/render-resource work.

Existing tests exercise the meaningful seams: `scene_cache_core` covers memory bounds, eviction, identity/owner continuity, sampling, interpolation, invalid-pose rejection and shared-pose accounting; `scene_pose_native` covers production capture, deep-copy ownership, model/brush metadata, engine submission, resource pinning/retirement and failure paths; `scene_capture_stage` checks render-stage ordering; related camera tests cover cached camera evaluation. No valuable smaller translation unit emerged. Keep the 859-line header together rather than introduce broad public types or split closely related cache invariants solely to reduce file size.

### F2 — Cinematic project persistence — complete (retain current translation-unit boundary)

\`CinematicProject.inl\` is not solely file I/O. It contains \`ProjectPose\` / recursive \`ProjectRig\` codecs, the atomic \`ProjectWrite\` helper, \`MirvCam_SaveProject\`, \`MirvCam_LoadProject\`, and the camera/sequence/campath \`MirvCam_Bake\` implementation. It is included at the end of \`MirvCam.cpp\`, where these functions can use the existing anonymous-namespace state and \`g_CameraMutex\` without widening the public API.

The save/load surface spans several runtime owners: \`CamPathCollection\` state; \`NamedCameraRig\` records and nested aim targets; camera clips and modifier links; camera and sequence modifier definitions; selected rig/demo/sequence state; tick markers from \`g_CommandSystem\`; and \`advancedfx::TimelineTimebase\`. Load also has runtime side effects that are part of the transaction boundary: it flushes the prior recovery snapshot, stops sequence/rig preview, releases live attachment state, disables the legacy path, replaces collections and marker state, clears chronological undo/redo, advances capture revision and starts a fresh recovery session. Custom aim source encoding remains a Source adapter (\`Mirv_Tf2_SaveCamera\` / \`Mirv_Tf2_LoadCamera\`).

\`MirvCam_LoadProject\` already parses and validates into local temporary containers before changing live state, checks the terminator and trailing bytes, and only then commits the replacement. The writer enforces a 64 MiB limit and writes through a temporary file before the platform's atomic replacement operation. Preserve this transactional behavior and all supported read versions; current saves write version 11 and the loader accepts versions 1–11.

Baking is another reason not to extract the whole inl as a standalone persistence module: it shares the camera mutex and consumes \`FindRig\`, \`EvaluateIndividualCamera\`, \`EvaluateSequence\`, \`EvaluatePlaybackPose\`, live path collections, clip/adjustment boundaries, and sampled immutable Scene Cache frames. Its RAII restoration preserves live rig/evaluation state after success or failure. Baking belongs with camera runtime evaluation, not in a generic document store.

\`test_camera_project.py\` includes this exact production inl in an isolated fixture and supplies only the Source/overlay services needed by it. The \`camera_project_transitions\` CTest exercises version-11 save/load round-trip, legacy v10/v9 compatibility, command-marker/modifier/timebase persistence, malformed and truncated-file rejection without replacing live state, refusal to overwrite an existing project when an unsupported custom aim source cannot be serialized, individual/campath/sequence baking, and state restoration. It is a Unix CTest; Windows Staging compiles the inl through \`MirvCam.cpp\` but does not run this Python fixture.

No useful independent boundary exists without first designing a value-owned \`CameraProjectState\` and narrow adapters for custom aim codecs, command markers, recovery, and preview teardown. That is a larger behavior-sensitive redesign than this cleanup stage requires. Keep the current inl/translation-unit boundary and do not change the project format or state application order as incidental cleanup.

### F3 — Camera evaluation and engine adapters — complete (retain current production boundaries)

The fork-specific camera evaluation path is deliberately distributed across a
small set of owners; the shared controller is not an independent pure-math module:

- `shared/CameraCollisionSettings.h` is the value type used by global legacy/free/path
  collision and optional per-saved-camera overrides. It validates settings and
  derives the attachment-only subset; it holds no engine pointers or live history.
- `AfxHookSource/MirvCalcs.cpp` owns the Source trace adapter and collision/follow
  controller. `CameraCollisionTrace` acquires `EngineTraceClient003`, consults
  `IClientTools` for the local player and collision filtering, and issues Source
  hull/ray traces. `CameraCollisionMove` builds on those observations for bounded
  recovery, swept movement and sliding. The same translation unit owns freecam/
  campath collision history, the legacy attached-camera history, reset generations,
  demo-clock sampling, attachment capture/reframe, and
  `MirvCameraAttachedEvaluate`.
- `MirvCameraAttachedEvaluate` is the shared stateful follow/orbit/framing and
  attached-collision implementation. Its caller supplies the state object, settings,
  identity/entity handles, pivot/root, scene time and view outputs. It uses Source
  trace helpers for anchor/subject clearance and swept correction, and uses the
  shared math layer for spring/quaternion work. The legacy attachment path owns one
  history instance; each `NamedCameraRig` owns its own `Follow` state and optional
  `CameraFollowCache` tail/checkpoints. The existing controller is therefore a
  shared engine-backed service, not a stateless function with a trace-free contract.
- `AfxHookSource/MirvCam.cpp` owns saved rig definitions, targets/rebinding, per-rig
  follow state/checkpoints, aim state, collision overrides, modifier application,
  sequence/clip evaluation, edit transactions and user-facing collision/follow
  commands. Final modifier displacement calls the shared collision constraint and
  framing helpers; it does not maintain a second collision implementation.
- `AfxHookSource/RenderView.cpp` owns the render-frame order: legacy view overrides,
  campath/preview/input and aim, procedural/saved-rig selection, attached follow and
  framing, then the final free/path collision correction before view/export. It
  adjusts free-camera input by the collision correction so the next input frame does
  not lose the positional change.
- `AfxHookSource/MirvCommands.cpp` owns native demo-seek callback observation,
  detour/ABI lifecycle, tick-marker synchronization and campath preview key/input
  lifecycle. The pure pending/completed/cancelled/timed-out seek progression already
  lives in `shared/DemoSeekState.cpp/.h`; keep the callback observer and console
  commands at the Source boundary. Live attachment sample time reuses the existing
  demo clock (including fractional tick); cached/inspection evaluations use their
  explicitly supplied scene time and do not query the live demo clock.

No further production module split was justified. Moving the stateful controller
would require a new trace-query interface and would still need to keep Source entity
identity, render-frame ownership, reset generations and saved-rig cache ownership
coherent. Extracting only the small return interpolation or demo-clock adapter would
create another API for one existing owner without a meaningful reuse boundary.
Preserve the current order and invariants rather than separating pieces by file size.

The production test boundaries are concrete: `test_camera_interactions.py` compiles
the actual controller/reframe/return functions with a deterministic obstruction-plane
trace; `test_tf2_attachment_sampling.py` compiles the actual live sampler against
mocked client-tools/renderable/bone services; `camera_motion_core` checks rig
attach/evaluate and collision guide geometry. These tests are registered in the
Unix-focused CTest suite. They are now also run by the camera regression workflow;
Windows Staging builds compile the production adapters, but no headless Windows
equivalent of the two Python/g++ fixtures is claimed. Real TF2/TF2C demos remain the
runtime gate.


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

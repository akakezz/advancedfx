# Fork-feature architecture and ownership audit

**Last consolidated:** 2026-12-13  
**Scope:** fork-owned features and the narrow inherited HLAE interfaces they require.

## Purpose and maintenance boundary

This is the durable decision record for architecture reviews performed during the fork cleanup. It records current owners, important lifecycle/thread/ABI constraints, test seams, and why a responsibility is either separated or deliberately kept together. It is not a chronological work log or a general HLAE refactoring checklist.

The fork is maintained independently from its HLAE foundation; routine upstream synchronization is not a requirement. Preserve upstream attribution, credits, dependency licenses, and provenance. The cleanup target is code introduced or substantially extended by this fork, plus the inherited interfaces those features need.

## Current status and next candidate

The first architecture pass is complete for Scene Cache, cinematic project persistence, camera evaluation, recording/capture, and TF2/TF2 Classified compatibility. The Demo Library and Sequencer also have separate production owners and parser-backed regression coverage. The reviewed boundaries and reasons for retaining engine-facing code are recorded below.

The recording log/profile editor is extracted in `AfxHookSource/CameraOverlayRecording.cpp/.h`; capture FPS is passed explicitly and profile access remains through the live registry. The headless harness compiles and exercises the production module. Linux run #437 passed the camera regression jobs, and Windows run #235 passed the Win32/x64 Staging builds and portable C++ tests for the same production source revision.

The PlayerRepair timeline row is extracted in `AfxHookSource/CameraOverlayPlayerRepairTrack.cpp/.h`. It owns drag-gesture state and cached per-range readiness reports. The selected range/tick remain in the CameraOverlay editor; collection, file-picker, comparison, and Source receive-interception flows remain with their existing owners. Linux run #441 passed both jobs, including the full Unix CTest suite and headless overlay interactions. Windows run #236 passed the Win32/x64 Staging builds and portable C++ tests for the production module.

The Work range timeline row is extracted in `AfxHookSource/CameraOverlayWorkRangeTrack.cpp/.h`. It owns the In/Out drag state and uses caller-provided tick references plus an editability flag; the Sequencer retains tick ownership and transport/key-time policy. Windows run #237 passed its Win32/x64 Staging builds and portable C++ tests. The Linux interaction fixture was corrected to restore the full-demo viewport after running this row alongside the earlier PlayerRepair interaction.

The Command marker row is extracted in `AfxHookSource/CameraOverlayCommandMarkerTrack.cpp/.h`. It owns marker rendering and selected-marker drag/cancel state, while the Sequencer passes its selection/context references and the live `CommandSystem`. Its selected-ID reference uses the exact `unsigned long long` type of `CommandSystem::TickMarker::Id`, avoiding a Linux `uint64_t` alias mismatch.

The Demo Events row is extracted in `AfxHookSource/CameraOverlayDemoEventTrack.cpp/.h`. It receives event index/filter inputs plus references to Sequencer selection/context state; it owns only marker rendering and pointer-selection/context behavior. Filtering, indexing, and event selection storage remain with the Sequencer. The pointer-to-tick query stays inside the opened Demo Events timeline so the row's ruler transform is active.

The remaining Scene Cache and camera-editor responsibilities were re-audited. The small Scene Cache coverage row stays beside guarded cache reads. The broader capture/preview/device lifecycle, plus camera clip/modifier editing and evaluation, do not currently expose a narrower boundary without duplicating state or widening engine interfaces.

## Feature ownership overview

| Area | Main owner(s) | Architectural position |
|---|---|---|
| Demo Library UI and curation | `CameraOverlayDemoLibrary.cpp` | Separate module with explicit context for shared overlay/Sequencer operations. |
| Sequencer timeline and indexing | `CameraOverlaySequencer.cpp` | Separate owner for timeline state, indexing lifecycle, filtering, and seek lead-in. |
| Recording diagnostics and profile editor UI | `CameraOverlayRecording.cpp/.h` | Separate UI module; profile access goes through the existing registry API and capture FPS is passed explicitly. |
| PlayerRepair timeline row | `CameraOverlayPlayerRepairTrack.cpp/.h` | Separate UI module for drag selection and cached readiness reports; selected edit range/tick remain owned by the PlayerRepair editor. |
| Work range timeline row | `CameraOverlayWorkRangeTrack.cpp/.h` | Separate UI module for In/Out drag gestures; the Sequencer owns the tick values and computes editability from transport/key-time state. |
| Command marker timeline row | `CameraOverlayCommandMarkerTrack.cpp/.h` | Separate UI module for marker drawing and drag/cancel interaction; selection/context references and marker data remain owned by the Sequencer and `CommandSystem`. |
| Demo Events timeline row | `CameraOverlayDemoEventTrack.cpp/.h` | Separate UI module for filtered event marker rendering and nearest click/context handling; event indexing, filtering, and selection/context storage remain owned by the Sequencer. |
| Demo persistence/search/catalog/settings | `shared/DemoLibrary*.cpp`, `DemoBookmarks.cpp`, `DemoCollections.cpp` | Split by responsibility; the remaining indexing/cache lifecycle stays with the Library owner. |
| Scene Cache | `shared/SceneCache.h` plus Source/overlay adapters | CPU-owned history and sampling are separated from capture, render submission, and device lifecycle. |
| Camera project persistence and baking | `CinematicProject.inl` included by `MirvCam.cpp` | Retained beside camera state/evaluation because serialization and bake operations share live owners and transaction boundaries. |
| Camera follow/attachment/collision | `MirvCalcs.cpp`, `MirvCam.cpp`, `RenderView.cpp` | Stateful Source-trace-backed controller with a deliberately distributed runtime/render pipeline. |
| Recording and GPU capture | `GpuScreenCapture.cpp`, `RecordingResolution.inl`, `Tf2RenderPass.inl`, `Tf2PovSpectate.inl`, `AfxStreams.cpp` | Preserve device-, thread-, and ABI-sensitive owners; do not refactor the inherited stream coordinator wholesale. |
| TF2/TF2C compatibility | Feature-specific Source adapters and build gates | Keep per-feature evidence and fail-closed checks; do not infer general compatibility from compilation alone. |

## Deliberate non-goals

- No routine HLAE merge/synchronization work.
- No repository-wide cleanup of inherited HLAE code merely because files are large.
- No broad rewrite of `AfxStreams.cpp`, `MirvCommands.cpp`, or `MirvCalcs.cpp`.
- No refactoring of third-party Dear ImGui/NeoSequencer code beyond test-only instrumentation needed to preserve coverage.
- No blanket promise of compatibility with every TF2 update, TF2C build, or other Source game.

## Separate release preparation

A possible public 1.0 release needs a later, independent gate: record the exact HLAE/dependency revisions; verify attribution and licenses; define game/build support from actual evidence; test clean installation and upgrades over existing user data; document installation, recovery, and known limitations; and verify reproducible build inputs and packaging. The cleanup work does not claim these release checks complete.

### F1 — Scene Cache ownership and lifecycle — complete (retain current boundaries)

The cache data is CPU-owned. `Model`, `Pose`, `Entity` and `Frame` contain copied metadata, transforms, bounds, camera samples and immutable shared pose/model data; they do not retain Source renderables, studio headers, BSP pointers or D3D resources. `SceneCache::Append` validates input, enforces monotonic time (clearing on a backward seek), deduplicates equal poses only for the same stable entity/category/owner, accounts shared model/pose payloads and trims oldest frames to the configured budget. `Sample` owns the time-gap, travel and interpolation policy. `Drawing` builds CPU line geometry from a sampled frame.

The Source boundary is explicit: `Mirv_Tf2_CaptureScenePose` in `MirvCalcs.cpp` resolves live renderables, captures and copies bone/model data, and converts it into cache-owned poses. `Mirv_Tf2_DrawScenePose` runs on the engine thread, creates the Source studio/MDL-cache submission and pins the resources needed by the render callback. The render worker does not access the cache or UI; it returns completion records, and `Mirv_Tf2_SceneRenderFrame` retires/releases those resources on the engine thread. Outstanding submissions are bounded.

`CameraOverlay.cpp` owns `g_SceneMutex`, the cache, cursor/record/preview state, invalidation epochs and the atomically published `shared_ptr<const Frame>`. `SceneCacheFrame` captures after the original TF2 `FRAME_RENDER_END` hook has rendered natural bone poses; `scripts/scene_capture_stage.py` checks that ordering in x86 and x64 fixture builds. Camera evaluation, campath baking, tracking-camera samples and preview consume immutable cache snapshots. Cache-backed `CinematicClock` interpolation reads the frame deque under `g_SceneMutex` and releases that lock before querying the Source/demo clock fallback. The project/bake and camera-inspector panels use `GetSceneCacheTimelineSnapshot` for preview cursor and first/last client-time values; `WorkCacheBounds` owns its recursive cache lock. Cache budget reads/writes from settings and preferences go through the same mutex-protected accessors. Remaining direct frame access is kept inside the guarded Scene Cache, console, or Sequencer owners. `main.cpp` reports focus changes and `Gui.cpp` reports D3D9 init/present/reset/shutdown through atomic lifecycle signals; these callbacks only invalidate readiness/epochs and do not perform cache/render-resource work.

Existing tests exercise the meaningful seams: `scene_cache_core` covers memory bounds, eviction, identity/owner continuity, sampling, interpolation, invalid-pose rejection and shared-pose accounting; `scene_pose_native` covers production capture, deep-copy ownership, model/brush metadata, engine submission, resource pinning/retirement and failure paths; `scene_capture_stage` checks render-stage ordering; related camera tests cover cached camera evaluation. No valuable smaller translation unit emerged. Keep the 859-line header together rather than introduce broad public types or split closely related cache invariants solely to reduce file size.

### F2 — Cinematic project persistence — complete (retain current translation-unit boundary)

\`CinematicProject.inl\` is not solely file I/O. It contains \`ProjectPose\` / recursive \`ProjectRig\` codecs, the atomic \`ProjectWrite\` helper, \`MirvCam_SaveProject\`, \`MirvCam_LoadProject\`, and the camera/sequence/campath \`MirvCam_Bake\` implementation. It is included at the end of \`MirvCam.cpp\`, where these functions can use the existing anonymous-namespace state and \`g_CameraMutex\` without widening the public API.

The save/load surface spans several runtime owners: \`CamPathCollection\` state; \`NamedCameraRig\` records and nested aim targets; camera clips and modifier links; camera and sequence modifier definitions; selected rig/demo/sequence state; tick markers from \`g_CommandSystem\`; and \`advancedfx::TimelineTimebase\`. Load also has runtime side effects that are part of the transaction boundary: it flushes the prior recovery snapshot, stops sequence/rig preview, releases live attachment state, disables the legacy path, replaces collections and marker state, clears chronological undo/redo, advances capture revision and starts a fresh recovery session. Custom aim source encoding remains a Source adapter (\`Mirv_Tf2_SaveCamera\` / \`Mirv_Tf2_LoadCamera\`).

\`MirvCam_LoadProject\` already parses and validates into local temporary containers before changing live state, checks the terminator and trailing bytes, and only then commits the replacement. The writer enforces a 64 MiB limit and writes through a temporary file before the platform's atomic replacement operation. Preserve this transactional behavior and all supported read versions; current saves write version 11 and the loader accepts versions 1–11.

Baking is another reason not to extract the whole inl as a standalone persistence module: it shares the camera mutex and consumes \`FindRig\`, \`EvaluateIndividualCamera\`, \`EvaluateSequence\`, \`EvaluatePlaybackPose\`, live path collections, clip/adjustment boundaries, and sampled immutable Scene Cache frames. Its RAII restoration preserves live rig/evaluation state after success or failure. Baking belongs with camera runtime evaluation, not in a generic document store.

\`scripts/camera_project.py\` includes this exact production inl in an isolated fixture and supplies only the Source/overlay services needed by it. The \`camera_project_transitions\` CTest exercises version-11 save/load round-trip, legacy v10/v9 compatibility, command-marker/modifier/timebase persistence, malformed and truncated-file rejection without replacing live state, refusal to overwrite an existing project when an unsupported custom aim source cannot be serialized, individual/campath/sequence baking, and state restoration. It is a Unix CTest; Windows Staging compiles the inl through \`MirvCam.cpp\` but does not run this Python fixture.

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

The production test boundaries are concrete: `scripts/camera_interactions.py` compiles
the actual controller/reframe/return functions with a deterministic obstruction-plane
trace; `scripts/tf2_attachment_sampling.py` compiles the actual live sampler against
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


### F4 — Recording/capture integration — complete (retain current ownership boundaries)

The capture path crosses several APIs and threads, so the existing narrow modules
are more useful than another generic capture interface:

- `shared/RenderResolution.h` owns value-only resolution math: supported sizes,
  window/client size conversion, aspect-preserving fit, mode comparison/planning and
  the final requested/backbuffer/capture-size readiness predicate.
- `RecordingResolution.inl` owns the Windows/TF2 resolution controller. It tracks
  borrowed GameUI mode identity and restoration, the original window rectangle,
  requested/native/backbuffer/capture sizes, fitted-preview state and pending
  confirmations. Its recursive controller mutex protects state transitions; the
  HUD client-bounds mutex is separate and is not held while calling engine/Win32
  APIs. Window movement/restoration checks the owning window thread. The engine
  frame update coordinates the resize/confirmation state machine; the D3D Present
  hooks publish actual sizes only after a successful present. Recording is blocked
  until the engine, backbuffer and capture surfaces agree. An unexpected resolution
  change during recording stops the take rather than silently changing output size.
- `AfxHookSource/GpuScreenCapture.cpp` owns the experimental D3D9Ex/D3D11 backend.
  Initialization follows the first tracked render surface, queries that surface's
  actual owning D3D9 device, confirms D3D9Ex, matches the D3D11 adapter by LUID,
  then creates the shared input textures, event queries, output staging resources
  and optional FP32 sampling pipeline. The bounded input/output rings have three
  slots; GPU query completion is checked separately from FIFO slot ownership.
  `Capture`, `ProcessOldest`, `DownloadOldest` and `Finish` are drawing-thread
  operations. Initial capability/resource failure can select the established CPU
  backend before samples are consumed. Once active, a timeout, device reset, changed
  target, failed copy/map or CPU allocation failure marks the take incomplete; it
  does not switch backends mid-take because that would make the sampled timebase and
  output incomplete/ambiguous. `IAfxD3D9OnRelease` reset notification clears D3D11
  bindings and releases shared resources.
- GPU output is deliberately copied into an owned `TImageBuffer` and wrapped by
  `CpuFrame`. Its reference-counted `LockCpu` surface crosses to the capture output
  worker; the worker transforms/strips alpha and feeds the existing video stream.
  It never receives a D3D texture, device or render-target pointer. The ordinary
  `CCaptureNode` path similarly owns its capture object and uses a queued GPU-release
  path; the queue retains nodes until render-thread release, and shutdown drains it
  after the dedicated drawing thread has stopped. `GpuCaptureFifo` is a single
  drawing-thread ring, not a general concurrent queue. The mutex/condition-variable
  recording worker owns CPU frame batching and the FFmpeg output lifecycle.
- `AfxHookSource/Tf2RenderPass.inl` is an ABI-sensitive VClient017 /
  VEngineModel016 callback adapter. It schedules world/player/viewmodel/HUD/depth
  passes, keeps nested render views inside their parent pass, groups Source models,
  and issues render-thread functors for render-target and color/depth/holdout state.
  `CPassCaptureFunctor` saves/restores the previous color surface, depth surface and
  viewport around each pass, and records per-pass failures rather than pretending a
  target was captured. Keep this beside its vtable installation and material-system
  scheduling in `main.cpp`; extracting it would require exposing Source ABI types,
  global stream state and render-target bookkeeping.
- `Tf2PovSpectate.inl` is likewise a native Source observer adapter: it resolves
  receive-table offsets and entity handles, patches only camera/observer fields for
  a render-frame scope, then restores them only if the same entity/serial is still
  present. Its camera cvar guard preserves the prior values and its frame begin/end
  calls bracket the actual view setup. This is not a generic player-camera algorithm;
  keep the offset discovery and temporary entity patch at the TF2 ABI boundary.
- `AfxStreams.cpp` remains the inherited stream coordinator: it schedules captures
  on the drawing thread, gathers reference-counted CPU buffers on the recording
  worker, performs stream transforms/output and joins workers during stop. It also
  coordinates TF2 pass capture and the release queue. The fork-specific GPU backend
  already has its own `GpuScreenCapture` interface/translation unit; extracting
  more of the stream coordinator would broaden rather than narrow its dependencies.
- `shared/GpuSamplerSchedule.h` reuses the same temporal sampling integrator as the
  established CPU sampler. The schedule is shared while the GPU backend only
  substitutes per-pixel operations; it is a useful separation already in place.

The focused test coverage now runs in the camera regression workflow:
`gpu_capture_device` checks the actual initialization probe and COM ownership;
`sampler_backend_equivalence` compares scalar/SSE2 production sampler output;
`recording_outputs` checks the production TF2 output policy;
`recording_fastpath` exercises production FFmpeg packing/writes;
`tf2_native_render` compiles the production pass/POV adapters with fake engine
services; `scene_capture_stage` checks the real TF2 frame-stage hook; and
`scripts/recording_resolution.py` checks shared resolution planning.

No further production extraction is justified. The remaining limitations are clear:
the Linux tests do not create a real D3D9Ex/D3D11 shared resource, validate hardware
pixel output or device-loss behavior under a live driver, exercise the actual Windows
window manager, or establish TF2C runtime compatibility. The Windows Staging build
compiles the production adapters; the final user runtime pass remains the authority
for live game/capture behavior.




### F5 — Game-specific compatibility and ABI inventory — complete (scope clarified; no production refactor)

The fork has feature-specific Source SDK gates, not one blanket TF2/TF2C support
switch. Game identification, interface availability, build fingerprints,
compilation and live compatibility are separate evidence levels.

#### Game identification and common TF2 adapter gates

SourceSdkVer distinguishes TF2 and TF2Classified. Startup accepts -afxGame tf and
-afxGame tf2classified; executable-name fallback recognizes tf.exe, tf_win64.exe
and tf2classified_win64.exe. The Classified executable fallback is specifically
the Win64 executable. An explicit override selects a code path; it does not verify
that an arbitrary engine/client DLL has the expected ABI.

For both TF2 and TF2 Classified, setup attempts the TF2 adapter family:
VEngineModel016, VEngineRenderView014, VStudioRender025, the TF2 IClientTools
interface and the native POV engine adapter. The render-pass client hook is
installed only when the discovered client interface is exactly VClient017.
The adapter also relies on Source SDK 2013 vtable/layout contracts (the pass
code checks CViewSetup and renderable-pointer offsets). A game being routed
through SourceSdkVer_TF2Classified is not proof that every requested interface
was found or every optional hook installed.

#### Per-feature matrix

| Feature | Code gate / ABI assumptions | Automated evidence | Compatibility limit |
| --- | --- | --- | --- |
| Native TF2 render passes | TF2 or TF2 Classified; VClient017 plus VEngineModel016 and VEngineRenderView014; model/render vtable slots are Source SDK 2013 contracts. | tf2_native_render compiles the real pass adapter against mocked interfaces and render queues; Windows Staging compiles production code for Win32 and x64. | The Linux render fixture defines _WIN64; it is an x64-shaped mock, not a live game test. A client interface other than VClient017 does not install this pass client hook. |
| Native POV spectating | TF2 or TF2 Classified; probes VEngineClient013, 014 and 015 and hooks the GetViewAngles vtable slot. Observer fields are discovered by receive-table/property names and restored only while the entity handle/serial still matches. | tf2_native_render exercises production POV observer/field-scope code with fake entities, receive tables and engine angles; Windows Staging compiles both architecture variants. | The automated POV fixture is x64-shaped and synthetic. No live TF2 or TF2 Classified demo has been used as a runtime compatibility test. |
| Flex and eye-target hooks | TF2 or TF2 Classified; VStudioRender025, VEngineModel016, IStudioRender::DrawModel slot 29, IVModelRender::SetViewTarget slot 2 and IClientRenderable::SetupWeights slot 17. Function-pointer calling conventions differ under _WIN64 and Win32. | Win32 and x64 Windows Staging builds compile the adapter; render mocks cover related model grouping but do not hook a real StudioRender vtable. | These are versioned vtable/structure assumptions, not PE-fingerprint verification. Missing interfaces or a failed hook can leave optional flex/eye features inactive. |
| TF2 bone/attachment sampling | TF2 or TF2 Classified; Source IClientTools and client C_BaseAnimating::RecordBones signature discovery. TF2 has separate x86/x64 signatures; Classified has a separate x64-style signature. The detour is installed when recording starts and only succeeds if the address was found and Detours commits. | tf2_attachment_sampling checks production sampling with mocked renderable/bone services; scene_capture_stage checks frame-stage ordering. Windows Staging compiles Win32 and x64 adapters. | The attachment fixture is not an end-to-end game recording test. Normal executable detection names tf2classified_win64.exe; do not claim x86 TF2 Classified support from a forced -afxGame override. |
| Cached-scene live-effect cvar guard | Compiled only under _WIN64 and returns false unless g_SourceSdkVer is TF2. It guards r_shadows, r_drawdecals and r_drawparticles during cached-scene preview. | The pass adapter is compiled by the x64 mock fixture; ordinary pass/render state is covered. | This specific preview cvar guard is x64 TF2-only. It is not enabled for TF2 Classified or Win32; that does not mean the other TF2/TF2C pass hooks share the same restriction. |
| Global cinematic mirv_timescale | TF2 only; strict match on engine.dll PE timestamp, image size and every expected byte/relocation window. | Table sanity is in cinematic_timebuilds_test. Full PE-image verification runs only when TF2_ENGINE_X64 / TF2_ENGINE_X86 point at actual Valve binaries. | Exactly three entries are listed in doc/CINEMATIC_TIMESCALE.md: TF2 x64 Nov 2026, TF2 x86 Nov 2026 and TF2 x64 Jun 2026. The November entries were derived from DLLs but not in-game validated; the June entry is carried over and not re-verified. CI has no Valve DLLs, so it validates table sanity only. TF2 Classified is not in the patch table. |

#### Architecture and test evidence

The Windows Staging entry point defaults to AFX_MULTIBUILD_STAGING_X64=all.
Its architecture build function configures and builds both win32-* and x64-*
presets. Windows Release run #224 passed the full Staging build and focused
tests on code commit 3f17e1f; this is compile evidence for both Windows
architectures, not a live TF2/TF2 Classified launch.

The Linux tf2_native_render fixture explicitly defines _WIN64 for its POV and
render-adapter builds. scripts/scene_capture_stage.py compiles both the non-_WIN64
and _WIN64 preprocessor branches using the host compiler; its non-_WIN64 fixture
is not a native 32-bit executable. The real Win32 compile evidence comes from
the Windows Staging Win32 preset. Parser-backed Demo Library tests use synthetic
TF2 demos and the pinned parser; they do not validate the game hook ABI.

The timescale command's own document gives the exact engine fingerprints,
per-site byte windows and binary-verification procedure; it explicitly states
that a CI run without Valve DLL environment variables performs table checks
only. Keep it as the source of truth rather than broadening it into a generic
Source compatibility promise.

#### F5 decision

No common runtime-version abstraction or additional production extraction is
justified. The feature paths use narrow SDK-version gates, interface lookups,
checked address patterns or exact engine fingerprints according to their risk.
Preserve per-feature gates and fail-closed behavior; new build support requires
explicit ABI/image evidence and a focused regression fixture. No TF2C runtime
test, general Source-game compatibility claim or unlisted timescale support is
implied by this cleanup.


### Final coverage audit correction

The previous focused workflows did not execute every CTest registered by
`tests/fork_features/CMakeLists.txt`. Seven tests were missing from workflow commands:
`camera_core`, `sequencer_core`, `scene_cache_core`, `scene_pose_native`,
`overlay_input_native`, `dense_path_drawer` and `campath_visualization`.
These are now included in the complete Linux CTest run; all portable native C++
tests are also added to the Windows job. This closes an automation-coverage gap,
not a known runtime defect. The optional GUI test still requires an explicit
`AFX_IMGUI_SOURCE_DIR`; the separate headless Sequencer/Bezier harness remains
the routinely executed overlay integration test.


The test-inventory pass also found seven self-contained recording fixtures that were
not initially wired into CTest: `capture_lifetime`, `ffmpeg_diagnostics`,
`image_matte`, `nvenc_color_alpha`, `player_holdout`, `recorder_sound` and
`recording_profile_persistence`. They have been registered in the Unix CTest suite.
Only the NVENC graph fixture requires FFmpeg/ffprobe (using a CPU substitute), which
the workflow now installs. The stock XML bake comparison remains fixture-dependent
because no classic XML test asset is committed.



The final standalone C++ test-source scan also identified native/sampler.cpp as an
independent correctness program. It is now registered as sampler_core and included
in both platform test matrices, complementing the Python production sampler backend
equivalence test.



### F6 — PlayerRepair timeline row — extracted; retain the broader editor and engine workflow

`CameraOverlayPlayerRepairTrack.cpp/.h` owns the Sequencer row's drag gesture and cached readiness/status presentation. The module receives a const `PlayerRepair` model plus references to the selected first/last ticks, inspected tick, and follow-playhead flag. It uses the model's revision and maximum bridge-tick setting to invalidate its readiness cache, then draws the existing NeoSequencer sample points, exclusion ranges, protected cuts, and drag selection.

The wider `RepairEditor` remains in `CameraOverlay.cpp`: player selection, sample collection, demo binding/file picker, load/save dialogs, manual edit controls, comparison seeks, and angle diagnostics share editor state and depend on Source/Sequencer services. The timeline module does not own or duplicate that state. Native receive interception, demo identity validation, and frame/seek lifecycle remain in `MirvCommands.cpp` and the existing PlayerRepair Source adapter.

The headless overlay harness compiles the production timeline module separately. Existing interaction checks exercise original-sample drawing, exact tick-range drag selection, blocked/ready report text, and report-cache invalidation when sample revision or `MaxBridgeTicks` changes. This is a real module boundary without widening the shared PlayerRepair model API or moving engine-facing work into the overlay.


### F7 — Work range timeline row — extracted; retain Sequencer tick and transport ownership

`CameraOverlayWorkRangeTrack.cpp/.h` owns the Work range row's transient In/Out drag gesture, including pending value, initial endpoint snapshot, pointer tick, and edge selection. The caller supplies the current tick endpoints by reference, total timeline extent, and an editability value. The module does not own or persist the work range itself.

`CameraOverlay.cpp` remains the owner of session-local `g_WorkIn` / `g_WorkOut`, work-loop/recording transport, and the policy that makes the row read-only while transport is busy or key times are locked. This keeps the widget independent of recorder, playback, and Source command services.

The headless overlay harness compiles the production row source as a separate translation unit and observes its production timeline spans through the same test-only `trackSpan` adapter used by the generated fixture. Assertions cover independent In/Out handles, clamping so the interval remains at least one tick wide, and refusal to modify the range while key times are locked. The marker observer is a test seam, not a production reimplementation.


### F8 — Command marker and Demo Events timeline rows — extracted; retain Sequencer data ownership

`CameraOverlayCommandMarkerTrack.cpp/.h` owns the Commands row's marker drawing and active marker drag/cancel state. It receives the live `CommandSystem` and references to selection/context values. `NotifyDemoPlaybackFile` cancels an in-progress marker drag through the track owner. The exact `unsigned long long` selected-ID reference matches `CommandSystem::TickMarker::Id` on both Windows and Linux; using `std::uint64_t&` was not portable because its underlying type differs on the Linux ABI.

`CameraOverlayDemoEventTrack.cpp/.h` owns the Demo Events row's visible marker drawing, nearest-marker left-click selection, and right-click context selection. It receives the indexed event list, prefiltered event indices, and references to the Sequencer's selected tick/focus/context values. Event indexing and filtering remain in the Sequencer. Crucially, the row obtains the pointer tick after `BeginNeoTimelineEx` succeeds so that the active NeoSequencer timeline/ruler transform is the one used for hit testing.

The headless overlay harness compiles both production row sources as separate translation units. Existing event marker tests exercise overlapping-marker hover resolution, exact-tick right-click context, empty-timeline context ticks, and tracked lead-in seeking; command-marker tests exercise selected-ID dragging, exact-tick context menus, and cancellation on new demo. The Sequencer remains the owner of all persistent data and context state.

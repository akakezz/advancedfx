# Fork development architecture

## Purpose and scope

This is the maintained development reference for the fork's production ownership boundaries, testing strategy, and change guardrails. It describes the architecture that exists now; it is not a cleanup diary, milestone tracker, or general refactoring plan.

The scope is functionality introduced or substantially extended by this fork: Cinematic Camera, Sequencer, Scene Cache, Demo Library/bookmarks/collections, TF2 recording and capture, and the narrow inherited HLAE interfaces those features require. Large files are candidates for review, not automatic splitting targets.

The fork is maintained independently from its HLAE foundation. Routine upstream synchronization is not a development requirement. Preserve upstream attribution, credits, dependency licenses, and provenance.

## Production ownership

| Area | Main owner(s) | Responsibility and boundary |
|---|---|---|
| Demo Library UI and curation | `AfxHookSource/CameraOverlayDemoLibrary.cpp/.h` and `CameraOverlayDemoLibraryContext.h` | Owns the Library UI, bookmarks, collections, and curation interactions. Shared overlay/Sequencer services are passed through an explicit context; module-owned UI state stays private. |
| Sequencer | `AfxHookSource/CameraOverlaySequencer.cpp/.h` | Owns timeline state, index/cancel lifecycle, cache integration, demo identity, event filtering, and seek lead-in. Worker requests own their inputs and must not capture overlay/UI references. |
| Recording UI | `AfxHookSource/CameraOverlayRecording.cpp/.h` | Owns the recording log and profile-editor UI. It uses the existing recording-profile registry; capture FPS is supplied by the caller. It does not own the capture pipeline. |
| Timeline rows | `CameraOverlayPlayerRepairTrack.cpp/.h`, `CameraOverlayWorkRangeTrack.cpp/.h`, `CameraOverlayCommandMarkerTrack.cpp/.h`, `CameraOverlayDemoEventTrack.cpp/.h` | Each module owns its row's drawing and transient interaction state. The Sequencer/editor retains authoritative tick values, marker/event collections, selection/context state, and transport policy. |
| Demo Library storage and search | `shared/DemoLibrary*.cpp`, `shared/DemoBookmarks.cpp`, `shared/DemoCollections.cpp` | Persistence, cache serialization, catalogs, search, settings, bookmarks, and collections are split by responsibility. The Library/Sequencer owners retain indexing and cache lifecycle decisions. |
| Scene Cache data | `shared/SceneCache.h` | Owns copied CPU-side models, poses, entities, frames, memory accounting, eviction, time-gap/travel policy, sampling, interpolation, and CPU drawing geometry. Cached data must not retain Source renderables, studio/BSP pointers, or D3D resources. |
| Scene Cache capture and rendering | `AfxHookSource/MirvCalcs.cpp`, `CameraOverlay.cpp`, engine/render callbacks | Source capture resolves live renderables and copies the data into cache-owned values. Studio/MDL submission and resource pinning stay at the engine/render boundary. Render workers do not access the cache or UI; completion and resource retirement are handed back to the engine thread. The overlay retains the cache mutex, cursor/record/preview state, invalidation epochs, and published immutable frame snapshot. |
| Cinematic project persistence and baking | `AfxHookSource/CinematicProject.inl`, included by `MirvCam.cpp` | Remains beside camera state and evaluation. Save/load spans camera rigs, clips, modifiers, markers, timebase, recovery, preview teardown, and Source-specific aim codecs; baking consumes camera evaluation and Scene Cache snapshots. Preserve transactional load and supported project-version compatibility. |
| Camera evaluation, follow, attachment, and collision | `shared/CameraCollisionSettings.h`, `MirvCalcs.cpp`, `MirvCam.cpp`, `RenderView.cpp`, `MirvCommands.cpp` | A stateful Source-trace-backed controller shared by legacy attachment and saved rigs. Trace adapters, history/reset generations, saved-rig follow state, modifier evaluation, render-frame ordering, and seek observation have different owners. It is not a pure-math module that can be split without introducing a real trace/state contract. |
| Recording and GPU capture | `shared/RenderResolution.h`, `RecordingResolution.inl`, `GpuScreenCapture.cpp`, `Tf2RenderPass.inl`, `Tf2PovSpectate.inl`, `AfxStreams.cpp` | Keep device resources, D3D synchronization, render-thread callbacks, Source ABI adapters, CPU-frame handoff, and worker/FFmpeg lifecycle with their existing owners. GPU capture remains an opt-in experimental backend; it must not switch backend after consuming samples. |
| TF2 / TF2C compatibility | Feature-specific Source adapters and build gates | Compatibility is established per interface and feature. A game-identification override or successful build does not prove that an arbitrary client DLL exposes the expected ABI or that a live feature works. Keep checks narrow and fail closed. |

## Deliberate boundaries

Several larger areas have been reviewed and intentionally remain with their current owners:

- **Scene Cache lifecycle:** cache data is CPU-owned, but capture, preview sampling, immutable snapshots, Source studio submission, render-thread resource pinning, and device readiness share lifecycle and synchronization contracts. Keep the small Scene Cache coverage UI beside its guarded access. Revisit only when a value-owned interface separates ownership without duplicating state or widening engine/render APIs.
- **Camera editor and PlayerRepair workflow:** camera clip/modifier editing shares evaluation, undo/edit transactions, and preview transitions. The broader PlayerRepair editor shares demo binding, collection, file dialogs, comparison seeks, diagnostics, and Source integration. The extracted timeline rows do not take ownership of those workflows.
- **Stateful camera controller:** attachment/follow/collision depends on Source traces, entity identity, per-rig history, reset generations, and render-frame ordering. Do not split out isolated math fragments unless a concrete reusable contract emerges.
- **Engine and device integration:** Source ABI callbacks, render/device resources, stream scheduling, native seek observation, and TF2 observer/render adapters stay at their engine-facing boundaries. Do not refactor `AfxStreams.cpp`, `MirvCommands.cpp`, or `MirvCalcs.cpp` wholesale merely because they are large.
- **Third-party UI code:** do not restructure vendored Dear ImGui/NeoSequencer code as part of fork cleanup. Test-only instrumentation is acceptable when needed to preserve production interaction coverage.

These are current ownership decisions, not permanent prohibitions. Reconsider them when a concrete change gives a smaller interface, clearer independent ownership, or materially better testing.

## Overlay test architecture

`tests/fork_features/scripts/overlay_interactions.py` builds a generated C++ fixture with fake engine/Win32 services and an instrumented Dear ImGui layer. It exercises production Sequencer and overlay interactions. The harness compiles production translation units where a genuine module boundary exists; where extracting a legacy region would expose unrelated private state or weaken the integration test, it extracts a bounded source region instead.

The production modules compiled separately by the harness include:

- Demo Library UI/context and Sequencer timeline/indexing owners.
- Recording log/profile editor UI.
- PlayerRepair and Work range rows.
- Command marker and Demo Events rows.
- Campath label layout, demo playback clock, and demo seek-state helpers.

The fixture keeps the following as bounded integration regions rather than targets for mandatory extraction: remaining `CameraOverlay.cpp` camera-editor/Scene Cache/PlayerRepair state; Source-facing command and seek lifecycle in `MirvCommands.cpp`; trace-backed camera and view integration in `MirvCalcs.cpp`, `MirvCam.cpp`, and `RenderView.cpp`; the GUI render-cache manager in `Gui.cpp`; and engine-frame marker integration in `main.cpp`. NeoSequencer instrumentation stays test-only.

Prefer a production seam when it gives a real owner and a narrow contract. Keep a bounded fixture region when a separate interface would duplicate state, expose engine globals, or broaden public APIs. Do not extract code solely to reduce line count.

## Parser-backed Demo Library coverage

The `demo_entity_state_parser_tests` target uses the pinned production `tf-demo-parser-cpp` parser and HLAE's real DemoTimeline/EntityState reconstruction code to generate and inspect small synthetic Source demos. Its focused coverage includes:

- Player-state and TF2 shield-charge condition reconstruction.
- Networked projectile deflection and Medic death with a fully charged standard Medigun.
- Grounded/airborne/landed snapshots, enemy rocket direct-hit airshots, and exclusion of self-damage and post-landing hits.
- Headshot, backstab, shield-charge, and Boots-stomp death interpretation, with Cleaver damage excluded from special kills.
- Native `object_deflected` and `medic_death` events reconciled with corroborating network reconstruction without duplicate visible events.

These fixtures cover deterministic cases, not every weapon, custom-kill code, game build, or server send-table variation. They are not a substitute for checking a representative set of live TF2/TF2C demos.

## Compatibility and test evidence

The test suite combines native C++ tests and Python-driven production-source fixtures. The Unix CTest suite runs the registered native tests and Python fixtures, including the headless overlay harness. Windows CI builds the production Staging configurations for Win32 and x64 and runs the portable native C++ tests. The Python/g++ fake-engine overlay harness is Unix-only; Windows compilation is not presented as a Windows headless UI test.

Automated fixtures do not prove live engine ABI compatibility, real D3D9Ex/D3D11 shared-resource behavior, hardware pixel correctness, device-loss behavior under a live driver, or TF2C runtime compatibility. Synthetic parser tests validate the specified demo reconstruction paths, not every real-world demo. Keep real-game smoke testing as a separate gate for changes that cross those boundaries.

For test layout, supported commands, individual CTest targets, and per-test coverage details, use [the fork feature test guide](tests/fork_features/README.md).

## Change guardrails

1. Give state one authoritative owner. Pass narrow inputs/outputs or explicit context rather than creating duplicate caches, controllers, timeline values, or device state.
2. Preserve serialized project formats, persisted settings, bookmarks/collections, and existing behavior unless an intentional compatibility change is explicitly scoped and tested.
3. Do not infer runtime support from compilation alone. Record the specific game/interface/ABI evidence and fail closed when a required interface or signature is unavailable.
4. Keep engine callbacks and D3D operations on their required threads. Worker jobs own their inputs and must not retain overlay/UI references.
5. When adding, moving, or renaming tests, update CMake source/target lists, CI path filters and commands, Python imports, and the test README in the same change.
6. Keep changes focused. Avoid unrelated inherited-HLAE cleanup and third-party refactoring.
7. Update this document when a production ownership boundary, a deliberate no-split decision, or a test-architecture limitation actually changes. Do not append implementation diaries or routine CI run histories.

## Related developer references

- [Build instructions](BUILDING.md) — supported local build workflow.
- [Fork feature test guide](tests/fork_features/README.md) — test layout, commands, target names, and individual coverage.
- [Cinematic Camera](doc/CINEMATIC_CAMERA.md), [Demo Library](doc/DEMO_LIBRARY_SEARCH.md), [GPU screen capture](doc/GPU_SCREEN_CAPTURE.md), and [Sampler performance](doc/SAMPLER_PERFORMANCE.md) — feature behavior and user-facing/diagnostic notes.

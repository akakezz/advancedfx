# Overlay regression test architecture

## Purpose

`tests/cinematic/test_overlay.py` builds a generated C++ fixture with fake engine/Win32 services and an instrumented Dear ImGui layer. It exercises the production Sequencer and overlay interaction code, compiling production translation units where practical and extracting bounded legacy source regions where a separate production interface would expose unrelated private state or weaken the test.

The objective is not to eliminate every extracted region at any cost. Prefer a production seam when it gives a real owner and a narrow contract; retain a bounded fixture region when that is the safer representation of engine/UI integration.

## Production modules compiled by the harness

| Module | Responsibility | Test integration |
|---|---|---|
| `CameraOverlayDemoLibrary.cpp/.h` and `CameraOverlayDemoLibraryContext.h` | Demo Library, bookmarks, collections, and curation UI; receives explicit shared overlay/Sequencer dependencies | Compiled as a separate instrumented object and linked with the fixture. Module-owned UI state remains private. |
| `CameraOverlaySequencer.cpp/.h` | Sequencer timeline owner, indexing lifecycle/cancellation, cache integration, demo identity, event filtering, and seek lead-in | Compiled as a separate production source. Worker requests own their inputs and do not capture overlay context or UI references. |
| `CameraOverlayRecording.cpp/.h` | Recording log and profile editor UI over the existing recording registry | Compiled as a separate instrumented object; the fixture exercises log display/clear and sampler/custom profile controls. Capture FPS is passed by value from the overlay. |
| `CampathLabelLayout.cpp/.h` | CPU-only world-position label slot allocation | The production drawer and focused tests compile the same helper. |
| `shared/DemoPlaybackClock.cpp/.h` | Pure client/demo clock and tick conversion | Focused unit tests and the headless engine-wrapper integration use the same helper. |
| `shared/DemoSeekState.cpp/.h` | Pure campath seek progression and terminal-state decisions | Focused CTest and headless Source-adapter integration use the same helper. |

## Remaining bounded fixture regions

These are reviewed integration seams, not a list of files that must all be extracted.

| Production source | What the fixture exercises | Current boundary |
|---|---|---|
| `CameraOverlay.cpp` | Remaining camera-editor, Scene Cache, and PlayerRepair UI/state and private engine-facing helpers | Recording panels are extracted. The next candidate is the PlayerRepair timeline track; map its state and test dependencies before deciding on a module boundary. |
| `MirvCommands.cpp` | Selected playback, repair, POV/deathcam, seek, and preview command paths | Keep Source interface acquisition, callback/detour ABI, collision reset, tick-marker lifecycle, and PlayerRepair engine integration at the Source boundary. |
| `MirvCalcs.cpp`, `MirvCam.cpp`, and `RenderView.cpp` | Camera calculations, controller behavior, and view integration | Retain trace-backed stateful controllers and ordered render/engine callbacks unless a narrow production contract is demonstrated. |
| `Gui.cpp` | ImGui render-cache manager | Retain with D3D9 resources, font texture, presentation state, and render-thread lifecycle. Its real implementation region is exercised through the fake-D3D fixture. |
| `main.cpp` | Engine-frame command-marker update | Retain as a bounded engine-frame integration region unless a useful input-driven owner emerges. |
| NeoSequencer vendor source | Test-only label/span instrumentation | Keep instrumentation test-only; do not refactor vendored code as part of fork cleanup. |

The fixture also links shared production code such as DemoTimeline, DemoLibrary storage, PlayerRepair, CommandSystem, and AfxConsole. Its network-entity enrichment stubs deliberately fail if called: the overlay harness validates UI behavior, not network parsing.

## Parser-backed Demo Library boundary

The separate `demo_entity_state_parser_tests` target links the pinned production `tf-demo-parser-cpp` parser and HLAE's real DemoTimeline/EntityState reconstruction code. It generates small Source demos and currently covers:

- Player-state and TF2 shield-charge condition reconstruction.
- Networked projectile deflection and Medic death with a fully charged standard Medigun.
- Grounded → airborne → landed snapshots, enemy rocket direct-hit airshots, exclusion of self-damage and post-landing hits.
- Headshot, backstab, shield-charge, and Boots-stomp death interpretation, with Cleaver damage excluded from special kills.
- Native `object_deflected` and `medic_death` events reconciled with corroborating network reconstruction without duplicate visible events.

These fixtures exercise the listed deterministic paths, not every weapon, custom-kill code, game build, or server send-table variation. Live TF2/TF2C demos remain necessary for broad real-world event-coverage confidence.

## Current verification and limitations

- Linux camera regression workflow run #431 (`48966168531`) passed both jobs. The overlay job passed all 30 registered Unix CTests, the extraction-helper tests, and the headless Sequencer/Bezier interaction harness, preserving the original 48,923 overlay interaction checks. The new recording-module interaction assertions are included in the current pending run #435.
- Windows Release workflow run #233 passed the Win32+x64 Staging build and all portable native C++ CTests. The Python-driven fake-engine fixtures are Unix-only; Windows compiles the production adapters but does not run equivalent Python/g++ harnesses.
- The user's 2026-12-12 runtime pass covered real TF2/TF2C demo/library workflows, native bookmarks, Scene Cache capture/preview, GPU/device behavior, and window resolution. Older `.hlae` sequence compatibility is a separately accepted limitation documented in `CODE_CLEANUP_PLAN.md`.

The recording-module extraction is committed on the current cleanup branch; Linux run #435 is validating the expanded headless harness and full CTest suite. Windows Release run #235 is compiling the new production translation unit as part of the Win32+x64 Staging build and portable test pass. These results should be updated once those runs complete.

The harness does not replace real GPU-driver/device-loss tests, live game ABI checks, or user-level TF2/TF2C runtime validation.

## Guardrails

- Preserve existing interaction assertions before removing or shrinking extracted regions.
- Do not replace production algorithms with test-only reimplementations.
- Do not expose engine globals or widen public APIs only to satisfy a fixture.
- Keep fake services in test support, not production headers.
- Avoid duplicate owners for timelines, caches, controllers, or device resources.
- Keep D3D operations on their required render/device thread and document resource lifetime.
- Compile extracted production helpers in production and focused test targets; update CMake source lists, workflow commands/path filters, and the test README together.

See `FORK_FEATURE_ARCHITECTURE_AUDIT.md` for the broader production ownership decisions and deliberate no-split reviews.

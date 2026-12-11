# Overlay regression test architecture audit

## Current harness

`tests/cinematic/test_overlay.py` builds a generated C++ fixture. The fixture supplies fake engine/Win32 services, records ImGui widget geometry and interactions, and then compiles the production code or bounded production source regions against those fakes.

Continuation B1 has removed the Demo Library module from the generated CameraOverlay translation unit: the harness now builds an instrumented copy of `CameraOverlayDemoLibrary.cpp` as a separate source file and links it against the fixture. Run #339 passed with all 48,923 existing headless interaction checks.

The remaining source extraction is broader than the new module boundary. It should be reduced incrementally, not by deleting test coverage.

## Remaining extracted production areas

| Production source | Extracted region / purpose | Architectural issue |
|---|---|---|
| `CameraOverlay.cpp` | Remaining CameraOverlay namespace implementation (UI, camera controls, and private engine-facing helpers) | The harness still compiles a generated fixture from this intertwined translation unit; the Demo Library UI and Sequencer state/indexing have been removed to separate production modules. |
| `MirvCommands.cpp` | Demo interpolation, manual player repair, POV deathcam, interpolation/repair commands, current-demo-time helpers, seek observer, campath preview controls | Command registration and Source-engine adapters are mixed with logic the test needs to exercise. |
| `RenderView.cpp` | Preview view override, collision correction, attached camera follow/framing | View pipeline code depends on a large render context; pure math and state transitions need a smaller production seam. |
| `CampathDrawer.cpp` | No longer extracted for world-label layout | The CPU-only slot allocator is now in `CampathLabelLayout.cpp`; CampathDrawer retains projection and D3D/text rendering. The test compiles the real helper separately. |
| `MirvCalcs.h/.cpp` | TF2 collision declarations, ABI types, implementation | The optional collision code is embedded in a larger calculation module and currently copied into the fixture. |
| `MirvCam.cpp` | Camera collision console command | Command parsing and state configuration are copied separately from the production file. |
| `Gui.cpp` | ImGui render-cache manager | The render cache has a clear ownership/queue boundary but is not currently compiled as a standalone test object. |
| `main.cpp` | Engine command-marker update block | The test copies a small engine-frame block to exercise marker timing. |
| `imgui_neo_sequencer.cpp` | Test instrumentation for labels and span tooltips | The test builds an instrumented copy of this dependency to expose otherwise private layout data. |

The generated fixture also compiles real shared production sources (DemoTimeline, DemoLibrary, cache/bookmark/collection storage, PlayerRepair, CommandSystem, and AfxConsole) alongside the Dear ImGui/NeoSequencer sources.

## Safe B2 sequence

### B2.1 — CameraOverlay Sequencer boundary — complete

Moved the Sequencer-owned timeline singleton and non-UI indexing/filter operations into `CameraOverlaySequencer.cpp/.h`. `CameraOverlay.cpp` calls the exported internal API, while the Demo Library UI receives the same timeline state through its context. The worker captures only immutable file/cancellation/progress values; it does not retain an overlay context.

The headless fixture links the real Sequencer module as a separate object. Its test code uses `GetSequencerTimeline()` and passes `MakeDemoLibraryOverlayContext()` to automatic indexing. Camera regression run #346 passed both Ubuntu jobs on commit `9bfb6efa`, including all 48,923 headless interaction checks.

### B2.2 — Pure camera math and layout helpers — in progress

The world-position label slot allocator has been moved from `CampathDrawer.cpp` into `CampathLabelLayout.cpp/.h`. The production drawer calls this helper; camera projection, text rendering, and D3D integration remain in the drawer. The focused C++ test and separate-object headless harness integration are implemented; Linux/Windows CI validation is pending.

The next candidates are attached-camera framing/collision math and reusable interpolation/pose calculations copied from `RenderView.cpp` or `MirvCalcs.cpp`. Extract only CPU algorithms with explicit inputs/outputs, leaving Source/D3D adapters at their existing boundary.

### B2.3 — Command and engine adapters — in progress

The first production seam is `shared/DemoPlaybackClock.cpp/.h`: pure client-time/demo-time/tick conversion arithmetic now receives explicit scalar inputs and has a focused unit target. `MirvCommands.cpp` retains the Source-engine/demo-info lookups and availability checks, then delegates only the arithmetic. The headless fixture compiles the same helper separately and exercises it through the extracted current-demo-time wrapper. Linux run #385 passed the three focused CTests and all 48,923 headless overlay checks; Windows Staging/MSVC validation remains pending.

Next, audit the seek observer, preview clock and player-repair command adapters. Keep engine registration and interface acquisition at the Source boundary; only move state transitions or calculations that can receive narrow explicit inputs/callbacks.

### B2.4 — Render cache and remaining legacy blocks

Give the ImGui render cache manager an explicit queue/device interface and compile it as a separate test object. Reassess the remaining `main.cpp` marker update and NeoSequencer instrumentation blocks; retain extraction only where the dependency itself has no safe production seam.

## Parser-backed Demo Library regression

The storage target keeps its throwing stubs for `EnrichEntityState` and `EnrichNetworkEventContext`; it validates persistence and fails if those hooks are unexpectedly used. A separate `demo_entity_state_parser_tests` executable links the exact pinned `tf-demo-parser-cpp` dependency and the production `DemoEntityState.cpp`, `DemoTimeline.cpp`, and analysis source. It generates a small valid demo with the parser's synthetic send-table/string-table/PacketEntities helpers and invokes the actual HLAE enrichment entry point. Its first assertion set covers player identity, class/team/alive/airborne snapshots and TF2 shield-charge condition decoding. Linux run #392 passed the parser-backed CTest along with the three focused persistence/helper tests (4/4 total) and 48,923 headless overlay checks. Windows Staging/MSVC validation remains pending. Other gameplay interpretations remain explicit follow-up cases.

## Guardrails

- Preserve all existing test assertions and add equivalent tests before removing an extracted block.
- Do not replace production algorithms with test-only copies.
- Do not make engine globals public merely to satisfy a test.
- Keep fake services in test support headers/fixtures and keep production headers free of test-only types.
- Prefer a small module boundary with explicit dependencies over splitting a file into multiple tightly coupled files.
- Record any intentionally retained source extraction and why it is safer than a forced refactor.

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
| `CampathDrawer.cpp` | World-position-aware label slot/layout calculation | The layout algorithm is comparatively self-contained and is a good candidate for a real helper module. |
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

### B2.2 — Pure camera math and layout helpers — next

First extract the world-position label slot allocator from `CampathDrawer.cpp`:

- Move the CPU-only occupied-cell map and placement algorithm into a small production helper with an explicit reset/placement API.
- Keep text drawing, camera projection, and D3D/render integration in `CampathDrawer.cpp`.
- Add focused tests for invalid inputs, cell quantization, neighboring-cell occupancy, stack allocation, and exhaustion; compile the actual helper source in the headless harness as well.

After that, assess attached-camera framing/collision math and reusable interpolation/pose calculations copied from `RenderView.cpp` or `MirvCalcs.cpp`. Extract only the algorithm, leaving Source/D3D adapters at their existing boundary.

### B2.3 — Command and engine adapters

Separate command registration/parsing from reusable demo-time, seek, preview, and player-repair operations. Prefer passing explicit callbacks or narrow interfaces rather than copying command bodies into tests.

### B2.4 — Render cache and remaining legacy blocks

Give the ImGui render cache manager an explicit queue/device interface and compile it as a separate test object. Reassess the remaining `main.cpp` marker update and NeoSequencer instrumentation blocks; retain extraction only where the dependency itself has no safe production seam.

## Guardrails

- Preserve all existing test assertions and add equivalent tests before removing an extracted block.
- Do not replace production algorithms with test-only copies.
- Do not make engine globals public merely to satisfy a test.
- Keep fake services in test support headers/fixtures and keep production headers free of test-only types.
- Prefer a small module boundary with explicit dependencies over splitting a file into multiple tightly coupled files.
- Record any intentionally retained source extraction and why it is safer than a forced refactor.

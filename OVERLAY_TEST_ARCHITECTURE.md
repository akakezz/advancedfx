# Overlay regression test architecture audit

## Current harness

`tests/cinematic/test_overlay.py` builds a generated C++ fixture. The fixture supplies fake engine/Win32 services, records ImGui widget geometry and interactions, and then compiles the production code or bounded production source regions against those fakes.

Continuation B1 has removed the Demo Library module from the generated CameraOverlay translation unit: the harness now builds an instrumented copy of `CameraOverlayDemoLibrary.cpp` as a separate source file and links it against the fixture. Run #339 passed with all 48,923 existing headless interaction checks.

The remaining source extraction is broader than the new module boundary. It should be reduced incrementally, not by deleting test coverage.

## Remaining extracted production areas

| Production source | Extracted region / purpose | Architectural issue |
|---|---|---|
| `CameraOverlay.cpp` | Entire source from the CameraOverlay namespace onward | The harness currently compiles a generated copy of the whole translation unit because private globals, static helpers, and engine adapters are intertwined. |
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

### B2.1 — CameraOverlay Sequencer boundary (first priority)

The Demo Library module already receives `SequencerTimeline` by reference through `DemoLibraryOverlayContext`. The remaining Sequencer-specific indexing, seek, marker, and event-filter logic still lives in `CameraOverlay.cpp`.

Audit and extract cohesive Sequencer operations into a dedicated internal module with an explicit context. Candidate responsibilities include persistent timeline indexing and cache access, demo identity matching, event seek lead-in calculation, and bookmark/marker coordination. Do not move ImGui drawing code merely to reduce line count.

Acceptance:
- No duplicate owner for `SequencerTimeline` or Demo Library state.
- No context references captured by worker threads.
- Existing seek, bookmark, marker, and event-filter behavior remains unchanged.
- The test fixture links the new production module rather than copying its source regions.

### B2.2 — Pure camera math and layout helpers

Prioritize algorithms that can be isolated without exposing render/engine globals:

- Campath world-label slot/layout calculation.
- Attached-camera framing and collision correction math.
- Any reusable interpolation/pose calculations currently copied from `RenderView.cpp` or `MirvCalcs.cpp`.

Move only the actual algorithm into a production helper; leave Source/D3D adapters at the existing boundary. Test the real helper translation unit with fake input/output structures.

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

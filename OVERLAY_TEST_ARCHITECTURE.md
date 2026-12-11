# Overlay regression test architecture audit

## Scope and intent

`tests/cinematic/test_overlay.py` builds a generated C++ fixture. The fixture supplies fake engine/Win32 services, records ImGui widget geometry and interactions, then compiles production code or bounded production source regions against those fakes.

The goal is to replace source extraction only when a narrow production interface improves ownership and testability. A bounded extracted region is acceptable when the alternative would expose unrelated private state, duplicate an engine owner, or weaken the test. This audit covers the fork's camera/Sequencer test boundary, not a general refactor of inherited HLAE or third-party UI code.

## Production boundaries already extracted

| Module | Responsibility | Test integration |
|---|---|---|
| `CameraOverlayDemoLibrary.cpp/.h` plus `CameraOverlayDemoLibraryContext.h` | Demo Library, bookmark, collection and curation UI; receives explicit shared overlay/Sequencer dependencies | The harness compiles an instrumented copy as a separate object and links it with the fixture. The former `.inl` has been removed. |
| `CameraOverlaySequencer.cpp/.h` | Sequencer timeline owner, indexing lifecycle/cancellation, cache integration, active-demo identity, filtering and seek lead-in | Compiled as a separate production source. The worker does not capture overlay context or UI references. |
| `CampathLabelLayout.cpp/.h` | CPU-only world-position label cell/slot allocation | The drawer and focused tests compile the same production helper; the old copied allocator was removed. |
| `shared/DemoPlaybackClock.cpp/.h` | Pure client/demo time and tick conversion calculations | Focused unit target and headless wrapper integration use the same production helper. |
| `shared/DemoSeekState.cpp/.h` | Pure campath seek progression and terminal-state decisions | Focused state-machine CTest and headless Source-adapter integration use the same production helper. |

## Remaining generated fixture regions

The remaining extraction is an inventory, not a requirement that every row become a new module.

| Production source | Extracted region / purpose | Current review |
|---|---|---|
| `CameraOverlay.cpp` | Remaining CameraOverlay namespace implementation: camera UI/state and private engine-facing helpers | Still the largest remaining overlay fixture boundary. Audit by cohesive camera-editor responsibilities; avoid splitting UI panels without a clean state/context owner. |
| `MirvCommands.cpp` | Selected demo interpolation, player repair, POV/deathcam, native seek observer, campath preview and current-demo-time command paths | `DemoPlaybackClock` and pure campath seek progression are extracted. Keep native callback/detour handling, Source interface acquisition, collision reset, tick-marker coordination and PlayerRepair engine hooks here. |
| `RenderView.cpp` | Preview view override, collision correction, attached-camera follow/framing | Candidate pure calculations or narrow state transitions only; retain render-pipeline and Source callbacks. |
| `MirvCalcs.h/.cpp` | TF2 collision declarations/ABI types and related camera calculations | Mixed with inherited calculations. Audit only the fork-owned camera/collision blocks and retain ABI-sensitive code at the adapter boundary. |
| `MirvCam.cpp` | Camera collision command parsing/configuration | Consider only if the command state transition can be tested without duplicating command registration or controller ownership. |
| `Gui.cpp` | ImGui render-cache manager | Audited and intentionally retained. The manager directly owns D3D9 buffers and render-thread lifecycle, uses GUI font texture and presentation sizing, and has extensive fake-D3D coverage in the headless harness; no independent interface improves ownership. |
| `main.cpp` | Engine command-marker update block | Reassess whether a small input-driven helper exists. Keep the extracted test region if production extraction would add no useful owner. |
| `imgui_neo_sequencer.cpp` | Instrumentation to expose labels/span tooltips to the fixture | Third-party dependency; retain test-only instrumentation unless a supported upstream interface already exists. Do not refactor vendor code as part of fork cleanup. |

The generated fixture also compiles shared production sources such as DemoTimeline, DemoLibrary storage, PlayerRepair, CommandSystem and AfxConsole alongside Dear ImGui/NeoSequencer.

## Continuation B status

- **B1 — separate Demo Library UI translation unit: complete.** The UI module is independently compiled in the headless harness, preserving the existing 48,923 interaction checks.
- **B2.1 — Sequencer state/indexing boundary: complete.** The timeline singleton has one owner in `CameraOverlaySequencer.cpp`; automatic indexing receives an explicit context, and workers retain only the values needed for their lifetime.
- **B2.2 — pure camera layout helper: complete.** `CampathLabelLayout.cpp` owns the CPU-only allocator. `CampathDrawer.cpp` retains projection, D3D and text drawing.
- **B2.3 — command/engine adapters: complete and CI-verified.** `DemoPlaybackClock` and `DemoSeekState` are separate, directly tested production helpers; Linux run #404 and Windows run #219 passed on commit `5d235aa`. Keep native callback/detour handling and Source-facing PlayerRepair integration in `MirvCommands.cpp`; they do not have an independent owner boundary.
- **B2.4 — render cache and remaining blocks: audit complete; no production split.** The fake-D3D test exercises the actual manager region. D3D resource ownership, font-texture access and presentation integration stay in `Gui.cpp`. Retain the `main.cpp` marker block as engine-frame integration and keep NeoSequencer instrumentation test-only.

## Parser-backed Demo Library regression boundary

The storage target deliberately keeps throwing stubs for `EnrichEntityState` and `EnrichNetworkEventContext`; it validates persistence and library behavior, not network reconstruction.

The separate `demo_entity_state_parser_tests` executable links the pinned production `tf-demo-parser-cpp` dependency and HLAE's real `DemoEntityState.cpp`, `DemoTimeline.cpp` and analysis implementation. It generates valid synthetic Source demos and currently covers:

1. Player state and TF2 condition bit 17 (shield-charge condition).
2. A networked rocket projectile deflection-counter transition (`derived_projectile_deflected`).
3. A CTFPlayer owning a full-charge standard Medigun followed by Medic death (`derived_medic_uber_drop`).

These are three deterministic network-reconstruction paths, not complete special-moment coverage. Airborne/landing inputs and airshot-versus-self-damage interpretation, headshots/backstabs, shield/stomp classification, and native/reconstructed event reconciliation remain unverified follow-up cases.

## Latest recorded verification

On code commit `4a452fb3dc92e48c88146e9e949305b8ee752d10`:

- Linux camera regression run #399 passed the four focused CTests, overlay source-extraction tests, project/transition checks and all 48,923 headless overlay interactions.
- Windows run #216 passed the full CMake Staging build and the four focused CTests.

The current cleanup branch HEAD `4d55e7109fad3b02937032da13978618da21fa87` adds documentation-only commits after that tested production code. These results do not claim that every target in `tests/cinematic` ran in those workflows, nor do they replace final live TF2/TF2C testing.

## Guardrails

- Preserve existing assertions before removing or shrinking any extracted region.
- Do not replace production algorithms with test-only copies.
- Do not make engine globals public just to satisfy a test.
- Keep fake services in test-support headers/fixtures; keep production headers free of test-only types.
- Avoid duplicate owners for timeline, cache, controller or device state.
- Keep D3D device operations on their required render/device thread and document resource lifetime.
- Compile extracted production helpers in both production and focused tests; update all manually assembled compiler source lists and CI path filters.
- Record any deliberately retained test extraction and why it is safer than a forced production seam.

For the wider list of fork-specific architecture candidates, see [FORK_FEATURE_ARCHITECTURE_AUDIT.md](FORK_FEATURE_ARCHITECTURE_AUDIT.md).

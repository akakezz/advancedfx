# Fork feature regression tests

This directory contains regression tests for implemented features maintained in this fork, including the cinematic camera, Sequencer, Scene Cache, recording pipeline, and TF2 Demo Library. The directory name describes the scope of the fork's test suite; it does not classify these features as experimental. The production ownership boundaries and rationale for the overlay test seams are documented in [Fork development architecture](../../FORK_DEVELOPMENT.md).

## Layout

- `native/` contains standalone C++ test programs compiled by CMake.
- `scripts/` contains Python-driven production-source fixtures and the local source-extraction helper.
- `support/` contains headers shared by native and generated test translation units.
- `benchmarks/` contains ad hoc performance programs that are not part of the CTest suite.

The descriptive source filenames omit the redundant `test_` prefix; stable CTest target names remain unchanged.

## Demo Library persistence tests

The `demo_storage_tests` target tests the persistent data layer independently of the HLAE overlay:

- Native TF2 bookmark JSON and folder-wide `_events.txt` reconciliation, save/load, preservation of unrelated records, conflict detection, and fallback recovery.
- Collection persistence, reference identity and ordering, duplicate handling, missing/changed source files, relinking, backup recovery, and corrupt-store handling.
- `.didx` cache serialization, event/player-state round trips, cache replacement, corrupted-cache rejection, indexing-profile compatibility, and persistent library preferences.
- Cache-backed event search across configured source roots, including text/event/player/attacker/victim/weapon/category/tick filters and paginated continuation.
- Source-scoped event catalogs, autocomplete catalog validation and network-diagnostic aggregation from cache headers.
- Parent/nested source-root identity and root-scoped event searches to prevent results from one configured game folder leaking into another.
- Persistent roots manifest, per-file indexing selection, and versioned indexing-option settings across library restarts.

Linux / macOS:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target demo_storage_tests --parallel
ctest --test-dir build/fork-feature-tests -R demo_storage_regressions --output-on-failure
```

Windows (Visual Studio):

```powershell
cmake -S tests/fork_features -B build/fork-feature-tests -A x64
cmake --build build/fork-feature-tests --config Release --target demo_storage_tests
ctest --test-dir build/fork-feature-tests -C Release -R demo_storage_regressions --output-on-failure
```

The storage test intentionally does not link the external Source network-entity parser. Its parser-backed enrichment stubs throw if called, so this suite validates persistence and library behavior rather than claiming network reconstruction coverage.

## Overlay source-extraction helper test

The bounded C++ source-extraction helpers have a small independent test covering nested braces, escaped strings, raw strings, comments, and missing or unterminated markers:

```sh
python3 tests/fork_features/scripts/overlay_source_extract_checks.py
ctest --test-dir build/fork-feature-tests -R overlay_source_extract --output-on-failure
```

## Demo playback clock tests

`DemoPlaybackClock.cpp` contains the pure client/demo time conversion math used by the engine-facing adapters in `MirvCommands.cpp`. The focused test covers tick-to-time conversion, interpolation, client/demo clock offsets, nearest-tick rounding, and composition of the conversion steps:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target demo_playback_clock_tests --parallel
ctest --test-dir build/fork-feature-tests -R demo_playback_clock_regressions --output-on-failure
```

The headless overlay test links the same production helper and calls it through the extracted engine-facing current-demo-time wrapper. This keeps the clock calculation shared rather than reproducing it in the test.

## Campath demo seek state tests

`DemoSeekState.cpp` contains the pure progression logic for asynchronous campath demo seeking. It records the starting and target ticks plus the post-seek policy, then evaluates whether a seek is pending, completed, cancelled, or timed out. Source-engine interfaces, collision reset, native seek observation, tick-marker lifecycle, and console command execution remain in `MirvCommands.cpp`.

The focused test covers forward/backward arrival, the existing backward one-tick tolerance, interrupted playback, temporarily unavailable ticks, timeout boundaries, millisecond-counter wrap-around, and state reset:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target demo_seek_state_tests --parallel
ctest --test-dir build/fork-feature-tests -R demo_seek_state_regressions --output-on-failure
```

The headless overlay harness also compiles `DemoSeekState.cpp` and exercises the helper through the real extracted campath-seek adapter.

## Camera attachment, follow and collision tests

The attachment controller is shared by legacy attachments and saved camera rigs. The
focused tests exercise the production source through a fake obstruction plane and a
mocked client-tools/renderable interface:

- `camera_interactions` checks follow/orbit/framing damping, demo-clock continuity,
  paused/repeated samples, obstruction/release, collision return, subject clearance,
  aiming ownership and final modifier safety. It compiles the extracted production
  controller functions against a deterministic trace fixture.
- `tf2_attachment_sampling` checks the production attachment sampler's render-root
  and bone-space inputs, prediction/absolute-origin differences, and safe fallback
  behavior.
- `camera_motion_core` checks camera rig attach/evaluate behavior and the collision
  guide geometry value model.

On Linux:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target camera_motion_tests --parallel
ctest --test-dir build/fork-feature-tests -R 'camera_interactions|tf2_attachment_sampling|camera_motion_core' --output-on-failure
```

The two Python-driven controller/sampler tests are registered only on Unix. They use
fake engine services; they do not replace a live TF2/TF2C attachment and collision
runtime test. The Windows Staging build compiles the production engine adapters.

## Recording, GPU capture and TF2 render-adapter tests

The recording path intentionally keeps the Source/D3D adapters at the engine boundary.
The focused regressions cover the important CPU-testable contracts:

- `gpu_capture_device` extracts the production GPU-backend initialization probe and
  checks render-surface device discovery, D3D9Ex rejection/fallback and COM reference
  ownership. It does not create a real D3D9Ex/D3D11 device.
- `recording_outputs` checks the production policy for the complementary base pass,
  optional reference output, isolated TF2 passes, recording/console gates and reset.
- `recording_fastpath` checks the production packed-frame conversion and FFmpeg pipe
  write path, including pending/partial/zero-byte writes.
- `sampler_backend_equivalence` compares the production CPU sampler's scalar and
  SSE2 paths and validates the timing-report formatting. The GPU schedule shares the
  same sampler integration, but this is not a GPU pixel/hardware test.
- `tf2_native_render` exercises the production TF2 pass adapter and native POV
  observer code with mocked engine/render services: callback dispatch, pass grouping,
  matte/depth state, nested/queued rendering and observer-field restoration.
- `scene_capture_stage` checks that the production TF2 frame-stage hook captures
  after natural rendering, compiling both non-`_WIN64` and `_WIN64` source branches.
  This host-compiler fixture exercises preprocessor variants; it is not a native
  32-bit binary. The Win32 Staging build is the actual 32-bit compilation check.
- `scripts/recording_resolution.py` checks the shared custom-mode planner, aspect-fit
  preview geometry and capture/backbuffer dimension validation.

On Linux:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
ctest --test-dir build/fork-feature-tests -R 'gpu_capture_device|recording_outputs|recording_fastpath|sampler_backend_equivalence|tf2_native_render|scene_capture_stage' --output-on-failure
python3 tests/fork_features/scripts/recording_resolution.py
```

The camera regression workflow runs these focused tests automatically when recording,
GPU, resolution or TF2 render-adapter paths change. The Windows Staging build compiles
the production Source/D3D adapters, but the Linux fakes do not validate real device
loss, driver-specific shared-texture behavior, pixel output, window-manager behavior
or a live TF2/TF2C capture. Those remain local runtime checks.


## TF2 / TF2 Classified compatibility limits

Do not treat the shared SourceSdkVer_TF2 / SourceSdkVer_TF2Classified routing
as a blanket support statement. The production adapters make per-interface and
per-feature checks:

- Native render passes use Source SDK 2013 interfaces and install their client-side
  pass hook only when the client exports VClient017. Model/render interfaces are
  separately obtained as VEngineModel016 and VEngineRenderView014.
- Native POV spectating probes VEngineClient013, 014 and 015; it relies on the
  expected GetViewAngles slot and observer receive-table properties.
- Flex/eye hooks rely on VStudioRender025, VEngineModel016 and fixed
  IStudioRender/IClientRenderable virtual slots. Win32 and x64 use different
  function-pointer calling conventions.
- The live-effect cvar guard used during cached-scene preview is specifically
  _WIN64 + TF2 only; it returns false for TF2 Classified and Win32.
- TF2 bone capture resolves C_BaseAnimating::RecordBones from the client DLL
  and hooks it when recording begins. TF2 has separate Win32/x64 signatures;
  Classified has a separate x64-style signature. A missing signature or failed
  Detours transaction leaves the optional capture hook inactive and is reported.
- Global mirv_timescale is narrower still: exact TF2 engine.dll fingerprints
  only. See doc/CINEMATIC_TIMESCALE.md for the three listed binaries and the
  requirement to run image verification against the actual DLL. The CI test
  without Valve binaries checks table consistency only.

The Windows Staging build uses both the Win32 and x64 presets. The Linux
tf2_native_render harness is x64-shaped; scene_capture_stage compiles both
preprocessor branches but does not make a native 32-bit executable. Build
coverage does not establish live game compatibility: no TF2 or TF2 Classified
runtime matrix is claimed by these tests, and game-version detection/forced
-afxGame selection does not validate arbitrary engine/client builds.

## Parser-backed TF2 Demo EntityState test

`native/demo_entity_state.cpp` generates tiny Source demos in its temporary directory using the same pinned `tf-demo-parser-cpp` library used by HLAE. It exercises both the production `DemoTimeline::EnrichEntityState` / `EntityStateCollector` pass and the complete `DemoTimeline::Read` pipeline. Network fixtures cover a `CTFPlayer` condition-bit transition (shield charge), a projectile deflection-counter transition, and a Medic dying with a full-charge standard Medigun. A further two-player fixture emits real `SVC_GameEventList` / `SVC_GameEvent` messages alongside PacketEntities updates for grounded → airborne → landed player state. It verifies airshot classification for a distinct enemy rocket direct hit, exclusion of self-damage and a hit after landing, plus headshot/backstab/shield-charge/Boots-stomp death classification and Cleaver exclusion from special kills. Full-read cases also assert that `object_deflected` and `medic_death` each remain one native result with their corroborating network reconstruction fields attached. The Medigun fixture includes both server classes and their static instance baselines; the tests do not use prebuilt `Event` records for these paths.

The target deliberately links the real parser; it does not use the enrichment stubs from `native/demo_storage.cpp`. To run it alone:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target demo_entity_state_parser_tests --parallel
ctest --test-dir build/fork-feature-tests -R demo_entity_state_parser_regressions --output-on-failure
```

These fixtures cover the listed synthetic cases, not every TF2 weapon, custom-kill code, game build, or server send-table variation. Geometry-derived direct-hit airshots are also guarded against missing/self attacker identity; the synthetic native-event case verifies the corresponding enemy/self/grounded distinction. Live TF2/TF2C recordings are still needed to validate real-world coverage and unusual demo layouts.

## Campath world-label layout tests

`CampathLabelLayout.cpp` contains the CPU-only world-space label slot allocator used by `CampathDrawer.cpp`. Its focused regression test compiles the production helper directly and checks stacked labels, adjacent-cell occupancy, separated positions, base offsets, invalid inputs, reset behavior, and exhaustion of all 64 three-row slots:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target campath_label_layout_tests --parallel
ctest --test-dir build/fork-feature-tests -R campath_label_layout_regressions --output-on-failure
```

The headless overlay harness also links `CampathLabelLayout.cpp` as a separate production source file, so its world-label interaction checks exercise the same implementation used by the renderer.

## Cinematic project persistence and baking tests

\`camera_project_transitions\` runs \`scripts/camera_project.py\`, which includes the exact production \`AfxHookSource/CinematicProject.inl\` in an isolated Source/overlay fixture. It tests version-11 round-trip, legacy version-10 and version-9 loading, persisted camera/path/clip/modifier/tick-marker/timebase data, malformed and truncated-file rejection without partial live-state replacement, refusal to overwrite an existing project when a custom aim source cannot be serialized, and individual-camera/campath/whole-sequence baking. It also checks preview/evaluation state restoration and mixed camera/path transitions. The test deliberately supplies fake engine services at the edges; project serialization, validation, commit and bake implementation are the production inl.

Run it on Linux/macOS:

\`\`\`sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
ctest --test-dir build/fork-feature-tests -R camera_project_transitions --output-on-failure
\`\`\`

The test is registered on Unix. The Windows Staging build compiles \`CinematicProject.inl\` as part of \`MirvCam.cpp\`, but does not run the Python fixture.

## Scene Cache, pose capture and frame-stage tests

`scene_cache_tests` builds the production `shared/SceneCache.h` implementation against `AfxMath.cpp`; CTest registers it as `scene_cache_core`. It covers bounded payload accounting and oldest-frame eviction, immutable model/pose sharing, stable entity/owner identity, missing/gapped samples, backward-seek reset, time/transform interpolation, invalid pose rejection and cached drawing geometry.

On Unix, CTest also registers two Source-adapter checks. `scene_pose_native` (`scripts/scene_pose.py`) compiles the actual TF2 pose-capture and render-submission source regions against fake engine interfaces. It covers copied bone/model data, model/brush metadata, transform preparation, queued render resource ownership and retirement, queue bounds, and failure cleanup. `scene_capture_stage` (`scripts/scene_capture_stage.py`) compiles the actual TF2 frame-stage hook for x86 and x64 fixtures and verifies that capture occurs after natural engine rendering, not before Source has prepared its bone poses. Related camera tests cover sampling cached camera frames during evaluation and preview.

Run the CPU cache test on Linux/macOS or Windows:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target scene_cache_tests --parallel
ctest --test-dir build/fork-feature-tests -R scene_cache_core --output-on-failure
```

Run all three focused Scene Cache tests on Unix:

```sh
ctest --test-dir build/fork-feature-tests -R "scene_cache_core|scene_pose_native|scene_capture_stage" --output-on-failure
```

`scene_cache_core` validates the CPU history/cache; `scene_pose_native` and `scene_capture_stage` validate separate Source integration boundaries. They are complementary and do not claim live in-game TF2/TF2C runtime coverage.

## Headless overlay interaction tests

`scripts/overlay_interactions.py` exercises the actual Sequencer and overlay interaction code with Dear ImGui and fake engine services. It still extracts bounded legacy camera/engine source regions to assemble a generated CameraOverlay fixture, but it compiles instrumented copies of `CameraOverlayDemoLibrary.cpp`, `CameraOverlaySequencer.cpp`, `CameraOverlayRecording.cpp`, `CameraOverlayPlayerRepairTrack.cpp`, `CameraOverlayWorkRangeTrack.cpp`, `CameraOverlayCommandMarkerTrack.cpp`, and `CameraOverlayDemoEventTrack.cpp` as separate source files and links them with that fixture. The fixture uses `GetSequencerTimeline()` and passes the normal `DemoLibraryOverlayContext` to automatic indexing. It also compiles the production `CampathLabelLayout.cpp` helper separately instead of copying the old layout block from `CampathDrawer.cpp`. The recording-module UI checks exercise log display/clear and sampler/custom profile editing through the existing profile registry. The PlayerRepair-row checks exercise original-sample markers, exact range dragging, blocked/ready status presentation, and readiness-cache invalidation when sample history or the maximum bridge setting changes. The Work range-row checks exercise both endpoint handles, minimum separation, and read-only behavior while key times are locked. The Commands row checks selected-marker dragging, exact-tick context menus, and cancellation on demo changes. The Demo Events row checks nearest overlapping-marker hover, exact-tick right-click context, empty-timeline context ticks, and lead-in seeking.

The workflow pins Dear ImGui to `v1.89.9-docking`. A local run can use:

```sh
git clone --depth 1 --branch v1.89.9-docking https://github.com/ocornut/imgui.git /tmp/imgui-docking
python3 tests/fork_features/scripts/overlay_interactions.py --imgui-dir /tmp/imgui-docking --build-dir /tmp/hlae-overlay-tests
```

Add `--sanitize` to compile the headless executable with AddressSanitizer and UndefinedBehaviorSanitizer where supported.

The harness also checks the Studio/Sequencer/Graph/Inspector dock layout, the
shared Inspector window and Path/Keyframe/Camera/Command/Clip/Adjustment/Effect context
switching, camera inspector section persistence and empty-selection behavior, and the Campath
section-tab preference round trip.

The interaction driver records each ordinary control's ImGui ID and verifies that the exact
item under test receives the simulated click; a missed click fails immediately with the target
rectangle, hover/active state, active/hovered IDs and hovered window. Neo Sequencer group
disclosure arrows are separate ImGui items with private generated IDs, distinct from their
group-label items, so the harness clicks their dedicated arrow hitboxes and verifies the
group's open state changes rather than attributing the label ID to the arrow.
The shared camera-effect regression uses the real Studio > Editor > Effects tab rather than a
second floating test window, so it cannot accidentally cover the Inspector it is testing.
The sequence-adjustment regression likewise uses the real HLAE Sequencer > Sequence adjustments
tab, rather than drawing an auxiliary window after the Inspector has already been rendered.
The camera-clip regression uses the real Sequencer > Camera clips panel and the separate
HLAE Inspector > Clip context; after recreating a shared effect it reselects the clip in that
production list before relinking, then returns to the real Cameras editor and Camera Inspector tab before camera-only actions. The clip-effect conversion and unlink actions are laid out on separate rows to keep both clickable within the Inspector's narrow second table column. It does not stack both panels in an artificial test window.
The overlay harness covers UI interactions and selected camera/engine adapters. Its stubs for `DemoTimeline::EnrichEntityState` and `DemoTimeline::EnrichNetworkEventContext` are deliberate; real TF2/TF2C network reconstruction requires separate parser-backed tests and demo fixtures.

## Test scope

The headless overlay harness still uses bounded source extraction for selected legacy CameraOverlay and engine-integration regions. It also compiles the production `CameraOverlayDemoLibrary.cpp` and `CameraOverlaySequencer.cpp` modules as separate translation units, and links the production `CampathLabelLayout.cpp` helper. This preserves the existing interaction assertions without exposing unrelated private engine state solely for testing.

The extracted modules and deliberately retained overlay integration regions are summarized in [Fork development architecture](../../FORK_DEVELOPMENT.md#overlay-test-architecture).

The standalone C++ executables and Python-driven tests are complementary. Automated/headless coverage does not replace a full Windows HLAE Staging build or real TF2/TF2C runtime checks. After production modules are moved or renamed, update CMake source lists, workflow commands/path filters, script imports, and this README together.
### Additional self-contained recording regressions

The full Unix CTest suite also runs these previously standalone production-source
fixtures:

- `capture_lifetime` checks the production D3D readback pool's COM ownership and
  surface reuse across repeated takes; it uses fake D3D9 surfaces, not a real device.
- `ffmpeg_diagnostics` checks FFmpeg shutdown/draining, late stderr/exit-code
  collection, idempotent close and bounded thread-safe recording-log snapshots.
- `image_matte` checks production image-matte output for BGR/BGRA inputs, straight
  alpha edge reconstruction, opaque-green preservation, mismatch rejection and
  concurrent transform use.
- `nvenc_color_alpha` checks the production output-graph/routing decisions and
  verifies frame count/alpha levels through a CPU H.264 substitute. It does not
  require an NVIDIA GPU or claim NVENC driver validation; CI installs FFmpeg/ffprobe.
- `player_holdout` exercises production stencil holdout policy, late occluders,
  alpha-test gaps, glass/depth rules and D3D state restoration through a fake device.
- `recorder_sound` exercises the production recorder sound-mute hook and factory/
  vtable resolver against a fake `IEngineSoundClient003` ABI. Supplying
  `--engine-dir` additionally checks actual installed engine binaries, but CI does
  not have Valve binaries.
- `recording_profile_persistence` round-trips the production recording profile
  registry/default route/selection across fresh processes and checks malformed,
  missing-reference and cycle rejection.

Run these individually with CTest names or include them in the full CTest run.
`scripts/stock_bake.py` is intentionally separate: it requires a caller-supplied
classic XML bake fixture and a historical HLAE Git ref, neither of which is stored
in this repository. It is a fixture-dependent compatibility comparison, not an
omitted self-contained regression gate.

## Complete automated CTest suite

The focused CI workflow also runs the whole registered Unix CTest suite, not just
the feature-specific filters above. This includes the camera math/core, Sequencer
core, Scene Cache core, Demo Library storage and parser-backed event tests, native
camera/recording fake-engine tests, Scene Cache pose capture, overlay input,
dense-path drawing, Campath visualization and the standalone clock/seek/layout
helpers.

On Linux:

```sh
cmake -S tests/fork_features -B build/fork-feature-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/fork-feature-tests --target cinematic_tests sequencer_tests scene_cache_tests demo_storage_tests demo_entity_state_parser_tests campath_label_layout_tests demo_playback_clock_tests demo_seek_state_tests camera_motion_tests campath_visualization_tests --parallel
ctest --test-dir build/fork-feature-tests --output-on-failure
```

On Windows, the Staging build is followed by all portable native C++ CTests:
`camera_core`, `sequencer_core`, `scene_cache_core`, Demo Library storage,
the parser-backed event test, label layout, playback clock, seek state,
`camera_motion_core` and Campath visualization. Python-driven fake-engine tests
are Unix-only; Windows Staging compiles the real production Source adapters.
The optional `camera_overlay_gui` CTest is available when
`AFX_IMGUI_SOURCE_DIR` is supplied, while the regular headless overlay harness is
run directly by the camera regression workflow.



The Unix `sampler_backend_equivalence` CTest invokes `scripts/sampler_backends.py`, which
compiles the real `native/sampler.cpp` and `EasySampler.cpp` against copied production
sampler sources. Its only source adaptation is removing two MSVC-qualified member
override spellings so GCC can compile them. It compares randomized scalar/SIMD
kernel output, temporal sampling frame counts across image formats/exposure modes,
CPU emulation against the GPU schedule, FIFO ordering and recording timing/log
reporting. The MSVC CMake project builds the same source as native `sampler_core`.
Neither path executes a GPU shader or validates a real driver.



The native CMake test project explicitly undefines `NDEBUG` for test targets in
both Release and Debug configurations. This is intentional: older focused tests
use `assert(expression)` for both the assertion and the state-changing operation
under test. Without `/UNDEBUG` (MSVC) or `-UNDEBUG` (GCC/Clang), a Release CTest
would compile those operations away and could crash or report a meaningless pass.


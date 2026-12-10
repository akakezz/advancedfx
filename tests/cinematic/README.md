# Cinematic and Demo Library tests

This directory contains focused regression tests for the cinematic camera, Sequencer, scene cache, recording pipeline, and TF2 Demo Library.

## Demo Library persistence tests

The `demo_storage_tests` target tests the persistent data layer independently of the HLAE overlay:

- Native TF2 bookmark JSON and folder-wide `_events.txt` reconciliation, save/load, preservation of unrelated records, conflict detection, and fallback recovery.
- Collection persistence, reference identity and ordering, duplicate handling, missing/changed source files, relinking, backup recovery, and corrupt-store handling.
- `.didx` cache serialization, event/player-state round trips, cache replacement, corrupted-cache rejection, indexing-profile compatibility, and persistent library preferences.
- Parent/nested source-root identity and root-scoped event searches to prevent results from one configured game folder leaking into another.

Linux / macOS:

```sh
cmake -S tests/cinematic -B build/cinematic-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/cinematic-tests --target demo_storage_tests --parallel
ctest --test-dir build/cinematic-tests -R demo_storage_regressions --output-on-failure
```

Windows (Visual Studio):

```powershell
cmake -S tests/cinematic -B build/cinematic-tests -A x64
cmake --build build/cinematic-tests --config Release --target demo_storage_tests
ctest --test-dir build/cinematic-tests -C Release -R demo_storage_regressions --output-on-failure
```

The storage test intentionally does not link the external Source network-entity parser. Its parser-backed enrichment stubs throw if called, so this suite validates persistence and library behavior rather than claiming network reconstruction coverage.

## Overlay source-extraction helper test

The bounded C++ source-extraction helpers have a small independent test covering nested braces, escaped strings, raw strings, comments, and missing or unterminated markers:

```sh
python3 tests/cinematic/test_overlay_source_extract.py
ctest --test-dir build/cinematic-tests -R overlay_source_extract --output-on-failure
```

## Headless overlay interaction tests

`test_overlay.py` exercises the actual Sequencer and overlay interaction code with Dear ImGui and fake engine services. It still extracts bounded camera/engine source regions and assembles a generated test translation unit. The standalone production module `CameraOverlayDemoLibrary.cpp` is appended to that generated translation unit before ImGui instrumentation, so the current 48,923 interaction assertions continue to cover its real implementation. The production Windows/CMake build compiles the module as an independent translation unit; the next test-architecture step is to make the headless harness compile and link it separately too.

The workflow pins Dear ImGui to `v1.89.9-docking`. A local run can use:

```sh
git clone --depth 1 --branch v1.89.9-docking https://github.com/ocornut/imgui.git /tmp/imgui-docking
python3 tests/cinematic/test_overlay.py --imgui-dir /tmp/imgui-docking --build-dir /tmp/hlae-overlay-tests
```

Add `--sanitize` to compile the headless executable with AddressSanitizer and UndefinedBehaviorSanitizer where supported.

The overlay harness covers UI interactions and selected camera/engine adapters. Its stubs for `DemoTimeline::EnrichEntityState` and `DemoTimeline::EnrichNetworkEventContext` are deliberate; real TF2/TF2C network reconstruction requires separate parser-backed tests and demo fixtures.

## Test scope

The old `CameraOverlayDemoLibrary.inl` has been removed; `CameraOverlayDemoLibrary.cpp` is the sole production implementation. The current headless harness still combines that source with extracted CameraOverlay code, so it does not yet validate the module's separate-translation-unit boundary. That is the first target of the test-architecture continuation.

The standalone C++ executables and Python-driven tests are complementary. A passing headless test suite is not a substitute for:

- A full Windows HLAE Staging build.
- Opening existing TF2 and TF2C demos and checking their indexed data.
- Validating native bookmark synchronization against real game-produced files.
- Capturing and previewing a real scene in the game.

When adding or restructuring a production module, keep its focused test target independent where practical, and make sure every new translation unit is included in all manually assembled test compiler commands as well as the production and CMake test source lists.

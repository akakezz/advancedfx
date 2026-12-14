# Fork maintainability work

## Goal and scope

The goal is to make this fork easier to understand, maintain, test, and extend. That means giving related code clear ownership, separating responsibilities when they have useful independent boundaries, fixing structural problems that make future changes brittle, and keeping the architecture and test documentation accurate.

The cleanup scope is the fork's own or substantially extended features—Cinematic Camera, Sequencer, Scene Cache, Demo Library/bookmarks/collections, TF2 recording and capture—and the narrow inherited HLAE interfaces those features require. This is not a general cleanup of all HLAE. Large files are candidates for inspection, not automatic splitting targets.

The fork is maintained independently from its HLAE foundation; routine upstream synchronization is not a requirement. Preserve upstream attribution, credits, dependency licenses, and provenance.

## Current status

The first cleanup pass is complete. It established dedicated persistence and parser-backed regression coverage, extracted the Demo Library UI and Sequencer ownership into separate production modules, separated several reusable camera/playback helpers, reviewed the major fork-owned architecture boundaries, expanded CI, and completed the available build and runtime verification.

The second pass has completed its production-code audit. The recording log/profile editor and four narrow Sequencer timeline rows (PlayerRepair, Work range, Command markers, and Demo Events) are separate production modules with headless interaction coverage. The remaining Scene Cache capture/preview lifecycle, camera clip/modifier editors, and wider PlayerRepair workflow were reviewed and deliberately retained with their existing owners because extraction would duplicate state or widen engine/render interfaces.

The PlayerRepair timeline row is extracted in `CameraOverlayPlayerRepairTrack.cpp/.h`. It owns the row's drag gesture and cached readiness reports; the editor retains the selected range/tick and the wider collection, file-picker, and playback-comparison workflow. The headless harness compiles the production module separately and preserves its drag-selection and readiness-state assertions. Linux run #441 passed both jobs, including the complete Unix CTest suite and headless overlay interaction harness. Windows run #236 passed Staging builds and portable C++ tests for the production extraction.

The Work range timeline row is extracted in `CameraOverlayWorkRangeTrack.cpp/.h`. It owns the In/Out drag gesture; the Sequencer retains the selected ticks and computes editability from transport/key-time state. Its interaction test covers both handles, minimum separation, and the locked-key-times case. Windows run #237 passed the Win32/x64 Staging builds and portable C++ tests for the production extraction. The Linux fixture initially found overlapping endpoint hit targets, which were widened; a later review then found that the test restored a zoomed-in view left by PlayerRepair testing instead of the full-demo view. That fixture now explicitly restores zoom 1 / offset 0 and checks that tick 300 is visible.

The Command marker row is extracted in `CameraOverlayCommandMarkerTrack.cpp/.h`. It owns marker drawing, selected-marker dragging and cancellation; the Sequencer continues to own the marker collection and selection/context references. A Linux-only reference binding mismatch was corrected by using the exact `unsigned long long` ID type exposed by `CommandSystem::TickMarker::Id`.

The Demo Events row is extracted in `CameraOverlayDemoEventTrack.cpp/.h`. It receives the indexed event list, the filtered event indices, and references to the Sequencer's selection/context state. It owns marker rendering and nearest left/right-click handling; event indexing and filtering remain in `CameraOverlaySequencer.cpp`. The pointer tick is read only after the Demo Events timeline has been opened, so it uses that row's ruler transform.

The production audit is complete. Linux camera regression run #463 (`49099948667`) passed both jobs on branch commit `3bfa0ffe`, including the full 30-test Unix CTest suite, overlay source-extraction checks, and the headless interaction harness for all extracted rows. Windows Release run #244 (`49097114251`) passed the Win32/x64 Staging builds and portable native C++ tests for production commit `6832ebe`; a comparison from that commit to the current head shows only documentation and the Python interaction fixture changed after that build.

## Remaining production-code audit

The remaining CameraOverlay responsibilities have been reviewed after the recording panel and four narrow Sequencer rows were separated. The small Scene Cache coverage row stays beside its guarded cache access; capture, preview sampling, cache snapshots, and device/render readiness share the same owner and recursive mutex. The camera clip and modifier editors stay with camera/sequence evaluation, undo/edit state, and preview transitions. The wider PlayerRepair editor stays with its demo binding, collection, file dialogs, comparison seeks, and Source-facing diagnostic workflow.

Do not split those sections merely to reduce `CameraOverlay.cpp`. Reopen the decision only when a value-owned input/output contract can be introduced without widening public APIs, duplicating state, or crossing the Source/render thread boundary. The repository/test-layout phase is now implemented: every test path, Python import, CMake source, workflow path filter, and documentation command was inventoried and updated as part of the move.

Keep Source ABI callbacks, render/device resources, and stateful controllers with their current engine owners unless a genuinely narrower interface can be introduced without duplicating ownership or widening public APIs.

## Deliberate architecture boundaries

The existing architecture review records why several areas remain together:

- Scene Cache data and CPU sampling stay in the cache module; Source capture/submission and overlay/device lifecycle remain at their respective engine boundaries.
- Cinematic project persistence stays beside the camera state it serializes and the bake/evaluation operations it invokes.
- Camera attachment/follow/collision remains a shared stateful engine-backed controller rather than being fragmented into isolated math files.
- Recording, GPU capture, render passes, and stream scheduling retain their device-, thread-, and ABI-sensitive owners.
- Native seek observation and PlayerRepair engine integration remain at the Source boundary.
- The render-cache manager remains with GUI/device ownership and is tested through the existing fake-D3D harness.

These are reviewed decisions, not permanent prohibitions. Revisit them when a concrete change provides a smaller interface, clearer ownership, or materially better testing.

## Documentation policy

Keep only documents that serve an ongoing purpose:

- This file is the concise cleanup scope, current status, and next-work plan.
- `FORK_FEATURE_ARCHITECTURE_AUDIT.md` is the decision record for production ownership boundaries and deliberate no-split decisions.
- `OVERLAY_TEST_ARCHITECTURE.md` describes the headless overlay harness, its production seams, and its limits.
- `tests/fork_features/README.md` is the maintained developer reference for test targets, commands, and coverage boundaries.

Do not keep a chronological implementation diary or completed extraction recipe once the durable decisions have been moved into the appropriate reference. Git history preserves the detailed sequence of changes. Update or replace stale documents rather than appending another status note.

## Final phase: repository and test layout

The test suite is now organized by implementation type: `native/` contains standalone C++ test sources, `scripts/` contains Python-driven production-source harnesses and their local parser helper, `support/` contains shared test headers, and `benchmarks/` contains ad hoc performance programs. Test filenames use descriptive names without the repetitive `test_` prefix.

The relocation updated the CMake targets, CI path filters and commands, Python source-root discovery and cross-script references, and this developer guide. The reorganization preserves CTest target names and test behavior; it does not alter production code or test assertions.

## Verification baseline

The completed first pass was verified with:

- Linux camera regression workflow run #431 (run ID `48966168531`): both jobs passed; all 30 registered Unix CTests passed, along with source-extraction checks and the headless Sequencer/Bezier overlay interaction harness.
- Windows Release workflow run #233: full Win32 and x64 Staging builds passed, along with all portable native C++ CTests.
- User runtime testing on 2026-12-12: TF2/TF2C demo and Demo Library workflows, native bookmark synchronization, real Scene Cache capture/preview, GPU/device behavior, and window-resolution checks behaved as expected.

**Compatibility report corrected:** the previously reported failure to activate older `.hlae` projects on `feature/code-cleanup` was traced to the associated demo files having been moved from the locations saved in the projects. The user restored the expected demo location, recompiled the cleanup branch, and confirmed that the older projects then worked there. This is a demo-session identity/path mismatch, not an established cleanup-branch compatibility regression. Do not retain it as an accepted branch limitation.

These results are the first-pass baseline, not a substitute for re-running relevant tests after new production changes.

### Second-pass validation status

- Recording UI extraction: Linux camera regression run #437 passed both jobs, including the full registered Unix CTest suite and headless overlay interaction harness. Windows Release run #235 passed the Win32 and x64 Staging builds and portable native C++ tests.
- PlayerRepair timeline extraction: Linux run #441 (`49086074200`) passed both jobs, including all registered Unix CTests and the headless overlay interaction harness. Windows run #236 (`49012897177`) passed the Win32/x64 Staging builds and portable native C++ tests.
- Work range, command-marker, and Demo Events rows: Windows run #237 (`49086519797`) passed the Win32/x64 Staging builds and portable C++ tests for the Work range/command-marker production files. Linux run #454 (`49096602605`) passed the full 30-test CTest suite and overlay-source extraction check, then failed a later camera-clip drag assertion because the fixture had restored a zoomed-in viewport left by the PlayerRepair interaction. The command-marker reference-type compiler error seen on the preceding revision was fixed in commit `f144d78`. The fixture now explicitly restores the full-demo viewport before the camera-clip assertions.
- Current combined validation: Linux run #463 (`49099948667`) passed both jobs on commit `3bfa0ffe`. Windows run #244 (`49097114251`) passed Staging builds and portable C++ tests on commit `6832ebe`. No production source changed after the Windows build; later commits refined only the headless camera-clip/playhead interaction fixture and documentation.

## Change and branch discipline

- Keep structural changes focused and separately reviewable.
- Preserve persisted formats, user preferences, and existing behavior unless an intentional change is explicitly scoped and tested.
- Do not remove useful test assertions before equivalent or stronger production-backed coverage exists.
- Avoid unrelated inherited-HLAE cleanup and third-party refactoring.
- Keep `feature/code-cleanup` isolated from `feature/cinematic-campath`.
- Do not create a pull request or merge this branch without the user's explicit approval.

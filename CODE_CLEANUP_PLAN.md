# Fork maintainability work

## Goal and scope

The goal is to make this fork easier to understand, maintain, test, and extend. That means giving related code clear ownership, separating responsibilities when they have useful independent boundaries, fixing structural problems that make future changes brittle, and keeping the architecture and test documentation accurate.

The cleanup scope is the fork's own or substantially extended features—Cinematic Camera, Sequencer, Scene Cache, Demo Library/bookmarks/collections, TF2 recording and capture—and the narrow inherited HLAE interfaces those features require. This is not a general cleanup of all HLAE. Large files are candidates for inspection, not automatic splitting targets.

The fork is maintained independently from its HLAE foundation; routine upstream synchronization is not a requirement. Preserve upstream attribution, credits, dependency licenses, and provenance.

## Current status

The first cleanup pass is complete. It established dedicated persistence and parser-backed regression coverage, extracted the Demo Library UI and Sequencer ownership into separate production modules, separated several reusable camera/playback helpers, reviewed the major fork-owned architecture boundaries, expanded CI, and completed the available build and runtime verification.

The second pass is auditing the remaining camera-editor implementation in `AfxHookSource/CameraOverlay.cpp`. The recording log/profile editor is extracted in `CameraOverlayRecording.cpp/.h`; its profile editor receives capture FPS explicitly and uses the existing recording registry. The headless harness compiles that production module separately. Linux regression run #437 passed, and Windows Staging run #235 passed the Win32/x64 builds and portable C++ tests for the same production source revision.

The PlayerRepair timeline row is extracted in `CameraOverlayPlayerRepairTrack.cpp/.h`. It owns the row's drag gesture and cached readiness reports; the editor retains the selected range/tick and the wider collection, file-picker, and playback-comparison workflow. The headless harness compiles the production module separately and preserves its drag-selection and readiness-state assertions. Linux run #441 passed both jobs, including the complete Unix CTest suite and headless overlay interaction harness. Windows run #236 passed Staging builds and portable C++ tests for the production extraction.

The Work range timeline row is now extracted in `CameraOverlayWorkRangeTrack.cpp/.h`. It owns only the In/Out drag gesture; the Sequencer retains the selected ticks and computes editability from transport/key-time state. The headless harness tests both handle drags, minimum separation, and the locked-key-times case. Linux runs #442 and #443 and Windows run #237 are validating this work; #443 uses a widened tick interval in the fixture so its two handle hit areas remain distinct.

The next audit returns to the remaining camera-editor and Scene Cache integration responsibilities. Continue extracting only boundaries with independent ownership and production-backed coverage; do not split the broader PlayerRepair editor or Scene Cache lifecycle merely because those sections are large.

## Next production-code pass: remaining CameraOverlay

Before changing code:

1. Inventory the remaining functions and state by responsibility, including camera editing, Scene Cache integration, preview, capture lifecycle, and engine-facing callbacks.
2. Trace ownership, callers, dependencies, synchronization, thread affinity, and destruction order for each candidate.
3. Identify concrete maintainability or testability problems. Do not extract a panel or helper merely because it is large.
4. For each justified change, add or extend tests that exercise the production implementation, update the relevant build/test source lists, and document the resulting ownership boundary.
5. Re-run the relevant regression gates and review the complete diff before considering the pass complete.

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
- `tests/cinematic/README.md` is the maintained developer reference for test targets, commands, and coverage boundaries.

Do not keep a chronological implementation diary or completed extraction recipe once the durable decisions have been moved into the appropriate reference. Git history preserves the detailed sequence of changes. Update or replace stale documents rather than appending another status note.

## Deferred final phase: repository and test layout

After the fork-specific production cleanup is complete, review the repository's source and test directory organization as a separate phase. In particular, reconsider the current concentration of test files under `tests/cinematic` and the repeated `test_` filename prefix.

That phase should group tests and fixtures by domain or test type, use names that make their purpose discoverable, and place shared fixture/support code deliberately. Move or rename files only after inventorying every CMake target, workflow command/path filter, script import, and documentation reference. Keep the reorganization behavior-neutral and independently reviewable; do not mix it into the remaining production-code audit.

## Verification baseline

The completed first pass was verified with:

- Linux camera regression workflow run #431 (run ID `48966168531`): both jobs passed; all 30 registered Unix CTests passed, along with source-extraction checks and the headless Sequencer/Bezier overlay interaction harness.
- Windows Release workflow run #233: full Win32 and x64 Staging builds passed, along with all portable native C++ CTests.
- User runtime testing on 2026-12-12: TF2/TF2C demo and Demo Library workflows, native bookmark synchronization, real Scene Cache capture/preview, GPU/device behavior, and window-resolution checks behaved as expected.

**Compatibility report corrected:** the previously reported failure to activate older `.hlae` projects on `feature/code-cleanup` was traced to the associated demo files having been moved from the locations saved in the projects. The user restored the expected demo location, recompiled the cleanup branch, and confirmed that the older projects then worked there. This is a demo-session identity/path mismatch, not an established cleanup-branch compatibility regression. Do not retain it as an accepted branch limitation.

These results are the first-pass baseline, not a substitute for re-running relevant tests after new production changes.

### Second-pass validation status

- Recording UI extraction: Linux camera regression run #437 passed both jobs, including the full registered Unix CTest suite and headless overlay interaction harness. Windows Release run #235 passed the Win32 and x64 Staging builds and portable native C++ tests. Its production-source revision includes the recording module; the subsequent commit only adjusted a headless-test render-frame step.
- PlayerRepair timeline extraction: Linux camera regression run #441 (`49086074200`) passed both jobs for commit `4c315f5`, including all registered Unix CTests and the headless overlay interaction test. Windows Release run #236 (`49012897177`) passed the Win32/x64 Staging builds and portable C++ tests for commit `dcd29a4`, which contains the same production PlayerRepair module.
- Work range timeline extraction: Windows Release run #237 (`49086519797`) is building commit `e55b713`. Linux run #442 (`49086519803`) tests the original interaction fixture; Linux run #443 (`49086635403`) tests the follow-up fixture with wider handle spacing. Both Linux runs were still in progress when this plan was updated.

## Change and branch discipline

- Keep structural changes focused and separately reviewable.
- Preserve persisted formats, user preferences, and existing behavior unless an intentional change is explicitly scoped and tested.
- Do not remove useful test assertions before equivalent or stronger production-backed coverage exists.
- Avoid unrelated inherited-HLAE cleanup and third-party refactoring.
- Keep `feature/code-cleanup` isolated from `feature/cinematic-campath`.
- Do not create a pull request or merge this branch without the user's explicit approval.

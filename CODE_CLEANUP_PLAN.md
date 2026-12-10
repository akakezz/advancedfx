# Code cleanup plan

## Baseline

- Repository: `akakezz/advancedfx`
- Working branch: `feature/code-cleanup`
- Base branch: `feature/cinematic-campath`
- Base commit: `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7`
- Scope: maintainability and regression safety for the cinematic camera, Demo Library, bookmarks, collections, and their tests.

This branch is intentionally isolated from the feature branch. The first user-facing test handoff should happen only after the stages below have been implemented and verified to the extent available in CI and build environments.

## Non-negotiable compatibility rules

1. Do not invalidate or silently rewrite existing `.didx` cache files.
2. Preserve TF2 per-demo bookmark JSON and folder-wide `_events.txt` data, including non-bookmark records and records belonging to other demos.
3. Preserve `collections.dat` data and keep collection storage separate from indexed demo caches.
4. Keep source folder identity and demo paths meaningful; do not flatten TF2 and TF2C libraries together.
5. Do not change camera interpolation, collision, attachment, or timeline algorithms as part of cosmetic refactoring.
6. Keep production behavior and user-facing preferences intact. Any intentional behavior change needs its own explanation and regression coverage.
7. Keep existing useful tests until an equivalent or stronger replacement is running.

## Stages and acceptance gates

### Stage 1 — Testing foundation

- Add isolated tests for collection persistence, collection operations, reference identity, duplicate handling, missing/changed source detection, and relinking.
- Add isolated tests for native bookmark loading, saving, non-bookmark preservation, multi-demo master-list preservation, conflict detection, and recovery behavior where practical.
- Add cache round-trip/corruption tests for Demo Library persistence and persisted index options.
- Make the relevant test workflow run on this branch and trigger for the shared Demo Library sources.
- Acceptance: the new tests run in CI; failure output identifies the failing invariant rather than only reporting a generic compile failure.

### Stage 2 — Overlay test architecture

- Map the source-extraction dependencies in `test_overlay.py`.
- Replace brittle text slicing where practical with production helpers or narrow test seams.
- Keep the existing camera, Sequencer, interaction, and input assertions while moving away from one giant generated translation unit.
- Make test stubs explicit and ensure parser/network reconstruction tests are not falsely represented as covered by the overlay harness.
- Acceptance: existing UI regression coverage remains green and tests compile against clearly identified production interfaces.

### Stage 3 — CameraOverlay decomposition

- Extract cohesive Demo Library UI areas (search/indexing, bookmarks, collections/curation) from `CameraOverlay.cpp`.
- Establish explicit interfaces for state and shared actions rather than duplicating behavior or exposing broad internals.
- Only extract other overlay sections after their dependencies are understood.
- Acceptance: no user-visible behavior or persisted preference changes; camera/Sequencer regressions remain green.

### Stage 4 — Demo data layer cleanup

- Separate cache serialization from indexing/search orchestration where this can be done without changing cache semantics.
- Clarify boundaries between bookmark parsing, document reconciliation, and transactional save behavior.
- Clarify collection file I/O versus in-memory collection operations.
- Keep timeline native parsing, semantic analysis, and network entity reconstruction separated.
- Acceptance: all storage tests pass; existing data remains readable; cache format versions only change when required and explicitly migrated.

### Stage 5 — Remaining maintenance

- Review duplicated helpers, include coupling, ownership/lifetime, naming, documentation drift, and build/test organization in the relevant cinematic code.
- Avoid broad changes to unrelated upstream HLAE subsystems.
- Acceptance: each cleanup has a concrete maintenance benefit and does not merely move code without reducing coupling.

### Stage 6 — Final verification and handoff

- Run all relevant Linux regression workflows.
- Run the Windows test project and full Staging build where CI permits.
- Review branch diff for unintended format, settings, or behavior changes.
- Record which checks ran and what still requires local TF2/TF2C runtime testing.
- Acceptance: handoff notes contain exact commit, tested workflows, and unverified limitations.

## Change discipline

- Keep commits focused on one stage or one independently reviewable concern.
- Avoid combining formatting-only changes with functional edits.
- After each structural move, compare the moved implementation with its original behavior and run the narrowest relevant regression tests.
- Keep this plan and the cleanup log updated as work progresses.

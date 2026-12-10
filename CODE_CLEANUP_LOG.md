# Code cleanup log

## Initial state

- Date started: 2026-12-10
- Branch created: `feature/code-cleanup`
- Base: `feature/cinematic-campath` at `58f5ed41cdeae40e634d91f3f9a4ee8f1d541ae7`
- Initial branch creation did not modify the base branch.
- No source-code cleanup or test execution has been claimed at this point.

## Audit observations

- `AfxHookSource/CameraOverlay.cpp` is approximately 16,181 lines / 708 KB and contains several major UI areas, including Demo Library, bookmark, and collection UI.
- Demo Library core responsibilities are already distributed across `DemoTimeline.cpp`, `DemoTimelineAnalysis.cpp`, `DemoEntityState.cpp`, `DemoLibrary.cpp`, `DemoBookmarks.cpp`, and `DemoCollections.cpp`.
- Existing tests cover camera math, project persistence, recording, sampler paths, scene cache, and several UI interactions.
- A standalone test target for Demo Library cache persistence, native bookmarks, and collection storage was not found in the audited tree.
- `tests/cinematic/test_overlay.py` builds a generated translation unit from selected production source ranges and uses test stubs for the two parser-backed network-enrichment entry points. This is useful UI coverage, but it is not network parser coverage.
- The camera regression workflow currently runs on `feature/cinematic-campath`; source path filters did not include all Demo Library persistence/parser files.
- The most recent baseline camera regression run was #263, commit `58f5ed41`, and both jobs passed. This is an Ubuntu regression result, not a full Windows HLAE build or TF2 runtime test.

## Stage status

- [x] Audit and isolated cleanup branch creation.
- [ ] Stage 1 — Testing foundation.
- [ ] Stage 2 — Overlay test architecture.
- [ ] Stage 3 — CameraOverlay decomposition.
- [ ] Stage 4 — Demo data layer cleanup.
- [ ] Stage 5 — Remaining maintenance.
- [ ] Stage 6 — Final verification and handoff.

## Validation record

No new validation has been run on this branch yet. Add commit-specific CI results and exact build/test scope here.

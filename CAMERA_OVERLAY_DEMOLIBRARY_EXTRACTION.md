# CameraOverlay Demo Library module extraction

## Purpose

This document records the dependency audit and safe extraction sequence for moving the Demo Library, bookmark, and collection UI out of `CameraOverlay.cpp` into an independently compiled implementation. This is a continuation of the original cleanup plan; it is not a behavior-change proposal.

## Current boundary

- The original `CameraOverlayDemoLibrary.inl` was approximately 4,119 lines / 218 KB.
- Its implementation has now been moved to `CameraOverlayDemoLibrary.cpp`, compiled as an independent translation unit.
- The new module includes its own UI, Demo Library, bookmark/collection, filesystem, and HLAE folder dependencies and receives shared overlay state through `DemoLibraryOverlayContext`.
- `CameraOverlay.cpp` now consumes the narrow `CameraOverlayDemoLibrary.h` API. The old `.inl` is retained temporarily until the first standalone-module CI run passes, then it will be removed.
- The module owns its own Demo Library, collection store, bookmark editor state, search state, and ImGui file dialogs. These should remain owned by the extracted implementation unless a concrete reason requires moving them.

## Cross-translation-unit dependency inventory

### Private overlay state currently read or modified

The include directly references these names declared outside the include:

- `g_OverlayPaths`: overlay preferences and persisted Demo Library UI settings. Its types are `OverlayPathsSettings` and `DemoLibraryOverlaySettings`, currently declared in `CameraOverlay.cpp`.
- `g_SequencerTimeline`: current Sequencer event filters, selected tick, playback file, event lead-in, and bookmark-drag state. Its type is `SequencerTimeline`, currently declared in `CameraOverlay.cpp`.
- `g_LockKeyTimes`: camera editor lock state.
- Engine playback/demo information, now represented by two narrow context callbacks (`IsPlayingDemo` and `PlayingDemoTotalTicks`) rather than exposing the concrete `WrpVEngineClient` type.

The UI's own state remains internal to the Demo Library implementation: `g_DemoLibrary`, `g_DemoLibraryUi`, `g_DemoBookmarkEditors`, `g_DemoCollections`, `g_DemoCollectionsUi`, and their initialization/settings flags.

### Catalog data currently owned by CameraOverlay.cpp

The UI reads label/value arrays for player classes, teams, special kills, gameplay moments, medigun types, death causes, and critical status. These are presentation/filter catalogs rather than camera state and should move with the Demo Library UI or become immutable module-owned data.

### Operations that need an explicit boundary

The UI currently calls private overlay operations through context callbacks for:

- Saving overlay preferences (`SaveOverlayPreferences`).
- Executing a client command (`Afx_ExecClientCmd`).
- Seeking to a demo tick (`Afx_GotoDemoTick`, `Afx_TryGotoDemoTick`).
- Starting/validating Sequencer timeline indexing (`StartTimelineIndex`, `TimelineMatchesDemo`, `EventSeekTick`).
- Seeking the camera preview timeline (`ScenePreviewTick`).
- The module also uses the public CameraOverlay APIs `SceneCachePreviewActive` and `NotifyDemoPlaybackFile`, plus the externally declared current-demo tick/time helpers. Those remain ordinary linked APIs and do not need to be exposed through the context.
- The Demo Library initialization routine (`EnsureDemoLibrary`) is itself module-owned and will remain internal; it is not an adapter callback.

The extraction should represent the external operations as a small context of references and plain function-pointer callbacks (all current adapters are non-capturing static functions). Module-owned initialization remains internal. It must not expose unrelated camera/editor globals or create a global service locator. The module should not retain a pointer to a short-lived context; pass the context to its entry points and internal helpers that need it.

### Entry points called by the rest of CameraOverlay.cpp

The current include defines functions called outside the include:

- `EnsureDemoLibrary` and `GetDemoLibrary` for the Sequencer's shared persistent event-index operations.
- `PollDemoLibraryPendingSeek`
- `DrawSequencerBookmarkRuler`
- `ApplyDemoLibraryOverlaySettings`
- `CaptureDemoLibraryOverlaySettings`
- `DrawDemoLibraryTab`
- `DemoLibraryEventAutocomplete` and `DemoLibraryStringAutocomplete`, shared by the Sequencer event-filter panel

These are declared in `CameraOverlayDemoLibrary.h`; the autocomplete helpers remain context-free because they only operate on their input buffers/catalogs.

## Proposed extraction sequence

1. **Introduce an internal interface header.** Move only the shared state types needed at the boundary (`DemoLibraryOverlaySettings`, `OverlayPathsSettings`, and `SequencerTimeline`) into an internal header. Add a `DemoLibraryOverlayContext` containing references to shared state and callbacks for the private operations listed above. Keep data ownership unchanged.
2. **Route the current same-TU implementation through the context.** Convert direct accesses to external private state and helper functions to context members while the implementation is still included in the original translation unit. This creates a compile-checked seam before moving any function bodies.
3. **Move implementation to a real `.cpp`.** Add the new source to `AfxHookSource/CMakeLists.txt`; include the internal header and ImGui dependencies explicitly. Keep module-owned UI state private to that source. Replace the `.inl` include with calls to the declared module entry points.
4. **Update tests to compile the actual production translation unit.** Preserve the existing headless interaction assertions while removing text extraction and source-region assembly for this UI. Add a narrow test seam for the context callbacks rather than mocking or copying the UI implementation.
5. **Verify behavior and document limitations.** Compare persisted preference keys and default values, bookmark/collection semantics, asynchronous worker lifetime, and seek behavior. Run Linux and Windows CI and the full Staging build before requesting local runtime validation.

## Compatibility and safety constraints

- Do not change ImGui IDs, preference keys, default values, tab selection, event filter semantics, bookmark synchronization, collection persistence, or search behavior as a side effect of extraction.
- Do not change Sequencer event indexing or seek algorithms.
- Do not capture a context reference in asynchronous work unless its lifetime is explicitly guaranteed. Prefer copying immutable request data and using module-owned state/cancellation tokens.
- Keep worker/future destruction and cancellation behavior equivalent.
- Do not remove the current headless interaction coverage until the replacement compiles and passes.
- Keep the module boundary narrow: no broad public API expansion in `CameraOverlay.h`.
- Keep the old `.inl` until the new translation unit compiles and the headless test exercises it; remove it only in the final move commit.


## Context routing implementation notes

The shared-state types have now been moved and the current same-TU UI has been routed through `const DemoLibraryOverlayContext &` for the functions that directly depended on private overlay state or operations:

- `PollDemoLibraryPendingSeek`
- `ActivateDemoSearchResult`
- `ActivateDemoBookmark`
- `IsDemoPlaybackActive`
- `DrawDemoLibraryPersistentTreeNode`
- `DrawDemoBookmarkEditor`
- `SequencerBookmarkFile`
- `CancelSequencerBookmarkDrag`
- `DrawSequencerBookmarkRuler`
- `ApplyDemoLibraryOverlaySettings`
- `CaptureDemoLibraryOverlaySettings`
- `OpenDemoCollectionReference`
- `DrawDemoCollectionsPanel`
- `DrawDemoLibraryAccentHeader`
- `DrawDemoLibraryTab`

`CameraOverlay.cpp` now constructs a short-lived context at each module entry point. The context contains references to the existing preference/Sequencer objects and function pointers to the required private overlay operations. Nested calls pass the same context explicitly. The context is not stored by the module or captured by worker threads; asynchronous indexing continues to use its existing module-owned data and cancellation tokens.

The module-owned `EnsureDemoLibrary` routine remains internal. Pure presentation helpers do not receive the context. This keeps the adapter limited to actual cross-boundary dependencies rather than threading a context through unrelated helpers.


## Latest same-TU context validation

- Camera regression run #326 passed both Ubuntu jobs after the context stopped exposing `WrpVEngineClient` and instead used playback-state/tick-count callbacks.
- The catalog and hash-helper relocation was split across separate contents-API commits. The intermediate run #327 failed because the header introduced inline catalog arrays before the old `CameraOverlay.cpp` definitions were removed; run #328 then caught the hash helper being removed from `CameraOverlay.cpp` before it was added to the UI implementation. Both were ordering-only transitional failures.
- Run #329 passed both Ubuntu jobs on the completed catalog/hash relocation. The final tree has one definition of each shared inline catalog, and `DemoLibrarySettingsStringHash` is owned by the Demo Library implementation.


## Standalone module acceptance checks

The standalone source has been created, registered, and passed Linux regression validation. The move is not fully accepted until the following Windows build also passes:

- Production CameraOverlay code links against the API header, with no remaining direct references to Demo Library implementation-private functions.
- Linux headless interaction test compiles and runs the new module implementation while retaining all prior widget and Sequencer checks. **Passed in run #335**.
- Linux storage and project regression jobs pass. **Passed in run #335**.
- Windows Staging build compiles the new source independently, and focused storage tests remain green. **Pending run triggered by the updated Windows workflow path filter**.
- The old `.inl` has been deleted; the new `.cpp` is the sole maintained implementation.


## Test architecture follow-up

The first standalone module CI run currently uses the production `CameraOverlayDemoLibrary.cpp` source appended to the generated headless test translation unit so the existing ImGui instrumentation can still see every widget. This verifies the implementation and preserves the existing interaction assertions, but it does not yet test the separate-TU link boundary in the headless harness. Windows Staging verifies the real production target compiles the module independently.

Continuation B should first split the headless build: compile an instrumented copy of `CameraOverlayDemoLibrary.cpp` as its own object, expose the existing `track*` hooks through a test-only header, and link it against the existing generated CameraOverlay fixture. Only after that should the broader CameraOverlay source-extraction harness be reduced. Do not discard interaction assertions or replace production code with a test-only reimplementation.

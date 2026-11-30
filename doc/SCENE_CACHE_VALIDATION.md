# Scene Cache — consolidated TF2 x64 validation

Use one chosen exact-commit x64 build, not each intermediate checkpoint.
This is a replacement for a compatible modified HLAE install, not standalone.
Back up the original DLL and matching shader resources; close HLAE/TF2 before
replacement. BUILD_IDENTITY.txt identifies the commit and SHA256 hashes.

## One capture

1. Open a representative offline TF2 x64 demo. Choose a short combat interval
   with players, gear, explosions, trails, ragdolls, blood marks and shadows.
   Begin before effects appear; keep the relevant action in view.
2. Pause the demo; note the original mat_queue_mode and set mat_queue_mode 0.
   In a fresh session (or after explicitly running mirv_cache clear),
   run mirv_cache validate setup. It requires actual immediate context,
   empty history and no active operations. It does not seek or start capture.
   It selects New scene cache, captures historical lighting but initially
   uses neutral model appearance, and enables the experimental queued modern
   billboard overlay for the automatic benchmark. The Scene Cache menu
   has separate Legacy diagnostic and New renderable modes; switching
   requires stopped operations and explicitly cleared retained history.
3. Run mirv_cache record 1, resume the demo, record the interval once.
   Stop with mirv_cache record 0 and pause/freeze. Do not seek the live demo
   during the retained take test.

## One preview and benchmark

4. Run mirv_cache preview 1 and mirv_cache goto <earlier retained tick>.
   Scrub and move the camera; inspect models, gear, lighting, particles,
   decals and projected shadows. Note visible errors and their ticks.
   Use a busy earlier tick and fixed camera for the benchmark.
5. Run mirv_cache perf bench once. Close console and leave camera/transport
   unchanged. The automatic suite compares full immediate, models-only
   immediate, models-only queued, optional queued decal visibility and a
   queued legacy anchored-page overlay comparison, followed by an
   independent queued modern billboard overlay phase (10 queued phases
   when both decals and legacy are enabled).
   It saves partial results and restores the original benchmark queue cvar
   and scene settings. Use mirv_cache perf bench report for progress/path
   or mirv_cache perf bench cancel to abort.
6. After completion run mirv_cache validate report. Upload the single text
   file whose path is printed, plus screenshots/video of visible errors and
   the relevant tick. If TF2 crashes, send the already-written partial
   benchmark report and the last visible symptom instead.

## Limits and recovery

Native submission is not pixel validation. Queued decal replay filters
surviving nonfading ordinary world decals and can replace their opacity or
submit limited removed world geometry when a verified live proxy-free
material witness and receiver are available. Queued opacity requires all
three verified gather categories and an actual filtered native pointer. The separate queued legacy overlay
supports verified precached proxy-free spark/muzzle materials and unambiguous
named subtextures on those exact live material pages. Live effects remain
(duplicates are possible). It needs one immediate legacy replay to install
its private matrix observer before the queued comparison. Surviving fading
decal opacity, full modern particle replay, named legacy materials on other
pages and historical shadows still need immediate rendering. The queued
modern experiment supports only a narrow ordinary billboard subset;
material/sprite-sheet exclusions can still yield zero submissions. Live
effects are not suppressed in queued mode.
Model/displacement decals, pose-accurate atlas silhouettes, baked lighting
and world lighting remain incomplete. Unsupported effects may stay live.

If rendering behaves unexpectedly, cancel the benchmark (if active), run
mirv_cache preview 0 and mirv_cache record 0. Restore your original
mat_queue_mode manually if necessary; check queue restoration warnings.
Do not clear retained history just to diagnose a visual error. If the game
crashes, revert to the backed-up DLL and matching resources.

Studio model decals are experimental in the same historical decal toggle. Capture uses the existing model-lighting audit (enabled by setup). Check the report's inventory/geometry/directly skinnable counts and requested/submitted native material batches. Include a model with attached marks and scrub across creation/removal; move the camera. Single-bone rigid and directly mapped animated base-pose geometry are supported only in immediate mode; flex morph history, unsupported generated vertices, missing materials, LOD mismatch and queued model decal replay are not implemented. No submission count certifies visual coverage.

Optional shadow-atlas diagnostic: `mirv_cache surfaces atlasCapture 1` before a fresh short capture interval (default off; synchronous GPU readback may be slow). Report shows exact-frame image status and independent 16 MiB retained payload. Atlas texture replay is not implemented yet; projected blobs remain the expected visual fallback. Do not judge atlas fidelity from capture counters alone.

If cached models appear black, use New scene cache > Preview > Appearance >
Neutral (recommended), or run mirv_cache visuals modulation 0 and
mirv_cache visuals lighting 0. These do not require a new capture. Compare
immediate and queued context separately, and retain the full validation
report, not just the FPS phase lines. If neutral models are also black,
report that explicitly; actual appearance restoration needs runtime validation.

The renderer now restores validated ambient and modulation independently if
local lights cannot be restored; unknown local lights are left untouched.

### Queued native particle performance follow-up (tick 458)

Report baseline: 99.8 FPS live, 90.0 textured neutral, 60.6 modern-only, 54.8 full all views. 3059 recorded modern particles, 2265 submitted, 26 rejected, no budget exclusions. Native renderer-stage total 3.90 ms/frame includes wrapper checks and actual native operators; not GPU completion. New phases retain the same particle and model caps and native operator calls. Fast reads switch now controls guarded operator reads, multi-region detached read/write page checks, per-view material pins and negative leaf preflight. The latter only selects previously rejected leaves from the same immutable sample, rechecks the exact factory dictionary and live definition every time, and falls back to construction if uncertain. No native collection is retained across callbacks. Native dictionary evidence: client SHA256 b6f45c74805edacf0cf61d965f658158fc22960f66d583ef3a6549eb56696b95; factory 0x8e0490 -> 0x8e0e30; find-only symbol traversal 0x92aa30; ASCII comparator 0x919090. Exact body hashes gate the new lookup; it is bounded, read-only and does not call the symbol insertion path. Compare native body timings separately for CPU sprites, shader sprites, trails and ropes, plus wrapper/guard overhead; compare equivalent coverage and moving camera/tick behavior, not only FPS at a frozen cursor. Negative preflight candidates are not a claim of supported replay coverage. No persistent engine allocation, queue-mode switch, culling or fidelity downgrade. Previous CI x64 release passed; this checkpoint requires its own CI and TF2 validation.

Further queued state optimization: the supplied materialsystem.dll SHA256 a58d9afd625cb3b3fe9a3588a8d8192325897c803272075e97600b36383cbd7d confirms MatrixMode 0x2cf00 calls 0x33b60 to set producer mode and current stack top, then always enqueues a worker command. Verify full MatrixMode, stack setter and Bind bodies before eliding identical restores. Bind restoration can be deferred only within one active detached tree and only for view-pinned materials; exact native sprite/trail/rope bodies bind their material before geometry. Finish the tree before active reset, destructor or next factory, including early Stop. Skip redundant orientation restoration only when the exact operator's requested integer equals the old integer and the verified getter still agrees (getter alone is insufficient when producer shadow is absent). Original per-operation fallback retained. Report deferred/tree restores and redundant matrix/orientation restores; these are command counts, not measured FPS savings. No collection lifetime changes or draw-order changes.

### Owned native particle comparison and cross-sample structural proofs

`mirv_cache perf bench owned` is a short explicit opt-in queued-context comparison for a stationary legacy replacement preview, using existing full optimized all-view settings. Four phases: live baseline, factory mode 0, owned mode 2, factory mode 0 repeat. It saves and restores the prior owned mode (including cancellation). No queue-mode change or new fidelity settings between the three historical phases. `mirv_cache perf ownedParticles 0|1|2` shares the original experimental command's state and is rejected while a benchmark runs. Inspect actual equivalent submitted particle counts, per-frame owned leaf savings, preparation cost, fallback counts and native operator time before judging FPS. Mode 0 remains default.

Only positive factory comparisons contribute to the bounded 512-name pointer-free shape cache. Current shape includes read/write/initial masks, initializer counts, orientation, flags, scratch offsets, z offset and capacity. Clear on new take/history clear and focus/device lifecycle. Each new historical sample still checks current definition, full initializer contracts, live material/sheet, live allocation capacity and all recorded attribute strides/constants; a shape hit alone cannot authorize a draw. No reuse across native child hierarchies yet. Native FindVarFast orientation token and base-texture symbol reuse are view-local scalar optimizations; native resource validation remains per operator. Exact binary hashes independently rechecked against supplied client and materialsystem DLLs. Windows and TF2 runtime validation pending.

### View-scoped material ABI proof

The native queued path used SurfaceMatch (system reads) and repeated immutable vtable slot checks for every material resolve, including the fast-read path. Verify all 14 exact ordinary/wrapper material slots and the three existing instruction signatures once per producer view, only when the entire checked spans are in committed read-only image pages of the exact materialsystem module. On any mismatch or writable page, fall back to the unchanged per-operator checks. Object vtable identity, wrapper back-pointer, real/wrapper reference counts, precache/proxy flags, error material, vertex format, shader flags and all native allocation checks still read current values. The shared SurfaceQueuedMaterialReady default remains unchanged for other paths. No cached material address, no cross-view proof, no renderer coverage change. Status reports proof uses. No claimed FPS increase until TF2 benchmark.

Owned witness safety/diagnostic follow-up: compare aligned private fields and captured words against the activated native factory node before calling its renderer, then require successful native submission and the same post-draw comparison. No positive proof for a skipped or changed native node. Report the first failing owned ABI guard, independent factory dictionary gate, per-sample witness failure categories, per-view fallback categories, and active root/nested counts. This is a conservative structural comparison, not pixel or exhaustive native side-effect equivalence. A high nested count motivates a future all-or-nothing hierarchy proof; no hierarchy bypass is enabled.

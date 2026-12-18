# Global cinematic timescale (TF2 experiment, x64 and x86)

The feature controls actual demo playback, not Scene Cache. Cached speed/reverse/linkCamera remain preview-only tools. Native demo playback and recording can use the same time scale; negative actual demo playback is not supported.

## Usage

Load a TF2 demo and run `mirv_timescale 0.5` before starting a take (or tick Recording > Global demo time > Enable cinematic demo timescale and pitch, then use `mirv_timescale <speed>`). Keep capture FPS, host_framerate and output stream FPS at the intended rate, e.g. 60. The command does not resume or seek the demo. Change numerical scale during a take; `mirv_timescale 1` returns to normal speed. `mirv_timescale 0` requests native freeze, not historical reverse. `mirv_timescale status` reports feature and actual demo scale. `mirv_timescale off` restores stock native branches and normal speed, outside recording. Work-range playback preserves a positive global cinematic speed. Queue mode is untouched.

If the status line says "Unsupported TF2 engine.dll build or timing/mixer signatures (...)", the running binary did not match the resolver or any exact-build fallback. Nothing was patched. The message includes the PE timestamp and image size for diagnosis.

## Reference builds and exact-layout fallbacks

The feature is an opt-in executable patch. It now tries signature-based discovery first, rather than requiring the PE timestamp and image size to be in a version allowlist. The November 2026 instruction windows are templates: address operands and local branch displacements are masked, while the remaining bytes must match uniquely in executable sections. The resolver derives the globals from those instructions and finds the demo/audio vtables by matching their getter and setter entries to the discovered functions.

Every discovered byte window is then snapshotted and compared with the live engine again immediately before patching. Both branch opcodes and their stock destinations are checked; the referenced globals must be in data sections; both vtable/function relationships must be unique and consistent. The audio-clock setter call site is also derived from the matched code. If a signature is missing, appears more than once, or the relationships do not validate, discovery fails closed and no memory is changed.

The exact-build tables below remain as a fallback for the historical builds. On x86, absolute pointer operands are decoded from the loader-relocated image, so ASLR is supported. The scanner tolerates changes to PE timestamps, RVAs and relocated operands; it does not assume that a semantically changed engine implementation is safe to patch.

| Reference build | engine.dll SHA-256 | PE timestamp | Image size | Resolver role / validation |
| --- | --- | --- | --- | --- |
| TF2 x64, Nov 2026 update | `385eac2b2795735ee8c0b45e11f5ca69bca3ec71840c180de525db5d72bb6fd8` | `0x6b0495b3` | `0x822000` | signature template + exact-layout fallback; derived from DLL, no in-game run yet |
| TF2 x86, Nov 2026 update | `fa53e6992f7eea0930fdd0c8a0b6d1171143e9480bb21d7dec6fd1f845f52d50` | `0x6b0495b6` | `0x6d2000` | signature template + exact-layout fallback; derived from DLL, no in-game run yet |
| TF2 x64, Jun 2026 build | `4802a74ce0abb1175851d00e37fc88609085a96238aa52ac0eb224ae4a08ec80` | `0x6ac41507` | `0x822000` | exact-layout fallback only; carried over unchanged, not re-verified |

The November x64 build was compared with the June x64 one: every byte window matches the old build apart from RIP-relative displacements, so each site is the same instruction as before. The x86 sites were found independently by matching the same code shape (same virtual slots, same call sequence). All addresses below are RVAs.

| | x64 Nov 2026 | x86 Nov 2026 |
| --- | --- | --- |
| Fixed-frame JNE (`0f 85 rel32`, stock rel32 -> 0) | `0x1a231d` (`0x10c`) | `0x1815c1` (`0x15c`) |
| Mixer JNE (`75 rel8`, stock rel8 -> 0) | `0x40c94` (`9`) | `0x66982` (`0x14`) |
| Active demo player global / Replay player global | `0x524f08` / `0x47e210` | `0x4682d4` / `0x3cf8f4` |
| Ordinary demo vtable, scale getter (+`0x60` / `+0x30`), playing flag | `0x36a7a8`, `0x73450` (float +`0x5b8`), byte +`0x5b0` via `0x73f40` | `0x2f36bc`, `0x8ec80` (float +`0x598`), byte +`0x590` via `0x8f720` |
| host_framerate ConVar pointer, float offset | `0x756948`, `+0x54` | `0x6388cc`, `+0x2c` |
| Channel pitch multiply / restore (channel +`0xbc` / +`0xb4`) | `0x40e07` / `0x40f19` | `0x66ad5` / `0x66b13` |
| Audio system cell, vtable, getter (slot 6), setter (slot 7) | `0x462010`, `0x35f030`, `0x18f70`, `0x18f10` | `0x3bb010`, `0x2ea1ac`, `0x47ad0`, `0x47a90` |
| Movie flag, setter call return address | `0x472aa0`, `0x1a24c4` | `0x3c75b8`, `0x181707` |

## What it does and why

- Host timing, fixed-frame branch: host_framerate values above one are converted to the reciprocal. The active demo virtual (+`0x30`/+`0x18`) check stays. The player is then compared with the dedicated Replay player; only for the Replay player does the engine multiply the frame time by the player's playback scale. The JNE after that comparison is changed to fall through, so ordinary demos use the same native scale getter and multiply. Only the replay identity branch is bypassed; the active demo checks and the virtual dispatch are kept.
- Sound mixer (`MixDataToDevice`): the same identity check keeps the pitch factor at 1 for ordinary demos. Its JNE is changed to fall through, so the native per-channel pitch multiply and restore run. Channel-specific pitch, native resampling and sample position state are untouched.
- Movie audio clock: while recording a fixed-rate movie the engine feeds the audio system an actual/raw step and a simulation step, and the movie flag selects the latter. With a slowed simulation this would shorten the output audio. The audio clock setter is detoured and, for an ordinary demo movie at a fixed positive host_framerate, receives the unscaled output interval instead. The detour only acts when called from the verified host timing call site, on the engine frame thread. No output sample-rate rewrite, no independent DSP or per-sound pitch mutation.
- x86 differences: the setter is a thiscall with two floats on the stack that pops them itself, which `__fastcall` matches. The ConVar float lives at +`0x2c` instead of +`0x54`.
- Toggle only on the observed engine frame thread outside stream recording. The two branch changes preserve instruction lengths; the mixer rel8 uses one atomic byte update (old and new instruction both valid) and the host rel32 is written on the engine frame thread. Both pages are protected before writing, the instruction cache is flushed and the protection restored. Disable restores the branch bytes and leaves the clock detour inert. If runtime discovery and the exact-build fallback both reject the binary, it is never patched automatically. Scene Cache never drives actual time.

## Adding a build

1. Run `tests/fork_features/native/cinematic_timebuilds.cpp` with `TF2_ENGINE_X64` / `TF2_ENGINE_X86` pointing at the updated DLLs. It maps each image at two load addresses and tests the same signature resolver used at runtime against the exact-build table.
2. If the resolver fails, inspect which function/window changed. Update the signature template and its mask only when the moved bytes are genuine relocatable addresses or local branch offsets. Do not broaden masks to cover changed instructions.
3. If Valve changed the underlying timing/mixer implementation, re-derive the semantics: active demo checks, the Replay identity bypass, playback-scale getter, pitch multiply/restore, host_framerate field, audio setter/getter slots, and the movie timing call site. Add a new verified template/layout or keep the new build unsupported until those relationships are proven.
4. Add or retain an exact `Build` fallback only when useful for an older layout. On x86, list absolute pointer operands as `Reloc` entries. Keep the tests comparing every discovered field against the static reference and checking patch/revert behavior.
5. Without the environment variables the test runs table sanity checks only; CI does not need Valve's binaries.

## Validation

Fresh ordinary demo, fixed 60 FPS, WAV and video enabled. Record equivalent uninterrupted 5-demo-second ranges at 1x and 0.5x. Expect roughly 300 versus 600 output frames; half-speed audio roughly one octave lower with matching output duration (allow start/end boundary and 512-sample block quantization). Test mid-take 1 -> .5 -> 1 with a sustained sound, check no audio drift, pitch update and normal playback after off. Test both material queue modes, with and without Scene Cache recording; not a requirement to switch modes. Check pauses, range start/end, host_framerate unchanged. If both runtime discovery and the exact-layout fallback reject the binary, do not force it. Potential limitations: native movie timing and sound exclusions require actual WAV verification; engine simulation at high effective rates may skip events, 0 freezes and is not a historical audio reconstruction. Keyframed time ramps and output-frame deterministic scheduling are future work, not part of this first global control.

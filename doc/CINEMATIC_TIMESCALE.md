# Global cinematic timescale (TF2 / TF2C experiment, x64; TF2 also x86)

The feature controls actual demo playback, not Scene Cache. Cached speed/reverse/linkCamera remain preview-only tools. Native demo playback and recording can use the same time scale; negative actual demo playback is not supported.

## Usage

Load an ordinary TF2 or TF2C demo and run `mirv_timescale 0.5` before starting a take (or tick Recording > Global demo time > Enable cinematic demo timescale and pitch, then use `mirv_timescale <speed>`). Keep capture FPS, host_framerate and output stream FPS at the intended rate, e.g. 60. The command does not resume or seek the demo. Change numerical scale during a take; `mirv_timescale 1` returns to normal speed. `mirv_timescale 0` requests native freeze, not historical reverse. `mirv_timescale status` reports feature and actual demo scale. `mirv_timescale off` restores stock native branches and normal speed, outside recording. Work-range playback preserves a positive global cinematic speed. Queue mode is untouched.

If the status line says "Unsupported <game> engine.dll build (...)", the game's `engine.dll` is not one of the builds below. Nothing was patched. The message shows the PE timestamp and image size to look for. See "Adding a build".

## Supported engine builds

The feature is an opt-in executable patch and only runs on exact, verified builds (`shared/CinematicTimeBuilds.h`). Before anything is written, every listed byte window (including the instructions around each patched site, the native getters, the audio-system vtable and the clock setter) is compared with the running engine. On x86 the absolute addresses inside the code are compared against the actual load address, so ASLR is fine.

| Build | engine.dll SHA-256 | PE timestamp | Image size | Status |
| --- | --- | --- | --- | --- |
| TF2 x64, Dec 15 2026 update | `bbe98b3b31e1777eaca7b1a32c32dfa2198f6d80e701f2962524498501f504e9` | `0x6b219323` | `0x802000` | supplied DLL; byte and vtable checks completed, no in-game run yet |
| TF2C x64, Dec 7 2026 build | `183e515b59ac15afb6fc730b44ee03e5af0aa60144a1309b8f1d991119fa5120` | `0x6b170455` | `0x802000` | supplied TF2C DLL; byte, global-link and vtable checks completed offline; not yet tested in-game |
| TF2 x64, Nov 2026 update | `385eac2b2795735ee8c0b45e11f5ca69bca3ec71840c180de525db5d72bb6fd8` | `0x6b0495b3` | `0x822000` | derived from the DLL, no in-game run yet |
| TF2 x86, Nov 2026 update | `fa53e6992f7eea0930fdd0c8a0b6d1171143e9480bb21d7dec6fd1f845f52d50` | `0x6b0495b6` | `0x6d2000` | derived from the DLL, no in-game run yet |
| TF2 x64, Jun 2026 build | `4802a74ce0abb1175851d00e37fc88609085a96238aa52ac0eb224ae4a08ec80` | `0x6ac41507` | `0x822000` | carried over unchanged from the scene-cache branch, not re-verified |

The November x64 build was compared with the June x64 one: every byte window matches the old build apart from RIP-relative displacements, so each site is the same instruction as before. The x86 sites were found independently by matching the same code shape (same virtual slots, same call sequence). All addresses below are RVAs. The TF2 Dec 15 and TF2C Dec 7 x64 entries were derived independently from their supplied DLLs. Each has its own exact timing/mixer and audio-clock signatures, and its active demo/audio vtable links resolve to the checked getter and setter functions. TF2C's fixed-time block and audio-clock caller use different RVAs from TF2; the TF2 offsets are not reused for those sites.

| | x64 Dec 15 2026 | x64 Nov 2026 | x86 Nov 2026 |
| --- | --- | --- | --- |
| Fixed-frame JNE (`0f 85 rel32`, stock rel32 -> 0) | `0x1a4061` (`0x10c`) | `0x1a231d` (`0x10c`) | `0x1815c1` (`0x15c`) |
| Mixer JNE (`75 rel8`, stock rel8 -> 0) | `0x41594` (`9`) | `0x40c94` (`9`) | `0x66982` (`0x14`) |
| Active demo player global / Replay player global | `0x523e88` / `0x47d1d0` | `0x524f08` / `0x47e210` | `0x4682d4` / `0x3cf8f4` |
| Ordinary demo vtable, scale getter (+`0x60` / +`0x30`), playing flag | `0x369838`, `0x73f80` (float +`0x5b8`), byte +`0x5b0` via `0x74a80` | `0x36a7a8`, `0x73450` (float +`0x5b8`), byte +`0x5b0` via `0x73f40` | `0x2f36bc`, `0x8ec80` (float +`0x598`), byte +`0x590` via `0x8f720` |
| host_framerate ConVar pointer, float offset | `0x7558c8`, +`0x54` | `0x756948`, +`0x54` | `0x6388cc`, +`0x2c` |
| Channel pitch multiply / restore (channel +`0xbc` on x64, +`0xb4` on x86) | `0x41707` / `0x41819` | `0x40e07` / `0x40f19` | `0x66ad5` / `0x66b13` |
| Audio system cell, vtable, getter (slot 6), setter (slot 7) | `0x461010`, `0x35e030`, `0x18fa0`, `0x18f40` | `0x462010`, `0x35f030`, `0x18f70`, `0x18f10` | `0x3bb010`, `0x2ea1ac`, `0x47ad0`, `0x47a90` |
| Movie flag, setter call return address | `0x471aa0`, `0x1a4210` | `0x472aa0`, `0x1a24c4` | `0x3c75b8`, `0x181707` |

## What it does and why

- Host timing, fixed-frame branch: host_framerate values above one are converted to the reciprocal. The active demo virtual (+`0x30`/+`0x18`) check stays. The player is then compared with the dedicated Replay player; only for the Replay player does the engine multiply the frame time by the player's playback scale. The JNE after that comparison is changed to fall through, so ordinary demos use the same native scale getter and multiply. Only the replay identity branch is bypassed; the active demo checks and the virtual dispatch are kept.
- Sound mixer (`MixDataToDevice`): the same identity check keeps the pitch factor at 1 for ordinary demos. Its JNE is changed to fall through, so the native per-channel pitch multiply and restore run. Channel-specific pitch, native resampling and sample position state are untouched.
- Movie audio clock: while recording a fixed-rate movie the engine feeds the audio system an actual/raw step and a simulation step, and the movie flag selects the latter. With a slowed simulation this would shorten the output audio. The audio clock setter is detoured and, for an ordinary demo movie at a fixed positive host_framerate, receives the unscaled output interval instead. The detour only acts when called from the verified host timing call site, on the engine frame thread. No output sample-rate rewrite, no independent DSP or per-sound pitch mutation.
- x86 differences: the setter is a thiscall with two floats on the stack that pops them itself, which `__fastcall` matches. The ConVar float lives at +`0x2c` instead of +`0x54`.
- Toggle only on the observed engine frame thread outside stream recording. The two branch changes preserve instruction lengths; the mixer rel8 uses one atomic byte update (old and new instruction both valid) and the host rel32 is written on the engine frame thread. Both pages are protected before writing, the instruction cache is flushed and the protection restored. Disable restores the branch bytes and leaves the clock detour inert. Builds that are not listed are never patched automatically, and Scene Cache never drives actual time.

## Adding a build

1. Get the new `engine.dll` and note its PE timestamp (`TimeDateStamp`) and `SizeOfImage` (the in-game status message prints both).
2. Re-locate the sites. Code shifts but stays the same shape, so searching for the existing byte windows with RIP-relative or absolute operands wildcarded finds each one uniquely.
3. Add a `Build` to `shared/CinematicTimeBuilds.h` and the `All`/`Find` lists. On x86 give every absolute operand inside a window as a `Reloc`.
4. Run `tests/fork_features/native/cinematic_timebuilds.cpp` with `TF2_ENGINE_X64` / `TF2_ENGINE_X86` / `TF2C_ENGINE_X64` pointing at the corresponding DLLs. It maps each DLL at two load addresses, applies base relocations, runs the same verification the game runs, applies and reverts the patch, mutates every byte of every window and checks that each table address agrees with the code. Without those variables only the table checks run, so CI does not need Valve's binaries.

## TF2C audio-clock probe

The TF2C experiment has a read-only runtime probe for the movie audio-clock detour. It does not change the selected time step. After enabling the feature, run `mirv_timescale diag reset` immediately before a short recording, then run `mirv_timescale diag` after stopping.

The counters mean:

- `calls`: detour invocations.
- `thread` / `return`: invocations on the recorded engine frame thread / at the exact TF2C host-timing return address.
- `guard`: invocations satisfying both guards while the feature is enabled.
- `movie`: the movie flag and host_framerate ConVar were readable.
- `ordinary_demo`: the active player passed the native ordinary-demo identity checks.
- `applied`: both validation checks passed and the fixed-rate output step was supplied.
- `changed`: the supplied step differed from the native simulation step. The last rate and before/after step values are also printed.

This distinguishes a hook that is not reached, a runtime guard that rejects TF2C, and a hook that successfully changes the audio-clock step even though the WAV still ends early. The diagnostic counters are collected only in TF2C; the known-good TF2 audio-clock path remains unchanged.

## Validation

Fresh ordinary demo, fixed 60 FPS, WAV and video enabled. Record equivalent uninterrupted 5-demo-second ranges at 1x and 0.5x. Expect roughly 300 versus 600 output frames; half-speed audio roughly one octave lower with matching output duration (allow start/end boundary and 512-sample block quantization). Test mid-take 1 -> .5 -> 1 with a sustained sound, check no audio drift, pitch update and normal playback after off. Test both material queue modes, with and without Scene Cache recording; not a requirement to switch modes. Check pauses, range start/end, host_framerate unchanged. If the engine build is not recognised, do not force it. Potential limitations: native movie timing and sound exclusions require actual WAV verification; engine simulation at high effective rates may skip events, 0 freezes and is not a historical audio reconstruction. Keyframed time ramps and output-frame deterministic scheduling are future work, not part of this first global control.

## TF2C independent PCM WAV capture

The TF2C x64 experiment no longer asks the native movie recorder to create the WAV. On the exact engine build identified by PE timestamp `0x6b170455` and image size `0x802000`, HLAE hooks the `CAudioXAudio2` transfer method and the engine's XAudio2 source-voice `SubmitSourceBuffer` vtable entry. It copies the already-mixed signed 16-bit PCM samples from the submitted `XAUDIO2_BUFFER` into `audio.wav`, then forwards the original submission unchanged. Channel count and sample rate are queried from the source voice. TF2's existing native WAV recording path is unchanged.

This is a build-specific prototype. It deliberately refuses other TF2C engine builds and logs the number of captured PCM buffers/sample frames when recording ends. The first test should check that the WAV duration matches the corresponding video duration at a non-1.0 cinematic timescale, and confirm that live game audio remains audible during capture.

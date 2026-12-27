# Global demo playback speed (TF2 and TF2C)

The feature controls actual demo playback, not Scene Cache. Cached speed/reverse/linkCamera remain preview-only tools. Native demo playback and recording can use the same time scale; negative actual demo playback is not supported.

## Usage

Load a supported TF2 or TF2C demo and run `mirv_timescale 0.5` before starting a take (or tick Recording > Global demo playback speed > Enable global demo playback speed and pitch, then use `mirv_timescale <speed>`). Keep capture FPS, host_framerate and output stream FPS at the intended rate, e.g. 60. The command does not resume or seek the demo. Change numerical scale during a take; `mirv_timescale 1` returns to normal speed. `mirv_timescale 0` requests native freeze, not historical reverse. `mirv_timescale status` reports feature and actual demo scale. `mirv_timescale off` restores stock native branches and normal speed, outside recording. Work-range playback preserves a positive global demo speed. Queue mode is untouched.

TF2 and TF2C use the same runtime implementation with separate engine-build profiles. TF2C x64 support now includes the user-supplied 3.1.0 engine build and the latest tested x64 build (PE timestamp `0x6b170455`, image size `0x802000`). TF2C x86 and other unprofiled TF2C builds remain unsupported. The 3.1.0 profile uses exact instruction windows from its own engine.dll; the latest profile retains its verified masked cross-build signatures. Every profile verifies code bytes, branch sites, referenced globals, demo-player vtable methods, and audio-clock vtable methods before anything is patched. Unknown or ambiguous builds are rejected rather than guessed.

## Runtime signature scan (TF2C)

Run `mirv_timescale scan` in TF2C to perform a read-only search of executable `engine.dll` sections. It scans the TF2 x64 reference instruction windows while ignoring known RIP-relative displacements, relative branch displacements, selected member offsets and virtual-call slot values. The command reports match counts and RVAs for the fixed-step timing, ordinary-demo guard, mixer, channel-pitch and audio-clock paths. It may also identify nearby candidate branch sites when the surrounding bytes retain the TF2 arrangement. It never installs hooks or modifies memory.

The latest TF2C scan found unique matches for the key timing, mixer and audio-clock paths. Some short getter patterns have multiple matches; the implementation disambiguates them using the ordinary demo player's vtable and the relationships between code windows. The scanner remains available as a read-only troubleshooting command.

## Supported engine builds

The feature is an opt-in executable patch and only runs on recognized engine builds whose instruction patterns and runtime references pass verification (`shared/CinematicTimeBuilds.h`). The TF2C layout is kept as a separate entry and is not used to whitelist arbitrary engine builds. Before anything is written, every listed byte window (including the instructions around each patched site, the native getters, the audio-system vtable and the clock setter) is compared with the running engine. On x86 the absolute addresses inside the code are compared against the actual load address, so ASLR is fine.

| Build | engine.dll SHA-256 | PE timestamp | Image size | Status |
| --- | --- | --- | --- | --- |
| TF2C x64, 3.1.0 | `c572211356cbdb65ee5dee61a731ac45fe63343f38b5edaa7dc6063025861182` | `0x6936ff81` | `0x820000` | Exact profile derived from user-supplied DLL; native image verification; in-game validation pending |
| TF2C x64, latest tested | not recorded | `0x6b170455` | `0x802000` | in-game tested by user on Dec 20 2026; DLL hash not recorded |
| TF2 x64, Dec 15 2026 update | `bbe98b3b31e1777eaca7b1a32c32dfa2198f6d80e701f2962524498501f504e9` | `0x6b219323` | `0x802000` | in-game tested by user on Dec 20 2026; runtime DLL identity not recorded with test |
| TF2 x64, Nov 2026 update | `385eac2b2795735ee8c0b45e11f5ca69bca3ec71840c180de525db5d72bb6fd8` | `0x6b0495b3` | `0x822000` | derived from the DLL, no in-game run yet |
| TF2 x86, Nov 2026 update | `fa53e6992f7eea0930fdd0c8a0b6d1171143e9480bb21d7dec6fd1f845f52d50` | `0x6b0495b6` | `0x6d2000` | derived from the DLL, no in-game run yet |
| TF2 x64, Jun 2026 build | `4802a74ce0abb1175851d00e37fc88609085a96238aa52ac0eb224ae4a08ec80` | `0x6ac41507` | `0x822000` | carried over unchanged from the scene-cache branch, not re-verified |

The November x64 build was compared with the June x64 one: every byte window matches the old build apart from RIP-relative displacements, so each site is the same instruction as before. The x86 sites were found independently by matching the same code shape (same virtual slots, same call sequence). All addresses below are RVAs. The December x64 TF2 entry was derived independently from its supplied DLL: all ten timing/mixer windows and three audio-clock windows match at their recorded RVAs, and the active demo/audio vtable links resolve to the checked getter and setter functions. The TF2C 3.1.0 profile was independently located in the supplied engine.dll: all ten timing/mixer windows and three audio-clock windows were located, the active-player pointer resolved to a `CDemoPlayer` vtable with the expected scale and playing methods, and the audio-system cell resolved to a `CEngineSoundServices` vtable with the expected clock getter/setter. Its complete in-game timescale behavior has not yet been user-tested, so the table deliberately distinguishes binary verification from runtime validation.

| | TF2C x64 3.1.0 | x64 Dec 15 2026 | x64 Nov 2026 | x86 Nov 2026 |
| --- | --- | --- | --- | --- |
| Fixed-frame JNE (`0f 85 rel32`, stock rel32 -> 0) | `0x1a01bd` (`0x10c`) | `0x1a4061` (`0x10c`) | `0x1a231d` (`0x10c`) | `0x1815c1` (`0x15c`) |
| Mixer JNE (`75 rel8`, stock rel8 -> 0) | `0x3f934` (`9`) | `0x41594` (`9`) | `0x40c94` (`9`) | `0x66982` (`0x14`) |
| Active demo player global / Replay player global | `0x522e38` / `0x47c210` | `0x523e88` / `0x47d1d0` | `0x524f08` / `0x47e210` | `0x4682d4` / `0x3cf8f4` |
| Ordinary demo vtable, scale getter (+`0x60` / +`0x30`), playing flag | `0x368748`, `0x71f40` (float +`0x5b8`), byte +`0x5b0` via `0x72a30` | `0x369838`, `0x73f80` (float +`0x5b8`), byte +`0x5b0` via `0x74a80` | `0x36a7a8`, `0x73450` (float +`0x5b8`), byte +`0x5b0` via `0x73f40` | `0x2f36bc`, `0x8ec80` (float +`0x598`), byte +`0x590` via `0x8f720` |
| host_framerate ConVar pointer, float offset | `0x754af8`, +`0x54` | `0x7558c8`, +`0x54` | `0x756948`, +`0x54` | `0x6388cc`, +`0x2c` |
| Channel pitch multiply / restore (channel +`0xbc` on x64, +`0xb4` on x86) | `0x3faa7` / `0x3fbb9` | `0x41707` / `0x41819` | `0x40e07` / `0x40f19` | `0x66ad5` / `0x66b13` |
| Audio system cell, vtable, getter (slot 6), setter (slot 7) | `0x460010`, `0x35d030`, `0x18f10`, `0x18eb0` | `0x461010`, `0x35e030`, `0x18fa0`, `0x18f40` | `0x462010`, `0x35f030`, `0x18f70`, `0x18f10` | `0x3bb010`, `0x2ea1ac`, `0x47ad0`, `0x47a90` |
| Movie flag, setter call return address | `0x470aa0`, `0x1a0364` | `0x471aa0`, `0x1a4210` | `0x472aa0`, `0x1a24c4` | `0x3c75b8`, `0x181707` |

## What it does and why

- Host timing, fixed-frame branch: host_framerate values above one are converted to the reciprocal. The active demo virtual (+`0x30`/+`0x18`) check stays. The player is then compared with the dedicated Replay player; only for the Replay player does the engine multiply the frame time by the player's playback scale. The JNE after that comparison is changed to fall through, so ordinary demos use the same native scale getter and multiply. Only the replay identity branch is bypassed; the active demo checks and the virtual dispatch are kept.
- Sound mixer (`MixDataToDevice`): the same identity check keeps the pitch factor at 1 for ordinary demos. Its JNE is changed to fall through, so the native per-channel pitch multiply and restore run. Channel-specific pitch, native resampling and sample position state are untouched.
- Movie audio clock: while recording a fixed-rate movie the engine feeds the audio system an actual/raw step and a simulation step, and the movie flag selects the latter. With a slowed simulation this would shorten the output audio. The audio clock setter is detoured and, for an ordinary demo movie at a fixed positive host_framerate, receives the unscaled output interval instead. The detour only acts when called from the verified host timing call site, on the engine frame thread. No output sample-rate rewrite, no independent DSP or per-sound pitch mutation.
- x86 differences: the setter is a thiscall with two floats on the stack that pops them itself, which `__fastcall` matches. The ConVar float lives at +`0x2c` instead of +`0x54`.
- Toggle only on the observed engine frame thread outside stream recording. The two branch changes preserve instruction lengths; the mixer rel8 uses one atomic byte update (old and new instruction both valid) and the host rel32 is written on the engine frame thread. Both pages are protected before writing, the instruction cache is flushed and the protection restored. Disable restores the branch bytes and leaves the clock detour inert. Builds that are not listed are never patched automatically, and Scene Cache never drives actual time.

## Adding a build

1. Get the new `engine.dll` and note its PE timestamp (`TimeDateStamp`) and `SizeOfImage` (the in-game status message prints both).
2. Re-locate the sites. Code shifts but stays the same shape, so searching for the existing byte windows with RIP-relative or absolute operands wildcarded finds each one uniquely.
3. Add a `Build` to `shared/CinematicTimeBuilds.h` and both the exact-identity `Find` list and the `All` image-size fallback list. Keep every profile in `All`, including profiles that share an architecture and image size: `FindByImageSize` will then return no candidate for an ambiguous match instead of guessing. TF2C and the Dec 15 2026 TF2 x64 profile intentionally share image size, so both must remain in `All`. On x86 give every absolute operand inside a window as a `Reloc`.
4. Run `tests/fork_features/native/cinematic_timebuilds.cpp` with `TF2_ENGINE_X64`, `TF2_ENGINE_X86` and (when available) `TF2C_ENGINE_X64` pointing at the corresponding DLLs. It maps each DLL at two load addresses, applies base relocations, runs the same verification the game runs, applies and reverts the patch, mutates every fixed byte in the verified windows, and checks representative masked TF2C operands against their runtime relationships. Without those variables only the table checks run, so CI does not need Valve's binaries.

## Validation

Fresh ordinary demo, fixed 60 FPS, WAV and video enabled. Record equivalent uninterrupted 5-demo-second ranges at 1x and 0.5x. Expect roughly 300 versus 600 output frames; half-speed audio roughly one octave lower with matching output duration (allow start/end boundary and 512-sample block quantization). Test mid-take 1 -> .5 -> 1 with a sustained sound, check no audio drift, pitch update and normal playback after off. Test both material queue modes, with and without Scene Cache recording; not a requirement to switch modes. Check pauses, range start/end, host_framerate unchanged. If the engine build is not recognised, do not force it. Potential limitations: native movie timing and sound exclusions require actual WAV verification; engine simulation at high effective rates may skip events, 0 freezes and is not a historical audio reconstruction. Keyframed time ramps and output-frame deterministic scheduling are future work, not part of this first global control.

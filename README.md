# Half-Life Advanced Effects - advancedfx

## Status

This is an actively developed, unofficial HLAE fork with substantial TF2-focused functionality. The repository has automated regression coverage for native C++ components, parser-backed demo fixtures and headless overlay interactions, and has been smoke-tested in TF2/TF2C. Those checks do not guarantee compatibility with every game build, GPU driver or recording configuration. Some features remain experimental, and commands or UI behavior may change.

## About

Half-Life Advanced Effects (HLAE) is a tool to enrich content creation mainly for the Counter-Strike series.

This repository contains an unofficial modification of [HLAE](https://github.com/advancedfx/advancedfx), with additional features for Team Fortress 2 (TF2). It is not maintained by the official HLAE team.

## Changes

* **Entity tools:** `mirv_listentities`, `mirv_listplayers` and `mirv_listbones` for inspecting entities and bones.
* **Entity indices:** `mirv_drawentities` displays entity indices in-game, with category filters, custom colors and label stacking.
* **Camera workspace:** TF2 entity and bone support for `mirv_aim`, `mirv_calcs` and `mirv_cam attach`, with follow/orbit, per-camera aiming, collision controls, camera transitions and campath editing.
* **Campath preview:** `mirv_campath preview` navigates camera paths, jumps between keyframes and can seek the demo. A path with even one keyframe can be previewed. Home / End jump to the first / last keyframe.
* **Scene Cache:** Records bounded scene history for cached camera evaluation and scrubbing without seeking the live demo.
* **Demo Library:** TF2 event indexing and search, event browsing, native bookmark management, and persistent collections with curated demo/moment references.
* **Recording:** TF2 separate recording passes, recording diagnostics, fitted native-resolution preview and an opt-in experimental GPU capture backend.
* **POV spectating:** Native player spectating in TF2/TF2C POV demos through `mirv_pov`, without creating a persistent HLAE camera rig.
* **Free camera:** Optional movement independent of demo timescale, changed Escape handling and `mirv_input camera uiCursor 1` for interacting with the Demo UI without leaving freecam.

Use the corresponding console commands without arguments for help (for example, `mirv_campath preview` or `mirv_drawentities`).

## Download

The latest releases of this modified HLAE build can be found on the [Releases page](https://github.com/akakezz/advancedfx/releases).

For official HLAE releases, see [advancedfx releases](https://github.com/advancedfx/advancedfx/releases).

**VAC warning:** HLAE modifies game behavior. Use it for demo viewing and video creation only; do not join VAC-protected servers while using it.

**Epilepsy warning:** This software may display rapidly changing images and colors.

## Documentation

For additional commands and a map of the feature guides, see [DOCUMENTATION.md](DOCUMENTATION.md).

Developer references: [building](BUILDING.md), [fork architecture](FORK_DEVELOPMENT.md), and [fork feature regression tests](tests/fork_features/README.md).

For general HLAE documentation, see the [official wiki](https://github.com/advancedfx/advancedfx/wiki).

## System requirements

* Microsoft Windows 10 or newer
* Microsoft .NET Framework 4.6.2 or newer
* Genuine Steam version
* A lot of patience

## Support

This is an unofficial build. Issues related to its modifications should be reported to this repository, not to the official HLAE project.

For general HLAE documentation, see the [official wiki](https://github.com/advancedfx/advancedfx/wiki).

## Credits

HLAE is developed by the [AdvancedFX team](https://github.com/advancedfx/advancedfx). See [CREDITS.md](CREDITS.md) for the original credits.

Additional TF2 modifications were developed with assistance from
[ChatGPT](https://chatgpt.com/) (OpenAI), including code generation,
debugging and documentation.

## License

The MIT license applies to the corresponding parts of this repository. Submodules may have different licenses. See [LICENSE](LICENSE).

## How to build

[BUILDING.md](BUILDING.md)

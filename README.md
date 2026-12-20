# HLAE TF2 Tools

An unofficial, TF2-focused build of Half-Life Advanced Effects (HLAE).

> **New to HLAE TF2 Tools?** Start with the [Getting Started guide](GETTING_STARTED.md). It walks you through opening HLAE Studio, customizing the workspace, and finding and saving your first gameplay moment.

## Status

Actively maintained. This project focuses on improving Team Fortress 2 demo review, camera editing, playback and video production. Some features remain experimental, and compatibility can vary between game versions.

## About

Half-Life Advanced Effects (HLAE) is a content-creation tool for supported Source-engine games.

HLAE TF2 Tools builds on the original [HLAE project](https://github.com/advancedfx/advancedfx) with additional tools and workflows, primarily for Team Fortress 2. It is maintained independently and is not an official release of the AdvancedFX team.

## Changes

- **HLAE Studio:** A redesigned, dockable workspace that brings camera editing, demo browsing, playback tools and recording controls together.
- **Camera editing:** Create and refine camera paths with editable keyframes and curves, multiple camera rigs, attachments, aiming, collision controls, transitions, modifiers and reusable effects.
- **Sequencer and projects:** Arrange camera clips and command markers on a timeline, manage playback ranges, save and restore complete camera projects, and bake sequences or individual camera shots.
- **Demo Library:** Index multiple demo folders, search gameplay events, browse events in the active demo, manage native TF2 bookmarks, and organize demos and memorable moments into persistent collections.
- **TF2 features:** Spectate recorded players in supported TF2/TF2C POV demos, and animate facial flexes and eye movement with demo-tick keyframes.
- **Playback tools:** Control global demo playback speed, review captured scene history with Scene Cache without seeking the live demo, and move the free camera independently of demo speed.
- **Recording and capture:** Use recording profiles, separate render passes, native-resolution recording with a fitted preview, improved output organization and diagnostics, plus an optional experimental GPU capture backend.

## Download

Published builds are listed on the [Releases page](https://github.com/akakezz/advancedfx/releases). Check each release's notes for the features and game versions it includes.

For official HLAE releases, visit [AdvancedFX releases](https://github.com/advancedfx/advancedfx/releases).

**VAC warning:** HLAE modifies game behavior. Use it for demo viewing and video creation only; do not join VAC-protected servers while using it.

**Epilepsy warning:** This software may display rapidly changing images and colors.

## Documentation

- [Getting Started](GETTING_STARTED.md) — the recommended first read for new users.
- [Feature documentation](DOCUMENTATION.md) — guides, feature references and command examples.
- [Building](BUILDING.md) — dependencies, source setup, build configurations and release packaging.
- [Fork development](FORK_DEVELOPMENT.md) — architecture, compatibility boundaries and tests.

For general HLAE documentation, see the [official wiki](https://github.com/advancedfx/advancedfx/wiki).

## System requirements

- Microsoft Windows 10 or newer.
- Microsoft .NET Framework 4.6.2 or newer.
- A genuine Steam installation of a supported game.

TF2 is the primary focus. Support for TF2C and other games is feature- and game-version-specific.

## Support

This is an unofficial build. Report issues related to this fork in this repository. For issues with unmodified HLAE, visit the [official HLAE repository](https://github.com/advancedfx/advancedfx).

## Credits

HLAE is developed by the [AdvancedFX team](https://github.com/advancedfx/advancedfx). See [CREDITS.md](CREDITS.md) for the original credits and additional acknowledgements.

Additional TF2 modifications were developed with assistance from [ChatGPT](https://chatgpt.com/) (OpenAI), including code generation, debugging and documentation.

## License

The MIT license applies to the corresponding parts of this repository. Submodules may have different licenses. See [LICENSE](LICENSE).

## Building

See [BUILDING.md](BUILDING.md).

# Contents

See README.md / CONTENTS.md in sub-directories for more info where available.

## [AfxCppCli](AfxCppCli)

This is old C++/CLI .NET code that provides the following:

- GoldSrc related DemoTools, including GUI.
- GoldSrc related Sky Manager, inclduing GUI.
- An interface to the native shared/AfxColorLut.* classes

## [AfxHookGoldSrc](AfxHookGoldSrc)

This is the C++ hook DLL for GoldSrc (Half-Life based) games.

Currently only supports Win32.

## [AfxHookSource](AfxHookSource)

This is the C++ hook DLL for Source 1 games. This fork retains the inherited
HLAE game adapters and adds substantial TF2-focused functionality, including
the Cinematic Camera workspace, Demo Library, Scene Cache and recording tools.
Game support remains feature- and interface-specific; a successful build does
not imply that every adapter is available in every game or architecture.

## [AfxHookSource2](AfxHookSource2)

C++ Hook DLL for Counter-Strike 2, also statically links in a Rust library, mostly for mirv-script features.

Currently only supports Win64.

## [deps](deps)

This folder orgnaizes sub git repositories and projects pulled with CMake that we depend on.

## [doc](doc)

Maintained feature guides, developer references, implementation audits and
research notes. Start with [DOCUMENTATION.md](DOCUMENTATION.md) for feature
guides, [FORK_DEVELOPMENT.md](FORK_DEVELOPMENT.md) for architecture and
[test documentation](tests/fork_features/README.md) for regression coverage.

## [hlae](hlae)

The main GUI project / launcher GUI written in C# .NET.

Released in as Win32 HLAE.exe binary.

## [installer](installer)

Code for the Windows installer HLAE_Setup.exe.

## [lib](lib)

Folder for Rust libraries.

## [misc](misc)

Miscelaneous things, most notably currently the mirv-script things are in here.

## [resources](resources)

Miscelaneous resources for the HLAE install. Most notably the changelog lives here.

## [ShaderBuilder](ShaderBuilder)

C# .NET Project that builds / compiles the shaders combinations and organizes them into shader combo files (.acs) needed by HLAE release.

## [ShaderDisassembler](ShaderDisassembler)

Tool for dissambling compiled shaders (in format as loaded by DirectX).

## [shaders](shaders)

Source shader code for ShaderBuilder

## [shared](shared)

Mostly C++ code shared by the various hooks.

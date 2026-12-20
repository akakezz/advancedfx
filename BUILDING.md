# Building HLAE TF2 Tools

For an overview over the source code see [CONTENTS.md](CONTENTS.md).

## Standard build

### Install dependencies

- Download and install GIT Bash of https://git-scm.com/ to be able to obtain
  the HLAE source code and also other source code during the build process.

- Install Node.js 24 LTS from https://nodejs.org/en/download/prebuilt-installer .  
  We used v24.14.0 (LTS).

- Download and install Microsoft Visual Studio Community 2022, which you can
  obtain for free from https://www.visualstudio.com/downloads/ .
  - Select Workloads - Desktop & Mobile - .NET Desktop Development
  - Select Workloads - Desktop & Mobile - Desktop development with C++
  - Select Individual Components - .NET Framework 4.6.2 targeting pack

- Obtain Python 3 from https://www.python.org/downloads/windows/ .  
  We used python-3.13.7-amd64.exe, but any 3.8 or newer 3 should do.  
  You will need to do the custom installation  
  with pip and py launcher.

- Obtain GNU gettext Windows binaries from https://www.gnu.org/software/gettext/ .  
  We used gettext0.26-iconv1.17-shared-64.exe .

- Obtain and install Rust and Cargo:  
  https://doc.rust-lang.org/cargo/getting-started/installation.html  
  Then execute the following line in command prompt of the user you will compile HLAE with:  
  `rustup target add --toolchain stable-x86_64-pc-windows-msvc i686-pc-windows-msvc`

### Install source code

For the TF2-focused fork documented in this repository, clone this repository
with its submodules. The examples below assume the checkout is in
`C:\\SOURCE-DIR\\advancedfx`:

```bash
cd /c/SOURCE-DIR
git clone --recurse-submodules https://github.com/akakezz/advancedfx.git
cd advancedfx
git switch main
```

The fork is based on HLAE and is maintained independently; the upstream
repository at https://github.com/advancedfx/advancedfx remains the source for
official HLAE releases. Do not substitute the upstream URL when you intend to
build this fork.

### Build source code

A full release package contains both Win32 and x64 architecture components, so both parts must be built.

The `cmake/MultiBuild.cmake` script combines these parts into a working release.

Open Visual Studio 2022 Developer Command Prompt and run the following commands from the repository root, for example `C:\\SOURCE-DIR\\advancedfx`.

For a regular release package, including `hlae.zip`, `hlae_pdb.zip`, and the WiX installer:

```batch
cmake -P cmake/MultiBuild.cmake
```

This reuses `build/win32-release` and `build/x64-release` and writes output to:

```text
build/package-release
```

For testing HLAE as an installed release folder without creating zip files or an installer:

```batch
cmake -DAFX_MULTIBUILD_STAGING=ON -P cmake/MultiBuild.cmake
```

For the fork's usual day-to-day Windows validation, force CMake to reconfigure
the existing Win32 and x64 Staging build directories before building:

```batch
cmake -DAFX_MULTIBUILD_CONFIGURE=ON -DAFX_MULTIBUILD_STAGING=ON -P cmake/MultiBuild.cmake
```

This uses the default Release configuration and stages the supported Win32 and
x64 hook families. The fork's focused regression tests and their platform
coverage are documented in [tests/fork_features/README.md](tests/fork_features/README.md).

This writes output to:

```text
build/staging-release
```

For day-to-day development, you can build/install only the architecture you are working on:

```batch
cmake --preset x64-debug
cmake --build --preset x64-debug
cmake --install build/x64-debug --config Debug --prefix build/staging-debug
```

```batch
cmake --preset win32-debug
cmake --build --preset win32-debug
cmake --install build/win32-debug --config Debug --prefix build/staging-debug
```

Use `x64-debug` for x64 hooks. Use `win32-debug` for the GUI, injector, and Win32 hooks. These build directories are reused across builds, so changing one source file should only rebuild the affected targets and their dependents.

To stage a combined debug layout for testing:

```batch
cmake -DAFX_MULTIBUILD_CONFIG=Debug -DAFX_MULTIBUILD_STAGING=ON -P cmake/MultiBuild.cmake
```

This writes output to:

```text
build/staging-debug
```

Useful options of `cmake/MultiBuild.cmake`:

| Option | Purpose |
| --- | --- |
| `-DAFX_MULTIBUILD_STAGING=ON` | Enable staging folder mode, no ZIP files and no installer is created. |
| `-DAFX_MULTIBUILD_CONFIG=Debug` / `Release` | Select build configuration. |
| `-DAFX_MULTIBUILD_CONFIGURE=ON` | Force reconfigure of existing preset build directories. |
| `-DAFX_MULTIBUILD_STAGING_X64=source1` / `source2` | Only valid in staging mode: Build only one x64 hook family plus the shared x64 runtime. |
| `-DAFX_MULTIBUILD_INSTALLER=OFF` | Only valid in non-staging (default) mode: Skip WiX installer creation and create only the package tree and ZIP files. |

Available configure and build presets are `win32-debug`, `x64-debug`, `win32-release`, `x64-release`.

The intended workflow is to use the separate `win32-*` and `x64-*` preset build directories through `cmake/MultiBuild.cmake`.

## Releasing a new version

Things you should do before releasing a new version:

- Update version in hlae/CMakeLists.txt
- Update GUIDs in hlae/UpdateCheck.cs
- If releasing installer, all these need to be updated, because otherwise users can end up with hash collisions if you
  don't manage to provide the exact same package binary again for same version number:
  - Increase package version (e.g. 2nd field (minor), at least 3rd field) in installer/HlaeCore/Package.wxs
  - Increase package version (at least 3rd field) in installer/HlaeFfmpeg/Package.wxs
  - Increase bundle version (e.g. 2nd field (minor), at least 3rd field) in installer/setup/Bundle.wxs
- If you updated Rust dependencies run to see if misc/THIRDPARTY.yml needs updating:
  `cargo install cargo-bundle-licenses && cargo bundle-licenses --prefer MIT --format yaml --output misc/CI.yml --previous misc/THIRDPARTY.yml --check-previous && echo DONE: Okay.`
- Update credits file with `py -3 make_credits.py`

## Publishing a GitHub release

The [Publish Release workflow](.github/workflows/release.yml) builds releases on
Windows using the same full-package script described above. It runs when a
`v*` tag is pushed, or it can be started manually from the Actions tab with a
release tag name. For a manual run, it explicitly checks out that tag rather
than building whichever branch was selected to start the workflow.

It runs:

```batch
cmake -DAFX_MULTIBUILD_CONFIGURE=ON -DAFX_MULTIBUILD_INSTALLER=OFF -P cmake/MultiBuild.cmake
```

This is **package mode**, not staging mode: it builds both Win32 and x64,
creates the normal `build/package-release/hlae.zip` distribution package,
and also produces the PDB archive in the build output. WiX installer creation
is disabled for the automated release, so the build does not need the separate
WiX toolchain. The workflow attaches the version-named HLAE ZIP and its SHA-256
checksum to the GitHub Release; the PDB archive stays in the build output.

For example, after updating the version information above, publish a tag with:

```bash
git tag -a v2.192.10-0.1.0 -m "HLAE TF2 Tools 0.1.0"
git push origin v2.192.10-0.1.0
```

Tags containing an `-alpha.`, `-beta.`, or `-rc.` suffix are published as prereleases. The version separator in `v2.192.10-0.1.0` does not make this stable release a prerelease.

## Note on Rust builds and new dependencies

By default `cargo build` is invoked by us with `--locked` from CMake.

If you want to update Rust dependencies / Cargo.lock, then you need to turn this off in the CMake configure command by defining `AFX_RUST_CARGO_LOCKED=FALSE` and continuing from there, example:

```batch
cmake --preset x64-debug -DAFX_RUST_CARGO_LOCKED=FALSE
```

This change will last until you delete CMakeCache.txt or until you define it as TRUE again.

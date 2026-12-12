# Stream Viewer

A local Windows desktop application for browsing and watching live streams from Twitch, Kick, and YouTube, including a tiling multi-stream workspace.

The repository directory is named `StreamDVR_proto` for historical reasons. "DVR" here refers to a camera-wall style tiling view, not to recording: recording, clip export, and stream archival are out of scope.

Project rules, architecture, and the agreed v1 scope live in [AGENTS.md](AGENTS.md).

## Status

The application is implemented end to end: channel browser with the two-stage preview pipeline, URL-based channel management with SQLite persistence, the split-tree multi-view workspace with per-pane playback controls, and the `yt-dlp`/libmpv integration. Unit tests for URL parsing, sorting, quality mapping, layout, configuration, persistence, and the player-manager lifecycle pass locally.

Remaining validation before the v1 milestone: run the packaged folder on a clean Windows 10/11 VM, and exercise real playback of at least two simultaneous streams against live platforms.

## Runtime requirements

The shipped application must run on a clean Windows 10/11 x64 machine with nothing preinstalled:

- No Qt installation.
- No Python interpreter.
- No FFmpeg installation.
- No Visual C++ redistributable.
- No entries required in `PATH`.

Everything the application needs is placed next to the executable as a portable folder.

## Build requirements

### Operating system

- Windows 10 (1809 or newer) or Windows 11, x64.
- Windows 10 SDK 10.0.26100 (already present on typical developer machines).

### Toolchain

- Visual Studio 2022 Build Tools 17.14 or newer, with the "Desktop development with C++" workload (MSVC v143).
  - Installed by `tools/setup-machine.ps1` via winget.
  - MSVC 2022 is used deliberately: the official Qt binaries are built with it.
- CMake 3.27 or newer and Ninja.
- Git 2.40 or newer for fetching the sources.
- PowerShell 7 for the scripts in `tools/`.

No Python, Qt installer, or package manager is needed for the dependencies: `tools/fetch-deps.ps1` downloads the pinned archives directly.

### Third-party dependencies

All of them are pinned in [third_party/versions.json](third_party/versions.json) and downloaded by `tools/fetch-deps.ps1`. Nothing is installed system-wide.

| Dependency | Version | Purpose |
| --- | --- | --- |
| Qt | 6.12.1, `win64_msvc2022_64` | Widgets UI, network, SQL, test framework |
| libmpv | shinchiro build `20261210` | playback through the render API |
| ffmpeg | shinchiro build `20261210` | single-frame preview capture |
| yt-dlp | `2026.12.06`, standalone `.exe` | channel status and stream extraction |
| SQLite | 3.55.0 amalgamation | local channel storage, compiled into the application |

`third_party/versions.json` is the single source of truth for these versions; do not pin them anywhere else.

Note: Qt 6.12 is the last Qt release line that supports Windows 10.

## Getting the dependencies

```powershell
# once per machine, elevated: installs MSVC 2022 Build Tools via winget
pwsh -File tools/setup-machine.ps1

# per checkout: downloads Qt, libmpv, ffmpeg and yt-dlp into third_party/
pwsh -File tools/fetch-deps.ps1
```

`fetch-deps.ps1` is idempotent: it reuses cached archives and installed folders. Use `-Force` to re-download, `-SkipQt` or `-SkipBinaries` to fetch only part of the set.

It produces:

```
third_party/
  qt/6.12.1/msvc2022_64/   Qt kit
  qt/current               junction to the kit above
  libmpv/                  include/mpv/*.h, libmpv-2.dll, generated libmpv.lib
  ffmpeg/bin/ffmpeg.exe
  sqlite/                  sqlite3.c, sqlite3.h
  bin/yt-dlp.exe
  cache/                   verified archives and 7zr.exe
  .stamp                   what was installed and when
```

`libmpv.lib` is generated from the DLL exports with `dumpbin`/`lib`, because the mpv-dev package ships a MinGW import library only. Extraction uses the pinned standalone `7zr.exe`: `Expand-Archive` cannot read the compression filters used by the published Qt, mpv and ffmpeg archives.

The Qt kit is downloaded straight from the Qt online repository. `tools/fetch-deps.ps1` reads the repository's `Updates.xml`, refuses any package version other than the one pinned in `third_party/versions.json`, and verifies every archive against the `.sha1` file published next to it. This avoids depending on `aqtinstall`, which does not understand the current Qt repository layout.

## Build

```powershell
pwsh -File tools/build.ps1
```

The script wraps the CMake presets:

```powershell
cmake --preset dev
cmake --build --preset dev-release
ctest --preset dev-release
```

The `dev` preset uses the Visual Studio 2022 generator and resolves Qt and libmpv from `third_party/`, so no system Qt or system mpv is used. Use `-Configuration Debug` for a debug build.

## Package

```powershell
pwsh -File tools/package.ps1
```

The script copies the executable into `dist/StreamViewer-Release/`, runs `windeployqt --compiler-runtime`, bundles `libmpv-2.dll`, `ffmpeg.exe`, and `yt-dlp.exe`, and copies the required Visual C++ runtime DLLs from the Visual Studio redistributable folder when `windeployqt` cannot locate them. Packaging fails if those DLLs are still missing, because the package would not start on a clean machine. The result must be verified on a clean Windows VM before a milestone is considered done.

## Configuration

The application is configured through `config.ini` next to the executable, created with documented defaults on first start. There is no settings dialog. See [AGENTS.md](AGENTS.md) for the full key list.

## Limitations

- Online status and stream extraction depend on `yt-dlp` and on platform behavior that changes without notice; failures are expected and must be handled as recoverable states.
- Some streams are unavailable due to geo restrictions, age gates, or subscriber-only access. Optional cookies can be supplied through `config.ini`; there is no authentication UI and no OAuth.
- Windows 10 support is tied to the Qt 6.12 line.

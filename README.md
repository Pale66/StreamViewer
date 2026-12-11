# Stream Viewer

A local Windows desktop application for browsing and watching live streams from Twitch, Kick, and YouTube, including a tiling multi-stream workspace.

The repository directory is named `StreamDVR_proto` for historical reasons. "DVR" here refers to a camera-wall style tiling view, not to recording: recording, clip export, and stream archival are out of scope.

Project rules, architecture, and the agreed v1 scope live in [AGENTS.md](AGENTS.md).

## Status

The project is at the specification stage. The requirements below describe the toolchain the application is designed against and are the reference for setting up a build environment.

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

- Windows 10 (21H2 or newer) or Windows 11, x64.
- Windows 10 SDK 10.0.19041 or newer.

### Toolchain

- Visual Studio 2022 (17.x) with the "Desktop development with C++" workload.
  - MSVC v143 compiler, C++20 support.
  - CMake and Ninja bundled with the workload are sufficient.
- CMake 3.27 or newer.
- Git 2.40 or newer.
- PowerShell 5.1 or newer (used by dependency and packaging scripts).

### Qt

- Qt 6.8 LTS or newer 6.x, built for MSVC 2022 x64.
- Required modules: `Core`, `Gui`, `Widgets`, `Network`, `Sql`, `Test`.
- The exact version is pinned in `third_party/versions.cmake`.
- Qt is linked dynamically and deployed with `windeployqt`; a static Qt build is not required.

### libmpv

- An MSVC-compatible prebuilt libmpv distribution, including:
  - headers `mpv/client.h`, `mpv/render.h`, `mpv/render_gl.h`;
  - the import library and the runtime DLL.
- Playback uses the render API, not native window embedding.
- The version is pinned in `third_party/versions.cmake`.

### External binaries

- `yt-dlp.exe` — standalone binary, not the Python script.
- `ffmpeg.exe` — used only for single-frame preview capture.

Both are downloaded by `scripts/fetch_third_party.ps1` into `third_party/` and are never committed to Git.

### Libraries compiled into the application

- SQLite 3.x amalgamation (`sqlite3.c` / `sqlite3.h`), compiled into the application so persistence needs no external plugin or DLL.
- The C runtime is linked statically (`/MT`), or the required redistributable DLLs are bundled explicitly.

## Getting the dependencies

```powershell
pwsh -File scripts/fetch_third_party.ps1
```

The script downloads the pinned versions into `third_party/` and verifies their checksums. Override the Qt location by setting `CMAKE_PREFIX_PATH` to your Qt MSVC 2022 x64 kit.

## Build

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/Qt/6.8.0/msvc2022_64"
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

## Package

```powershell
cmake --build build --target package
```

The packaging target collects the executable, Qt runtime files via `windeployqt`, libmpv, `yt-dlp.exe`, and `ffmpeg.exe` into a portable folder. The result must be verified on a clean Windows VM before it is considered done.

## Configuration

The application is configured through `config.ini` next to the executable, created with documented defaults on first start. There is no settings dialog. See [AGENTS.md](AGENTS.md) for the full key list.

## Limitations

- Online status and stream extraction depend on `yt-dlp` and on platform behavior that changes without notice; failures are expected and must be handled as recoverable states.
- Some streams are unavailable due to geo restrictions, age gates, or subscriber-only access. Optional cookies can be supplied through `config.ini`; there is no authentication UI and no OAuth.

# StreamTile

A portable Windows desktop app for browsing and watching live streams from Twitch, Kick, and YouTube, including a tiling multi-stream workspace and read-only chat tiles.

"DVR" is an optional, session-only recording buffer that lets a pane seek within what has been recorded since playback started. It is not a recording library: permanent recordings and clip export are out of scope.

Development rules and architectural constraints live in [AGENTS.md](AGENTS.md).

## Features

### Channel browser

- Saved channels are shown in a tile grid (2 columns by default, configurable), sorted online first, then name (case-insensitive), then platform and ID.
- A semi-transparent toggle in the top-left corner of the Player page opens a resizable, one-column sidebar; its bottom expand button opens the full-page browser, where **Player** and **Settings** live in the top bar. Sidebar width is remembered.
- Narrowing the sidebar switches tiles to compact avatar tiles with a green ring for online channels; an online preview or avatar shows the elapsed live time of the current broadcast.
- Online channels show a live preview; offline channels show the cached profile avatar or a generated placeholder. Avatars are fetched regardless of online state and refreshed in the background.
- Clicking a tile opens the channel in the Player and focuses the pane if already open. A `+` overlay adds it without leaving the browser. The context menu offers open, copy URL, and remove (with confirmation, closing any open pane).
- Sidebar tiles can be dragged onto an existing pane to split it on the nearest side (50/50). Drop previews highlight the target half; drops outside a pane, on a splitter gap, or on an empty workspace are ignored.
- Channels are added by URL. Supported forms:
  - Twitch: `twitch.tv/<name>` and channel pages.
  - Kick: `kick.com/<name>` and channel pages.
  - YouTube: `@handle`, `/channel/<id>`, `/c/<name>`, `/user/<name>`, and live watch URLs.

### Player

- A custom split-tree layout fills the workspace; handles resize panes. Pane count is not hard-capped and all streams play simultaneously.
- Existing panes can be dragged by their video/status area: the middle 40% swaps two panes in place, side zones move the dragged pane (old slot collapses, target splits 50/50). Disabled while maximized or full screen.
- Each pane has play/pause, stop, restart, quality, disconnect, volume, mute, maximize, and full screen controls in an auto-hiding control bar overlay. Volume and mute are per pane.
- **Maximize** fills the workspace with one pane; **Full screen** makes the window full screen for that pane. Both are presentation-only: other streams keep playing audio, the tree is unchanged, and Escape exits full screen first, then maximize.
- **Pause** keeps the stream loaded. **Stop** ends playback but keeps the pane; **Play** reloads (re-extracting if the URL is stale). **Restart** resolves a fresh URL. **Disconnect** removes the pane.
- Quality choices come from the formats `yt-dlp` returned (`1080p60`, `720p`, `480p`, …) with a "Best" default. Changing quality re-initializes only that pane.
- Loading, playing, paused, stopped, unavailable, and error states are shown in the pane; errors offer retry without affecting other streams. Layout and state are not persisted between launches.

### Chat tiles

- **New chat** in the sidebar creates a session-only chat tile, or drag it onto a pane to split it like a channel tile.
- Each tile shows provider chat tabs for every open stream pane regardless of playback state: Twitch and Kick popout chat, YouTube live chat (available after extraction resolves the live video). Tabs follow stream open order; closing a stream falls back to an adjacent or first remaining tab.
- All tiles share one live WebView per open stream so background chats keep receiving messages and tab switches are instant. Only the selected tab of each tile is visible; simultaneous selection of the same chat uses temporary duplicate views.
- Chat is anonymous and read-only: no login or posting, navigation restricted to the provider's chat page, external links open in the system browser, and an ephemeral profile is removed on exit.
- Chat requires a WebView2 runtime: the system Evergreen runtime when installed, or the optional app-managed Fixed Version runtime installed from **Settings > Components**; `webview/runtime_path` is used exclusively. Without a runtime chat is disabled.

### DVR

Selected in Settings via `[dvr] mode` (disabled by default):

- `off`: direct playback, no recorder, no seek bar.
- `buffer`: records once and plays from the local recording after the first segment, adding a few seconds of delay; seeking, pausing, and live all use one timeline.
- `separate`: plays directly while recording independently, about twice the network traffic and no added delay; seeking/pausing switches to the recording and **Go Live** returns to the direct stream.

Recording starts with playback, continues while paused or behind live, and is deleted on stop, restart, quality change, disconnect, and exit. When DVR is active the control bar gains a seek row showing the retained range, position, delay behind live, and **Go Live**, with keyboard support. Buffers use a temp folder by default (`[dvr] directory` overrides); optional time and size limits trim the oldest whole segments but never segments needed by the playback position. A recorder failure in `buffer` mode falls back to direct playback; `separate` mode keeps direct playback, and the pane reports DVR as unavailable.

### Previews and status

- Previews resolve a source (platform thumbnail first, otherwise a single FFmpeg frame) and are tied to online status checks: immediately when no preview exists, then every 5th successful check. Offline status discards the preview. Per-platform `preview/*_enabled` settings disable previews.
- At most 3 capture jobs run concurrently (one per channel) and only while a browser view is visible; previews never allocate a player or affect active streams.
- Online status is probed about every 60 seconds, staggered, with exponential backoff and a `yt-dlp` fallback when a platform lookup fails. Online state and broadcast start time are session-only; all channels start offline and are probed on launch.

### Settings

- **General** mirrors the configuration keys below with UI controls; saving writes SQLite and applies on next launch.
- **Components** manages on-demand `yt-dlp`, FFmpeg, and optional WebView2 runtime downloads under `<application directory>\Third party\<component>\<version>`: versions, override/PATH resolution, progress, errors, **Install**, **Check for updates**, **Cancel**, and **Remove**. Missing `yt-dlp` and FFmpeg install automatically at startup unless overridden or already available; updates and WebView2 are explicit actions.
- **Logs** has the `logging/level` control and a read-only viewer for the current and rotated logs with a file picker, **Follow**, **Refresh**, and **Open folder** (bounded to the last 5000 lines).
- An existing `config.ini` from earlier versions is imported once into an empty settings table; the database is authoritative afterwards.

## Usage

- Add a channel by pasting its URL into the input and pressing Enter or **Add**. Open channels by clicking a tile or the `+` overlay.
- Drag sidebar tiles onto panes to split them; drag panes by their video/status area to move or swap them; drag splitter handles to resize.
- Use **New chat** to open chat; switch tabs in the chat tile, or drag its top bar to move it.
- Tiles are keyboard accessible (Enter/Space opens, Menu or Shift+F10 opens the context menu); chat tabs are focusable too.
- Pause, stop, restart, change quality, and disconnect from the pane's control bar. Both focus modes return to the exact layout when exited.
- Settings changes (General and Logs) apply after restarting; component actions take effect immediately.

## Runtime requirements

The portable folder ships only StreamTile, Qt, `libmpv`, `WebView2Loader.dll`, and the compiler runtime, and needs no preinstalled Qt, Python, FFmpeg, `yt-dlp`, VC++ redistributable, WebView2 runtime, or `PATH` entries. On a clean Windows 10 (1809+) / 11 x64 machine:

- Missing `yt-dlp` and FFmpeg download in the background on first run (needs internet and a writable application folder); failures are reported in **Components** and by playback/preview/DVR errors.
- Chat uses the system Evergreen WebView2 runtime when present, otherwise the optional app-managed runtime installed from **Components**.
- Downloaded files are verified with SHA-256 when upstream publishes a digest, staged, and activated atomically, keeping the last working version on failure.

## Build

Requirements: Windows 10 (1809+) or 11 x64, Visual Studio 2022 Build Tools 17.14+ (MSVC v143, "Desktop development with C++"), CMake 3.27+, Ninja, Git 2.40+, PowerShell 7.

```powershell
# once per machine, elevated: installs MSVC 2022 Build Tools via winget
pwsh -File tools/setup-machine.ps1

# per checkout: downloads pinned dependencies into third_party/
pwsh -File tools/fetch-deps.ps1

# build and test
pwsh -File tools/build.ps1
```

`fetch-deps.ps1` downloads everything from `third_party/versions.json` (the single source of truth): Qt 6.12.1 `win64_msvc2022_64`, libmpv shinchiro `20261210`, WebView2 SDK `1.0.4370.26`, and SQLite 3.55.0. It is idempotent and supports `-Force`, `-SkipQt`, and `-SkipBinaries`.

The build uses CMake presets `dev` / `dev-debug` / `dev-release`:

```powershell
cmake --preset dev
cmake --build --preset dev-release
ctest --preset dev-release
```

Targets: `streamtile_core` (domain, services, persistence; no widgets/libmpv/WebView2), `streamtile_mpv`, `streamtile_webview`, and `streamtile_ui`; only the application links all of them. Tests are Qt Test executables linking `streamtile_core` only, so they run headless.

```powershell
pwsh -File tools/package.ps1
```

Packaging creates `dist/StreamTile-Release/` with the executable, Qt, `libmpv-2.dll`, `WebView2Loader.dll`, the VC++ runtime, and an empty `Third party` folder; `yt-dlp`, FFmpeg, and WebView2 are not bundled. Verify the package on a clean Windows VM before a milestone.

CI ([.github/workflows/build-release.yml](.github/workflows/build-release.yml)) runs on pushes to `master` or manually: fetches deps (cached), builds and tests Release, packages, and publishes the zip as a GitHub release tagged with the short commit ID (e.g. `5515e06`). Re-runs update the existing release. The workflow needs read/write token permissions. CI does not cover live playback or clean-VM validation.

## Configuration

Settings live in the SQLite `settings` table at `%LOCALAPPDATA%\StreamTile\channels.db` as `section/key` rows. Missing keys use defaults; unknown keys are preserved. Logs go to `%LOCALAPPDATA%\StreamTile\logs` with rotation.

| Section | Key | Default | Meaning |
| --- | --- | --- | --- |
| `ui` | `columns` | `2` | Channel browser column count. |
| `ui` | `sidebar_width` | `340` | Remembered sidebar width in pixels. |
| `preview` | `every_n_status_checks` | `5` | Retrieve a preview on every Nth successful status check. |
| `preview` | `concurrency` | `3` | Maximum concurrent capture jobs. |
| `preview` | `resolve_ttl_minutes` | `3` | Cache lifetime for a resolved preview source. |
| `preview` | `twitch_enabled` | `true` | Fetch previews for Twitch channels. |
| `preview` | `kick_enabled` | `true` | Fetch previews for Kick channels. |
| `preview` | `youtube_enabled` | `true` | Fetch previews for YouTube channels. |
| `status` | `interval_seconds` | `60` | Online-status probe interval per channel (`5`–`3600`). |
| `media` | `ytdlp_path` | *(empty)* | `yt-dlp.exe` override; empty uses app-managed copy, then `PATH`. |
| `media` | `ffmpeg_path` | *(empty)* | `ffmpeg.exe` override; empty uses app-managed copy, then `PATH`. |
| `webview` | `runtime_path` | *(empty)* | WebView2 runtime folder override; empty prefers system runtime, then app-managed copy. |
| `playback` | `default_quality` | `best` | Initial quality selection. |
| `playback` | `stale_url_minutes` | `10` | Age after which a resolved URL is re-extracted on Play. |
| `dvr` | `mode` | `off` | `off`, `buffer`, or `separate`. |
| `dvr` | `directory` | *(empty)* | Buffer folder; empty uses a temp folder. |
| `dvr` | `window_minutes` | `0` | Rolling time retained per pane; `0` keeps the whole session. |
| `dvr` | `disk_limit_mb` | `0` | Total buffer limit in MB; `0` is unlimited. |
| `network` | `cookies_file` | *(empty)* | Optional cookies file passed to extractors. |
| `avatars` | `refresh_hours` | `24` | Age after which a stored avatar is refreshed. |
| `logging` | `level` | `info` | `error`, `warn`, `info`, or `debug`. |

Runtime tools resolve in order: explicit override, app-managed copy via `current`, then `PATH` (never a binary next to the executable). WebView2 instead prefers system Evergreen, then the app-managed copy. Resolution happens per job, so installed components work without restart.

## Limitations

- `yt-dlp`, FFmpeg, and the WebView2 runtime are not bundled; the first launch needs internet and a writable application folder for automatic component installs.
- The libmpv build imports `vulkan-1.dll` and renders through OpenGL; machines without a Vulkan loader or OpenGL display driver cannot start playback.
- YouTube channels are extracted via their `/live` page, so non-broadcasting channels report offline rather than opening older uploads.
- Kick has no unauthenticated thumbnail URL, so online Kick previews use the FFmpeg capture fallback.
- Platform lookups and component release pages are unofficial and may change without notice; failures are reported as recoverable errors.
- Geo-restrictions, age gates, and subscriber-only streams may be unavailable; optional cookies can be set with `network/cookies_file` (no login UI or OAuth).
- DVR copies resolved media formats, so protected or incompatible streams may play directly while DVR reports unavailable; `separate` mode doubles bandwidth and connections.
- Windows 10 support is tied to the Qt 6.12 line.

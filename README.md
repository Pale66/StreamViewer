# StreamTile

A local Windows desktop application for browsing and watching live streams from Twitch, Kick, and YouTube, including a tiling multi-stream workspace.

"DVR" is an optional, session-only recording buffer that lets a pane seek within what it has recorded since playback started. It is not a recording library: permanent recordings and clip export are out of scope.

Development rules and architectural constraints live in [AGENTS.md](AGENTS.md).

## Status

The application is implemented end to end and the unit tests pass locally. Remaining validation before the v1 milestone: run the portable package on a clean Windows 10/11 VM, and exercise real playback of at least two simultaneous streams against live platforms.

## Features

### Channel browser

- Saved channels are shown in a tile grid in the full-page browser, two columns by default; the column count is configurable.
- The Player page has no top bar. A semi-transparent toggle button in its top-left corner slides out to the left after two seconds and slides back in when the pointer enters the larger top-left hot zone. It opens and closes a resizable, one-column sidebar to the left of the Player, staying attached to the sidebar's right side while the sidebar slides open or closed. The icon-only button at the bottom of the sidebar opens the full-page browser, where the **Player** and **Settings** buttons in the top bar return to the Player page or open the settings page.
- The sidebar can be dragged down to a narrow icon strip. Below a width threshold it switches to compact circular avatar tiles instead of preview tiles; online avatars get a thin green ring, offline avatars a neutral ring. Widen the sidebar again to return to the 16:9 preview tiles. In compact mode the URL field collapses into a circular `+` button matching the avatar tiles that prompts for a channel URL, and the per-channel `+` overlay is hidden. The sidebar width is remembered across launches.
- Sorting is deterministic: online channels first, then channel name (case-insensitive), then platform, then channel ID.
- Each tile shows a 16:9 preview area, the channel name, the platform, and an online/offline indicator. Online previews carry a `LIVE 2h 13m` badge with the time since the current broadcast started; compact avatar tiles show the same value as a small pill. The elapsed time is derived from the broadcast start reported by the platform, so it ticks locally without extra requests.
- Online channels show the live preview. Offline channels show the platform profile avatar when it can be resolved, otherwise a generated placeholder image. Avatars are fetched for saved channels regardless of their online state, cached in the database, and refreshed in the background. Compact sidebar tiles always render the avatar, or a generated placeholder when none is available.
- Channels are added by pasting a URL. Supported forms:
  - Twitch: `twitch.tv/<name>` and channel pages.
  - Kick: `kick.com/<name>` and channel pages.
  - YouTube: `@handle`, `/channel/<id>`, `/c/<name>`, `/user/<name>`, and live watch URLs.
- Clicking a tile opens the channel in the Player page and switches to it. If the channel is already open, the existing pane is focused instead of creating a duplicate.
- From the Player page, sidebar tiles in either preview or compact mode can be dragged onto an existing pane. The half closest to the pointer is highlighted, and releasing splits that pane on its left, right, top, or bottom and places the channel there with equal space. Dropping outside a pane, on a splitter gap, or with no panes open does nothing. Dropping an already-open channel focuses its existing pane. While a pane is maximized, dropping onto it splits it and returns to the tiled view. Full-page tiles are not draggable.
- A `+` overlay button on each tile adds the channel to the Player page without leaving the browser and without triggering the tile click.
- The per-channel context menu offers open in Player, copy URL, and remove. Removal asks for confirmation and also closes the channel's pane if it is open.

### Player

- Streams are arranged by a custom split-tree layout. Panes always fill the workspace and can be resized by dragging the splitter handles.
- Existing panes can be dragged from their video or status area, though not from the control bar or the retry button. Dropping on the middle 40% of another pane swaps the two streams between their current places without changing any sizes or split ratios. Dropping on the left, right, top, or bottom zone moves the dragged stream instead: its old slot closes and the sibling expands, then the target splits 50/50 on that side. Dropping on the dragged pane itself, a splitter gap, or outside the workspace cancels. Existing-pane dragging is disabled while a pane is maximized or in full screen. The streams keep playing the whole time; only pane placement changes.
- Multiple streams play simultaneously in one window. Pane count is not hard-capped.
- Every pane has its own play/pause, stop, restart, quality, disconnect, volume, mute, maximize, and full screen controls, shown as icons with tooltips and accessible names. The play and pause button swap based on whether the stream is playing.
- The control bar is a semi-transparent overlay on the bottom edge of the video, so the stream keeps the full pane height. It is shown while the pointer is over that bottom strip and disappears two seconds after the pointer leaves it; an open quality list keeps it on screen. Next to the playback state the bar shows how long the current broadcast has been live, with seconds, refreshed on every start and restart.
- The quality list opens upward with its last item just above the control bar, so it never runs past the bottom of the screen.
- **Maximize** fills the Player page with one pane, above the other panes, while the application window keeps its normal size. **Full screen** shows that pane in screen-wide full screen, hiding the window chrome and navigation bar. The mouse pointer hides there as well once it has been still for a moment and the control bar is not shown.
- Both focus modes are presentation-only: the other streams keep decoding and playing audio, and restoring returns to the exact previous layout. Use the same button or Escape to return to the tiled view; Escape exits full screen first, then the maximized mode.
- **Pause** keeps the stream loaded and resumes instantly. **Stop** ends the current playback completely while keeping the pane; **Play** afterwards reloads the resolved stream. **Restart** stops the stream and resolves it again from scratch. **Disconnect** removes the pane and releases its player resources.
- Quality choices come from the formats reported by `yt-dlp` for that stream, grouped by resolution and frame rate (for example `1080p60`, `720p`, `480p`), with a "Best" default. Changing quality re-initializes only that pane.
- Volume and mute are independent per pane; all panes can play audio at the same time.
- Loading, playing, paused, stopped, unavailable, and error states are shown in the pane. Errors offer a retry action and do not affect other streams.
- The Player page starts empty on every launch; its layout and state are not persisted.

### Chat tiles

- The sidebar's **New chat** button creates a session-only chat tile in the Player page. Each click or drag creates an independent tile; drag the button onto an existing pane to split it on the nearest side, like dragging a channel tile.
- A chat tile shows provider chat tabs for every open Twitch, Kick, and YouTube stream pane, regardless of playback state. Twitch and Kick provide a popout chat page per channel; YouTube uses the live chat of the broadcast identified when the stream is resolved, so a YouTube channel tab appears after extraction resolves its live video. Tabs follow the order in which streams were opened.
- Opening or closing a chat-capable stream updates every chat tile. Each tile keeps its own selected tab; if that stream closes, the tile selects an adjacent remaining tab, otherwise the first remaining tab, or shows an empty state.
- All chat tiles share one live WebView per open stream, including tabs that are not currently selected, so background chats keep receiving messages and switching tabs is immediate without reloading history. Only the selected tab of each tile is visible. If several tiles select the same chat at once, the extra tiles use temporary duplicate live WebViews until the conflict ends. If a stream resolves to a new live video, its chat views are replaced without disturbing other streams.
- A chat tile's top bar holds its tabs and the maximize, full screen, and close controls; drag empty space in the bar to move or swap the tile through the normal pane-drag rules. Chat tiles participate in resizing, splitting, maximize, full screen, and focus modes like player panes. While a drop preview overlay is shown, native chat content is temporarily hidden and restored without navigating.
- Browsing is anonymous and read-only. No login or chat posting is offered, top-level navigation is restricted to the provider's chat page, external links and new windows open in the system browser, browser permissions and downloads are denied, and temporary browser data uses an ephemeral profile that is removed when the application exits.
- Chat tiles, selected tabs, chat history, and chat settings are not persisted; they start empty on every launch. Chat uses a WebView2 runtime: the system Evergreen runtime when installed, otherwise the optional app-managed Fixed Version runtime installed from **Settings > Components**; an explicit `webview/runtime_path` override is used exclusively. When no runtime is available **New chat** is disabled. If the selected runtime cannot start, the next candidate is tried and the tile shows an error only when all fail, without disturbing other panes.

### DVR

DVR is disabled by default and is selected in Settings with `[dvr] mode`:

- `off` keeps direct playback exactly as before. No recorder runs and no seek bar is shown.
- `buffer` records the stream once and plays from the local recording after the first segment is written. This adds a few seconds of playback delay, but seeking, pausing, and returning to live all use one timeline.
- `separate` plays directly from the platform and records independently at the same time. Live playback keeps its normal delay, at the cost of about twice the network traffic. Pausing or seeking switches playback to the recording; **Go Live** returns to the direct stream.

Recording starts when a pane starts playing and continues while it is paused or watching behind live. It stops when the pane is stopped, restarted, changes quality, is disconnected, or the application exits. The buffer is session-only and is deleted afterwards; it is not a recording that can be kept or exported. When the recorded content reaches its available end, playback stays buffered and follows the recording. It does not silently jump to the direct stream; use **Go Live** in `separate` mode.

With DVR active, the control bar gains a seek row above its buttons. It shows the retained range, the current position, how far playback is behind, and a **Go Live** button when returning to live is possible. Dragging previews the target and seeking happens on release; keyboard arrows, Home, and End also work. In `separate` mode, pausing direct playback resumes from the recording, so the pause point is preserved while recording continues.

By default, buffers are stored in a dedicated folder under the system temporary directory. `[dvr] directory` chooses another folder. Only the application's own session folders are removed. There is no time or total-size limit by default; `[dvr] window_minutes` and `[dvr] disk_limit_mb` set optional limits, and the oldest whole segments are removed first. Segments needed by the current playback position are retained. If a paused position prevents trimming and a limit is reached, recording stops and the buffered content can still be watched.

If recording fails before a buffer exists in `buffer` mode, the pane falls back to direct playback with DVR unavailable. In `separate` mode, direct playback is unaffected by a recording failure. The pane reports why DVR is unavailable.

### Previews and online status

- Previews use a two-stage pipeline: resolve a preview source, then capture the image. Resolution uses the channel's status probe URL when it has one (for example a YouTube `/live` page) and otherwise its canonical URL.
- The platform's public thumbnail URL is the primary source. When no thumbnail exists, a single frame is captured with the app-managed `ffmpeg` (installed on demand). If FFmpeg is missing, the thumbnail is still used when available and capture is skipped until FFmpeg is installed.
- Previews are tied to online status checks rather than a preview timer. A channel with no preview requests one on its first successful online check; otherwise a preview is requested on every Nth successful online check, five by default. Offline status discards the old preview, and a failed preview attempt does not reset the check cadence; it is retried on the next successful online check. Failed refreshes keep the last good image, then fall back to a stable placeholder.
- Preview fetching can be disabled per platform with `preview/twitch_enabled`, `preview/kick_enabled`, and `preview/youtube_enabled`. A disabled platform resolves and captures no previews; its online tiles keep the avatar or placeholder instead.
- At most three capture jobs run at once by default, with at most one in flight per channel. Captures run only while the channel browser or sidebar is visible; a refresh that becomes due while hidden stays pending and starts when a view becomes visible. In-flight jobs are cancelled when both views are hidden, and work is discarded when a channel is removed or the application exits.
- Previews never create a libmpv player and never affect streams playing in the Player page.
- Online status is checked roughly every 60 seconds by default, staggered across channels, with exponential backoff after repeated probe failures. Online state is session-only; every channel starts offline on launch and all channels are rechecked immediately. Twitch uses its public GraphQL endpoint, YouTube requests the channel's `/live` page, and Kick uses its public channel API; when a lookup fails or cannot be interpreted, the probe falls back to `yt-dlp`. The lookup also reports when the current broadcast started, so the tile uptime is refreshed with the online state and needs no separate request.

### View independence

- The channel browser and the Player page are independent views over shared services. The sidebar to the left of the Player is the same browser in a one-column layout.
- Switching to the channel browser does not stop, pause, mute, or recreate active streams; audio continues from the Player page.
- When the Player page is hidden, rendering stops but decoding and audio keep running. Returning to the Player page resumes rendering. If the OpenGL context was lost, the render context is recreated without restarting playback.

### Settings

- The **Settings** button in the top bar of the full-page channel browser opens a simple settings page with three tabs: **General**, **Components**, and **Logs**.
- The **General** tab mirrors the settings sections and keys with UI controls grouped under `[ui]`, `[preview]`, `[status]`, `[media]`, `[webview]`, `[playback]`, `[network]`, and `[avatars]`. Numeric fields show their accepted range next to the key and in the tooltip. The `[preview]` section also contains per-platform checkboxes to disable Twitch, Kick, or YouTube preview fetching independently. The **Refresh now** button under cached avatars re-fetches every saved channel's avatar immediately in the background, keeping the current images until the new ones arrive. `media/ytdlp_path`, `media/ffmpeg_path`, and `webview/runtime_path` are explicit custom path overrides; leaving them empty uses the app-managed component if installed, then a `yt-dlp` or `ffmpeg` executable found in `PATH`, and for WebView2 an empty override prefers the system runtime, then the app-managed copy. A configured override is used exclusively.
- The **Components** tab manages the on-demand `yt-dlp`, FFmpeg, and optional WebView2 Fixed Version runtime downloads under `<application directory>\Third party\<component>\<version>` (resolved through a `current` marker). Each component shows its installed version, custom override path, or resolved `PATH` location, plus current phase, download progress, and errors, with **Install**, **Check for updates**, **Cancel**, and **Remove** actions. When a component's dependency is available (explicit override, app-managed copy, a `yt-dlp` or `ffmpeg` executable found in `PATH`, or the system Evergreen WebView2 runtime), its status summary is shown in green and states that the dependency is satisfied; a tool found in `PATH` or the system WebView2 runtime needs no download, while the optional app-managed copy can still be installed. Install actions are disabled while a custom override is configured. Missing `yt-dlp` and FFmpeg are installed automatically in the background at startup unless overridden or already available from the app-managed copy or `PATH`; updates and the WebView2 runtime are only installed when requested. Downloads come directly over HTTPS from the official upstream releases (GitHub `yt-dlp` release, GitHub BtbN FFmpeg-Builds shared Windows zip, and Microsoft's WebView2 Fixed Version runtime page), are verified with SHA-256 when the upstream publishes a digest, are extracted with the inbox Windows `tar.exe`/`expand.exe` into a staging folder, and are activated atomically with the previous version kept until commit. Cancellation and removal clean temporary downloads and use the component store only. The WebView2 runtime can be removed only while no chat tiles are open; removal releases WebView2 resources first and is refused otherwise.
- The **Logs** tab holds the `[logging] level` control and a read-only view of `streamtile.log` plus the rotated `.1`-`.3` files. A file picker selects the log, **Follow** refreshes it about once per second while the tab is visible, **Refresh** reloads once, and **Open folder** shows the log directory. The viewer keeps the last 5000 lines and stays at the bottom only when it is already there, so scrolling back to read does not jump.
- Saving writes the settings to the SQLite `settings` table and changes take effect on the next launch. Component installation, update checks, cancellation, and removal from the **Components** tab apply to the current session immediately (playback and preview tools are resolved for each new job, and chat availability updates when the app-managed WebView2 runtime is installed or removed or when returning from Settings).
- The bottom of the page shows the Git commit the build came from (with a `-dirty` suffix when tracked files had uncommitted changes) and the local build timestamp.
- On upgrade from an earlier version, an existing `config.ini` is imported once into an empty settings table. The database is authoritative afterwards, and `config.ini` is no longer written.

## Using StreamTile

To add a channel, paste its URL into the input above the channel list and press Enter or click **Add**. The channel is saved locally immediately. The toggle button in the top-left corner of the Player page opens or closes the one-column sidebar; the expand button at its bottom opens the full-page browser.

To watch streams, click a channel tile, or use the `+` overlay button to add it while staying in the sidebar. Add more channels to build a tiled layout. From the Player page you can also drag a sidebar tile onto an existing pane: the highlighted half shows where the new pane will appear, splitting the target on its left, right, top, or bottom. To rearrange open streams, drag one pane by its video or status area onto another: drop in the middle to swap the two streams in place, or drop on a side to move the dragged stream there while its old slot closes. Drag the handles between panes, or between the Player and the sidebar, to resize them; dragging the sidebar narrow enough switches its tiles to avatars.

To open chat, click **New chat** in the sidebar. The chat tile gets a tab for each open Twitch, Kick, or YouTube stream that exposes chat; switch tabs to change the shown channel, close the tile with its close button, or drag it from the empty part of its top bar to move or swap it. Drag the **New chat** button onto a pane to create another independent chat tile on that side.

Tiles are keyboard accessible: Enter or Space opens the focused tile, and the Menu key or Shift+F10 opens its context menu. Chat tabs are focusable with the keyboard as well.

Use **Maximize** to focus on one stream inside the application window, or **Full screen** to watch it screen-wide. Neither action stops or mutes the other streams; the tiled layout returns unchanged when you restore it. Press Escape to leave full screen, then the maximized view.

Use **Pause** to hold a pane temporarily and resume it instantly, or **Stop** to end its playback while keeping the pane; **Play** after a stop reloads the stream at the live edge. Use **Restart** to stop the stream and resolve it again from scratch. Use **Disconnect** when you want to remove it from the workspace. Closing the last pane leaves a valid empty Player page.

Open the full-page channel browser and click **Settings** to edit the application settings on the **General** tab. The **Components** tab installs, updates, cancels, or removes the app-managed `yt-dlp`, FFmpeg, and optional WebView2 runtime, showing versions, progress, and errors; green status summaries report that the dependency is satisfied by an override, the app-managed copy, `PATH`, or the system WebView2 runtime without needing a download. The **Logs** tab shows the application log read-only, with a picker for the current and previous log files, a **Follow** toggle, **Refresh**, and **Open folder**. Save the page and restart StreamTile to apply settings changes, including the logging level; component actions take effect immediately.

## Runtime requirements

The shipped portable folder contains only StreamTile, Qt, `libmpv`, `WebView2Loader.dll`, the compiler runtime DLLs, and an empty `Third party` folder. It must run on a clean Windows 10/11 x64 machine with nothing preinstalled:

- No Qt installation.
- No Python interpreter.
- No FFmpeg or `yt-dlp` installation, and neither executable is shipped in the package.
- No Visual C++ redistributable.
- No system Microsoft Edge WebView2 runtime is assumed; the system runtime is used when present, otherwise the app-managed Fixed Version runtime is installed only when requested from Settings.
- No entries required in `PATH`.

Runtime components are installed on demand under `<application directory>\Third party\<component>\<version>\` with a `current` marker:

- Missing `yt-dlp` and FFmpeg are downloaded automatically in the background on startup unless an explicit custom path override is configured or the tool is already available from the app-managed copy or `PATH`. The first run therefore needs internet access for extraction and preview/DVR capture; without them, panes and DVR report actionable missing-tool errors, previews fall back as available, and chat/DVR limitations follow their normal fallback rules.
- Chat uses a WebView2 runtime. The system Evergreen runtime is preferred when installed and needs no download; the Components tab shows that chat is satisfied by it in green. Otherwise the optional app-managed Fixed Version runtime is installed only by explicit action in **Settings > Components**. Until some runtime is available, chat is disabled, **New chat** is disabled, and the Components tab explains the state.
- Updates are never checked automatically. **Check for updates** in the Components tab resolves the latest official upstream release and installs it when newer; **Cancel** aborts an in-flight lookup, download, or extraction; **Remove** deletes all installed versions of one component. Explicit path overrides take precedence over the app-managed copy, `PATH`, and the system WebView2 runtime, and there is no implicit fallback to binaries next to the executable.
- Downloaded files are verified with SHA-256 whenever upstream publishes a digest (GitHub release assets), staged and activated atomically, and a failed update keeps the previously working version. The FFmpeg package is BtbN's shared Windows build (`bin/ffmpeg.exe` plus its required DLLs); the WebView2 package is Microsoft's Fixed Version x64 `.cab`.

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
| WebView2 SDK | `1.0.4370.26` (NuGet) | chat tile headers and `WebView2Loader.dll` |
| SQLite | 3.55.0 amalgamation | local channel storage, compiled into the application |

`third_party/versions.json` is the single source of truth for these build dependencies; do not pin them anywhere else. The runtime components `yt-dlp`, FFmpeg, and the optional WebView2 Fixed Version runtime are not build dependencies and are not pinned in the repository: the application resolves the latest official upstream releases directly when installing or checking for updates.

Note: Qt 6.12 is the last Qt release line that supports Windows 10.

## Getting the dependencies

```powershell
# once per machine, elevated: installs MSVC 2022 Build Tools via winget
pwsh -File tools/setup-machine.ps1

# per checkout: downloads Qt, libmpv, SQLite and the WebView2 SDK into third_party/
pwsh -File tools/fetch-deps.ps1
```

`fetch-deps.ps1` is idempotent: it reuses cached archives and installed folders. Use `-Force` to re-download, `-SkipQt` or `-SkipBinaries` to fetch only part of the set.

It produces:

```
third_party/
  qt/6.12.1/msvc2022_64/   Qt kit
  qt/current               junction to the kit above
  libmpv/                  include/mpv/*.h, libmpv-2.dll, generated libmpv.lib
  sqlite/                  sqlite3.c, sqlite3.h
  webview2/sdk/            WebView2 headers, WebView2Loader.dll and import library
  cache/                   verified archives and 7zr.exe
  .stamp                   what was installed and when
```

`libmpv.lib` is generated from the DLL exports with `dumpbin`/`lib`, because the mpv-dev package ships a MinGW import library only. Extraction uses the pinned standalone `7zr.exe`: `Expand-Archive` cannot read the compression filters used by the published Qt and mpv archives.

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

The build produces four static libraries, and only the application links all of them:

| Target | Sources | Notes |
| --- | --- | --- |
| `streamtile_core` | `core/`, `database/`, `platforms/`, `services/`, `app/config.cpp`, `app/logging.cpp` | Domain logic, extraction, persistence. No Qt Widgets, no libmpv, no WebView2. |
| `streamtile_mpv` | `players/mpv/` | The only target that includes `mpv/client.h`. |
| `streamtile_webview` | `webview/` | The only target that includes WebView2 COM and native window hosting; used only for chat tiles. Links the SDK loader; resolves an override, the system runtime, or the app-managed runtime installed on demand. |
| `streamtile_ui` | `ui/` | Widgets, layering, panes; depends on the targets above. |

The split exists so the tests never link libmpv: the pinned libmpv build imports `vulkan-1.dll` at load time, and a headless CI runner has no Vulkan loader.

## Tests

Tests are Qt Test executables built with the `dev` preset (`STREAMTILE_BUILD_TESTS` defaults to `ON`) and are not shipped in the package. They link `streamtile_core` only, so they run headless and do not need libmpv, a GPU, or a display.

```powershell
cmake --preset dev
cmake --build --preset dev-debug
ctest --preset dev-debug
```

Coverage includes URL recognition and channel identity parsing for all three platforms, channel and pane drag payloads, platform chat source URLs and navigation rules, chat tab derivation and selection, avatar lookup sources, sorting and duplicate detection, quality mapping from yt-dlp formats, split-tree operations, geometry, side-aware drop placement, pane swapping and relocation, settings persistence and legacy configuration migration, SQLite migrations and persistence (including stored avatars), and the `PlayerManager` lifecycle against a fake backend.

## Package

```powershell
pwsh -File tools/package.ps1
```

The script copies the executable into `dist/StreamTile-Release/`, runs `windeployqt --compiler-runtime`, bundles `libmpv-2.dll` and `WebView2Loader.dll`, creates the empty `Third party` folder, and copies the required Visual C++ runtime DLLs from the Visual Studio redistributable folder when `windeployqt` cannot locate them. Packaging fails if those DLLs are still missing, because the package would not start on a clean machine. It does not bundle `yt-dlp.exe`, `ffmpeg.exe`, or a `WebView2Runtime/` folder; those are downloaded on demand by the application into `Third party`. The resulting package is therefore much smaller than the old full-binary bundle.

The result must be verified on a clean Windows VM before a milestone is considered done. On a clean offline machine the app must open and report the missing components; on first run with internet, missing `yt-dlp` and FFmpeg install in the background and the WebView2 runtime remains an explicit install action in Settings.

## Continuous integration

[.github/workflows/build-release.yml](.github/workflows/build-release.yml) runs on every push to `master` and can also be started by hand from the Actions tab:

1. `tools/fetch-deps.ps1` downloads the pinned dependencies. The verified archives in `third_party/cache` are cached between runs, and every restored file is still checked against its pin.
2. `tools/build.ps1` builds `Release` and runs the full Qt Test suite.
3. `tools/package.ps1` assembles the portable folder containing only the executable, Qt, `libmpv`, `WebView2Loader.dll`, and the compiler runtime.
4. The folder is zipped and published as a GitHub release tagged with the short commit ID of the pushed commit (for example `5515e06`). The `.zip` is the only asset.

Pushing the same commit again (a re-run or a repeated push) updates that release and replaces the asset instead of failing. The job is pinned to `windows-2022` because the `dev` preset asks for the `Visual Studio 17 2022` generator, which newer runner images may drop.

The release step needs write access for the workflow token: set *Settings → Actions → General → Workflow permissions* to **Read and write permissions**, otherwise publishing fails with a permission error.

CI only covers building, unit tests, and packaging. Live playback and the behavior of the portable package on a clean machine still have to be checked manually.

## Configuration

Application settings are stored in the SQLite `settings` table in `%LOCALAPPDATA%\StreamTile\channels.db` as `section/key` rows. The **General** tab of the **Settings** page in the full-page channel browser mirrors the sections and keys below, except that `logging/level` is on the **Logs** tab; saving writes the database from either tab, and changes take effect after restarting the application. The **Components** tab manages runtime component downloads and takes effect immediately. Missing keys fall back to the defaults, and unknown keys are preserved. On upgrade from an earlier version, an existing `config.ini` next to the executable (or in `%LOCALAPPDATA%\StreamTile`) is imported once into an empty settings table; it is not written afterwards.

| Section | Key | Default | Meaning |
| --- | --- | --- | --- |
| `ui` | `columns` | `2` | Channel browser column count. |
| `ui` | `sidebar_width` | `340` | Remembered sidebar width in pixels; updated when the application closes. |
| `preview` | `every_n_status_checks` | `5` | Retrieve a preview on every Nth successful online status check. |
| `preview` | `concurrency` | `3` | Maximum concurrent capture jobs. |
| `preview` | `resolve_ttl_minutes` | `3` | Cache lifetime for a resolved preview source. |
| `preview` | `twitch_enabled` | `true` | Fetch and update previews for Twitch channels. |
| `preview` | `kick_enabled` | `true` | Fetch and update previews for Kick channels. |
| `preview` | `youtube_enabled` | `true` | Fetch and update previews for YouTube channels. |
| `status` | `interval_seconds` | `60` | Online-status probe interval per channel (`5`–`3600` seconds). |
| `media` | `ytdlp_path` | *(empty)* | Override for `yt-dlp.exe`; empty uses the app-managed component, then `PATH`. |
| `media` | `ffmpeg_path` | *(empty)* | Override for `ffmpeg.exe`; empty uses the app-managed component, then `PATH`. |
| `webview` | `runtime_path` | *(empty)* | Override folder containing `msedgewebview2.exe`; empty prefers the system WebView2 runtime, then the app-managed runtime. |
| `playback` | `default_quality` | `best` | Initial quality selection. |
| `playback` | `stale_url_minutes` | `10` | Age after which a resolved URL must be re-extracted. |
| `dvr` | `mode` | `off` | `off`, `buffer` (record and play from the buffer), or `separate` (direct playback plus recording). |
| `dvr` | `directory` | *(empty)* | Buffer folder; empty uses a dedicated folder under the system temporary directory. |
| `dvr` | `window_minutes` | `0` | Rolling time retained per pane in minutes; `0` keeps the whole session. |
| `dvr` | `disk_limit_mb` | `0` | Total buffer limit across panes in MB; `0` is unlimited. |
| `network` | `cookies_file` | *(empty)* | Optional cookies file passed to extractors. |
| `avatars` | `refresh_hours` | `24` | Age after which a stored channel avatar is refreshed. |
| `logging` | `level` | `info` | `error`, `warn`, `info`, or `debug`. |

Runtime tool resolution checks the explicit override first (when non-empty), then the app-managed component under `<application directory>\Third party\<component>\<version>` via the `current` marker, then an executable found in `PATH`, and otherwise reports the tool as missing; it never falls back to a binary next to the executable. WebView2 is the exception: with no override it prefers the system-installed Evergreen runtime and uses the app-managed Fixed Version copy as the fallback when the system runtime is absent or fails to start. Paths are resolved per job, so a component installed from Settings becomes usable without restarting. If `ffmpeg` is missing, preview frame capture is skipped and DVR reports unavailable/falls back according to its mode rules; if `yt-dlp` is missing, status probes, stream extraction, and preview resolution fail with actionable errors and can be retried after installation.

Logs are written to `%LOCALAPPDATA%\StreamTile\logs` with rotation. Failed `yt-dlp` and FFmpeg invocations are logged with their command line, exit code, and a bounded amount of stderr. Component downloads, checksum verification, extraction, activation, cancellation, and removal are logged as well. The **Logs** tab in Settings reads the current and rotated logs read-only without interrupting the logger.

The channel list, cached profile avatars, and settings live under `%LOCALAPPDATA%\StreamTile`. Components live in `Third party` next to `StreamTile.exe`; the application creates the folder at startup if it is missing, so the application directory must be writable. Component versions are installed with staged extraction and atomic activation; the last working version is preserved on failure, and only application-owned component directories are removed. The database schema is versioned and migrated on startup. Stored avatars are rendered immediately at startup and refreshed in the background after their cache lifetime expires; a failed refresh keeps the last good image.

## Limitations

- The portable package does not include `yt-dlp`, FFmpeg, or the WebView2 runtime. Missing `yt-dlp` and FFmpeg are downloaded automatically on startup unless already available from the app-managed folder or `PATH`, so the first launch needs internet access and a writable application folder; if the download fails or the machine is offline, the Components tab reports the error and playback/previews/DVR report the missing tool. For chat, a system-installed Evergreen WebView2 runtime is used automatically when available (the Components tab shows the dependency as satisfied in green); otherwise the app-managed runtime is an explicit Settings action and chat stays disabled until it is installed.
- The pinned libmpv build imports `vulkan-1.dll` at load time and renders through OpenGL. A machine without a Vulkan loader, or without an OpenGL-capable display driver, cannot start playback; the portable package does not ship a software OpenGL fallback.
- YouTube channels are extracted through their `/live` URL, so a channel that is not currently broadcasting reports as offline instead of opening an older upload.
- Kick does not expose an unauthenticated live thumbnail URL, so online Kick previews use the FFmpeg single-frame fallback. Avatars are resolved from the public Kick channel API, falling back to the channel page's Open Graph image; WebP profile images require the bundled Qt image formats plugin.
- Component downloads resolve unofficial upstream release pages and GitHub API endpoints directly; if those change layout, the Components tab reports an unsupported-asset error instead of installing an unverified file. Upstream publishes SHA-256 digests for GitHub release assets (yt-dlp and FFmpeg) and the app verifies them; Microsoft's WebView2 runtime page does not publish a checksum, so its `.cab` is downloaded over HTTPS from the official Microsoft URL.
- Online status and stream extraction depend on platform endpoints that are not stable public contracts and change without notice; status lookups fall back to `yt-dlp`, and failures are handled as recoverable states.
- Some streams are unavailable due to geo restrictions, age gates, or subscriber-only access. Optional cookies can be supplied through the `network/cookies_file` setting; there is no authentication UI and no OAuth.
- DVR records by copying the resolved media formats, so a platform or protected stream that cannot be read by FFmpeg may still play directly while DVR falls back or reports that it is unavailable. `separate` mode uses about twice the network bandwidth and opens two connections per playing pane.
- Windows 10 support is tied to the Qt 6.12 line.

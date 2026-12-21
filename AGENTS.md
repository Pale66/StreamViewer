# AGENTS.md — StreamTile

Rules and architectural constraints for working on this repository. The user-facing
overview, feature list, build steps, configuration defaults, and known limitations are
documented in [README.md](README.md); keep them there instead of duplicating them here.

## Terminology and scope

- The product name is **StreamTile**.
- "DVR" is an optional, session-only recording buffer that lets a pane seek within what has been recorded since playback started. It is not a recording library or archive. Clip export and permanent recordings remain out of scope.
- DVR has three user-selectable modes: off (existing direct playback), play from the recording (one network fetch and a small added delay), and direct playback plus a separate background recording (no added playback delay, about twice the network traffic).
- The user-facing UI, all source comments, and all documentation are written in **English**.


## Architecture

- C++20, Qt 6 Widgets, libmpv through `mpv_render_context` (never native window embedding), `yt-dlp` for extraction, FFmpeg for preview frames and DVR recording, SQLite for persistence.
- Keep the UI, platform-specific logic, stream extraction, component installation, and playback lifecycle separate.
- Platform URL parsing and playback behavior belong to the adapters under `core/platform` and `platforms/*`. UI code must not contain platform-specific URL parsing or playback logic.
- `PlayerManager` owns player sessions and their backends. Pages and pane widgets must never own playback lifetime.
- Modules: `app`, `core/{channel,layout,platform,player,chat}`, `platforms/{twitch,kick,youtube}`, `players/mpv`, `webview`, `ui/{channel_browser,multiview,settings}`, `database`, `services`.
- The split tree is the single source of truth for layout. All panes are children of one stable container and are never reparented after creation; layout changes only update geometry.
- Resolve build-time third-party paths from the CMake presets and `third_party/`, never from hard-coded toolchain paths.
- Do not introduce a general-purpose browser engine or an authentication system. The single exception is the WebView2 runtime used only by chat tiles to render the provider's own anonymous chat page: the system (Evergreen) runtime is preferred when installed, with an optional app-managed Fixed Version runtime installed on demand under the application directory's `Third party` component store. All other web access stays in the platform/network services described below.

## View behavior

### Channel browser

- The multi-view page has no top navigation bar. A semi-transparent toggle button in the top-left corner of the Player page opens and closes a resizable, one-column sidebar to the left of the Player. The button slides out to the left after two seconds and slides back in when the pointer enters a hot zone around the top-left corner that is larger than the button. While the sidebar is open, the button stays attached to its right side. The sidebar itself slides open and closed. The full-page browser remains available from an icon-only expand button at the bottom of the sidebar, and the **Player** and **Settings** navigation buttons are shown in the top bar only in the full-page browser. The Settings button opens a simple settings page.
- Show all saved channels in a grid in the full page, two columns by default; keep the column count configurable. The sidebar always uses one column.
- Sort deterministically: online first, then channel name case-insensitively, then platform, then channel ID.
- Each tile shows a preview image, channel name, platform, and online/offline state. A narrow sidebar, below a width threshold, switches tiles to compact avatar-only tiles instead of previews, with a green ring around the avatar for online channels; a wider sidebar and the full page use the preview tiles. Online previews also show the elapsed live time of the current broadcast, and compact tiles show it as a small pill; the value is derived from the broadcast start time reported by the platform, refreshed with the online status probe, and never persisted.
- Every preview is a strict 16:9 box in both the sidebar and the full page.
- Online tiles show the live preview. Offline tiles show the saved profile avatar when it is available, otherwise a generated placeholder; the placeholder is also used when no avatar is available for a platform. Compact sidebar tiles always show the avatar (or placeholder) regardless of online state. Avatars are fetched and cached for every saved channel independently of its online state and of which browser view is visible.
- Retrieve previews after successful online status checks rather than on a timer: the first online check for a channel without a preview requests one, and otherwise every Nth successful online check (five by default). Offline status discards the previous preview. Use the two-stage pipeline below.
- Never create a full playback session for previews and never touch multi-view players for them. Failed previews keep the last good image and then a stable placeholder.
- Clicking a tile opens the channel in the multi-view; opening an already-open channel focuses its existing pane.
- Sidebar tiles, in both preview and compact modes, can be dragged onto an existing player pane to add the channel there. Full-page tiles are not draggable. The drop side is the pane side closest to the pointer after normalising distance by the pane's width and height, with a deterministic tie order. Left and right drop sides create a horizontal split with the new pane on that side; top and bottom create a vertical split with the new pane on that side. The split is 50/50. A translucent highlight marks the half where the new pane will go, and the drop is cancelled outside a pane. Dropping an already-open channel focuses its existing pane; an empty workspace and splitter gaps accept no drop. While a pane is maximized, the visible pane is the drop target and a successful drop exits maximize.
- The tile overlay action adds to the multi-view without leaving the browser and must not trigger the tile click.
- Add channels by URL through the platform adapters. The supported URL forms are listed in README.
- The context menu offers open, copy URL, and remove. Removal asks for confirmation and closes an open pane for that channel.
- Persist the channel list and cached profile avatars.

### Chat tiles

- A chat tile is a session-only multi-view pane. It is not persisted and has no restore state on launch.
- The sidebar's **New chat** button creates an independent chat tile on click and can be dragged onto an existing pane to split it on the nearest side. Repeated clicks or drags create additional independent tiles.
- Each platform adapter may expose an `IChatSource` describing the provider's own anonymous chat URL. Twitch, Kick, and YouTube expose one in v1; platforms without a source never appear in chat tabs. Twitch uses its popout chat, Kick its popout chat, and YouTube its live chat. YouTube channel tabs are tied to a specific broadcast: derive the video id from the resolved live page once extraction identifies it, while direct video sessions use their video identity immediately.
- Every open stream pane whose platform adapter yields a chat URL contributes a tab to every chat tile, regardless of playback state. Open/close order is deterministic. Adding or removing such a pane updates every tile; each tile keeps its own selected tab and falls back to an adjacent or first remaining tab, or an empty state when no stream with chat is open.
- A chat tile's top bar holds its tabs plus maximize, full screen, and close controls. Empty space in that bar drags the tile through the common pane-drag path.
- All chat tiles share one session-live WebView pool owned by `MultiViewPage`. Each open stream session keeps one shared live WebView even when unselected on any tile, so background chats keep receiving messages and switching tabs stays instant without reloading history. Each tile attaches the shared WebView for its selected tab, and only views attached to a visible tile's selected tab are visible. Unselected tabs must not be destroyed, recreated, or navigated when selection changes. If several tiles select the same session at once, extra tiles use temporary duplicate live WebViews while the conflict exists; when it ends, the duplicate closes and the shared view remains. If a session's resolved chat URL changes, its views are replaced without touching other sessions. Closing the last chat tile releases all chat WebViews and the WebView2 environment while keeping the app-run ephemeral profile for the next chat tile.
- Chat browsing is anonymous and read-only: use an ephemeral browser profile per application run, never offer login, never send chat from the app, restrict top-level navigation to the provider's own chat page, open external links and new windows in the system browser, and deny all browser permission requests.
- Chat tiles use a WebView2 runtime through the `streamtile_webview` target; `WebView2Loader.dll` remains next to the executable. Runtime selection, resolved fresh whenever an environment starts: an explicit `webview/runtime_path` override is used exclusively; otherwise the system Evergreen runtime is preferred when installed; otherwise the app-managed Fixed Version runtime under the application directory's `Third party` component store is the fallback. If starting the preferred runtime fails, try the next candidate before reporting an error. When no runtime is available, chat is disabled: **New chat** is disabled and no chat tiles can be created. Keep WebView2 COM and window lifecycle out of `streamtile_core`; UI and tests depend on platform-agnostic chat metadata and URL sources.
- WebView child windows have native airspace above Qt-painted siblings. Hide native web content while a Qt drop preview overlays a chat tile and restore it afterwards without navigating or destroying the WebView.
- Destroy shared WebView controllers deterministically when their stream session closes or the last chat tile closes, close tile-specific duplicates when their tile changes selection or closes, and destroy everything when the workspace closes or on application shutdown. Keep the ephemeral profile directory application-owned and remove it on shutdown; never leave `msedgewebview2` processes behind.

### Multi-view

- Channels can be added from the browser; multiple streams play simultaneously in one window.
- A layout leaf holds either a player session or a chat tile. The split tree stores opaque leaf IDs; the multi-view page maps each ID to its pane widget. Both kinds of pane participate in splitting, resizing, dragging, swapping, focusing, maximizing, full screen, and cleanup through the same pane interface.
- Model the workspace as a split tree: a leaf holds one player-session or chat-tile ID, an internal node holds an orientation, a ratio, and exactly two children.
- Compute pane rectangles from the tree and the container size. Do not use nested `QSplitter` widgets as the source of truth.
- Adding a pane splits the target leaf; removing a pane collapses its parent into the sibling; removing the last pane leaves a valid empty state.
- Dragging a splitter handle updates the tree ratio and re-lays out the panes.
- Existing panes can be dragged from their video/status area or a chat tile's empty top bar, excluding controls; while focus modes are active, existing-pane dragging is disabled and sidebar channel/chat drops keep working in maximized mode.
- An existing-pane drag uses five drop zones. The middle 40% of the target pane's width and height is the centre zone: dropping there swaps the two leaves between their current slots, preserving all geometry and ratios. The surrounding side zones use the normalised nearest-side rule: dropping moves the dragged leaf by first removing it and collapsing that parent so the sibling expands, then splitting the target on the chosen side at 50/50. Dropping on the source itself, a splitter gap, or outside the workspace cancels without changing the tree. A move or swap only changes tree leaf placement and pane geometry; pane widgets and playback sessions are never recreated or reparented, and the dragged pane becomes active. Sidebar channel and new-chat drops use side zones only.
- Adding, removing, or resizing must not restart or recreate another stream's render surface.
- Each pane has play/pause, stop, restart, quality, disconnect, volume, mute, maximize, and full screen controls. The play and pause buttons swap based on whether the stream is playing.
- The control bar is an overlay on the bottom edge of the pane: it is visible only while the pointer is inside that strip and hides two seconds after the pointer leaves it. An open quality list keeps it on screen. In full screen the pointer is hidden too once it is idle and the bar is not showing. The bar shows the elapsed live time of the current broadcast with seconds, refreshed on start and restart.
- **Maximize** shows one pane over the whole multi-view workspace, above the other panes, while the application window keeps its normal size. **Full screen** additionally puts the application window into screen-wide full screen for that pane.
- Focus modes are presentation-only: the other sessions keep decoding and playing audio, the split tree is unchanged, and panes are never reparented. Restoring returns to the exact previous layout; Escape exits full screen first, then the maximized mode.
- **Pause** keeps the stream loaded, so play resumes instantly. **Stop** ends the current playback completely while keeping the session, pane, and resolved stream metadata; **Play** afterwards reloads the resolved URL. **Restart** stops the current playback and resolves a fresh stream URL. **Disconnect** destroys the render context, releases the mpv instance, removes the pane, and updates the tree.
- Quality changes re-extract and re-initialize only that pane. Volume and mute stay independent per stream.
- State transitions must be explicit and testable: `Idle`, `Resolving`, `Starting`, `Playing`, `Paused`, `Stopped`, `Error`, `Unavailable`.
- Failures show an error and a retry path without crashing or disturbing other players.
- Play after stop re-extracts when the resolved URL is older than `playback/stale_url_minutes`.
- Do not persist multi-view state; it starts empty on every launch.
- Keep the layout tree serializable even though v1 does not persist it.

### DVR

- DVR is session-only. Each pane's recording starts when playback starts, continues while paused or while watching behind live, and is deleted on Stop, Restart, quality change, Disconnect, and application exit. Nothing is restored on launch.
- `dvr/mode` selects `off`, `buffer`, or `separate`. `off` keeps direct playback with no recorder and no seek bar. `buffer` records once and plays from the local recording, adding a few seconds of delay. `separate` plays directly while recording independently, doubling network use but adding no live delay.
- Recording uses the media formats already resolved by stream extraction, not a second page extraction. A dedicated recorder process copies the stream without transcoding into short segments and a local playlist.
- `PlayerManager` owns each session's recorder, buffer, playback source, and source switches. Pane widgets only display DVR state and request seeks or a return to live.
- In `buffer` mode, playback starts from the local playlist after the first playable segment. All seeking, pausing, and returning to live use the recording. The recorded head is treated as live.
- In `separate` mode, direct playback and the recorder start together. Seeking switches the same backend to the recording at the requested point; Go Live switches it back to the direct stream. Pausing direct playback remembers a buffered resume position and the recorder continues. Catching up to the recorded head does not switch automatically.
- The recording is a rolling window. With no configured limits it keeps the whole session. Optional time and total-size limits delete the oldest whole segments, never segments required by the current playback position. If a paused position prevents trimming and the limit is reached, recording stops without interrupting the buffered playback position.
- A recorder failure must not lose playback: `buffer` mode falls back to direct live when recording has not produced a usable buffer, and `separate` mode keeps direct playback. The pane reports the lost DVR capability.
- The control bar shows a seek bar only when DVR is active and has recorded content. It shows the retained range, current position, how far playback is behind, and a Go Live action when applicable. It remains keyboard accessible and does not disturb other panes.
- The DVR directory defaults to a dedicated folder under the system temporary directory and is configurable through `dvr/directory`. Only application-owned session directories are removed.

### View independence

- The two views are separate views over shared services, not owners of each other's resources.
- Switching to the channel browser must not stop, pause, mute, destroy, or recreate active streams; their audio continues.
- Returning to the multi-view shows the existing panes and their current state.
- Do not tie playback lifetime to `QStackedWidget` page visibility, widget destruction, or page activation.
- While the multi-view is hidden, do not call `mpv_render_context_render`; decoding and audio continue. Recreate a lost render context without stopping playback and without an audible gap.
- Preview capture must not interfere with the audio or video state of active players.

## Platform and stream handling

- Initial platforms: Twitch, Kick, and YouTube.
- Use `yt-dlp` to inspect channels and extract playable formats/URLs where supported; use libmpv for playback and per-player controls.
- Determine online status with periodic HTTP status lookups, falling back to `yt-dlp` probing when the platform has no lookup source or the lookup fails or cannot be interpreted; never launch a player just to check status. Each platform adapter returns an `IStatusSource` describing its lookup requests and how to parse the online state and broadcast start time from the response; the shared `StatusService` performs the requests and owns fallback. Platform lookups are unofficial and may change; a parse must distinguish a definite offline result from an indeterminate response that requires the `yt-dlp` fallback.
- Probe each channel roughly every 60 seconds (minimum 5 seconds), staggered, with exponential backoff on repeated failures. Never probe a channel that already has a probe in flight. Persisted online state is invalidated at startup: every channel begins offline and all channels are probed immediately.
- Treat online status, stream extractability, and playback availability as separate states.
- Derive qualities from the formats actually returned for the stream: group by resolution and frame rate where it differs meaningfully, keep the best bitrate per group, label plainly (for example `1080p60`, `720p`, `480p`), and always offer a "best available" default. Never promise a quality the extractor did not return.
- Map a selected quality to a `yt-dlp` format selector; do not hard-code format IDs.
- Handle extractor failures, expired URLs, geo/age restrictions, network failures, and platform changes gracefully.
- Supported URL forms belong to the adapters, not the UI. Store a canonical channel URL plus the stable platform identifier.
- Cookies extension point: an optional `network/cookies_file` entry passed to `yt-dlp` (and FFmpeg where relevant). There is no authentication UI or OAuth in v1.

## Preview pipeline

Two independent, separately cached stages:

1. **Resolve**: prefer the platform's public thumbnail URL. Otherwise resolve a stream URL with `yt-dlp` and cache it with a TTL of 2–5 minutes. Refresh only when the cache expires; failed resolution must not spin.
2. **Capture**: fetch the thumbnail, or run FFmpeg for a single frame at roughly 320×180 with a short timeout (~10 s). Capture after successful online status checks: immediately while no preview exists, then on every Nth check. A failed attempt does not reset the check count; retry on the next successful online check. `preview/twitch_enabled`, `preview/kick_enabled`, and `preview/youtube_enabled` can each disable all preview resolution and capture for that platform.

Limits and isolation:

- At most 3 capture jobs concurrently, at most one in flight per channel.
- Start captures only while the channel browser or sidebar is visible; keep a due refresh pending while both are hidden and start it when a view becomes visible. Cancel in-flight jobs when both views are hidden, a channel is removed, and on application exit.
- Never allocate a libmpv instance for a preview. Thumbnail loading uses the network stack only: no player, no audio, no seek.

## Avatar pipeline

Avatars are a separate service, not part of the preview pipeline. Each platform
adapter returns an `IAvatarSource` that lists candidate lookup documents in
priority order and extracts the image URL from each response. The shared service
downloads, decodes, and stores the image, so adding a platform does not change
the pipeline.

- Look up every saved channel regardless of online state, immediately when it is added.
- Load stored avatars synchronously at startup and render them before any network work; refresh stale images in the background after `avatars/refresh_hours`.
- At most 2 avatar requests concurrently and at most one per channel; failed lookups back off (15 minutes, then 1, 6, and 24 hours).
- Keep the last good stored image when a refresh fails. Cancel in-flight work when a channel is removed or the application exits.
- Store avatars as PNG blobs in `channel_avatars`, keyed by channel id and deleted with the channel. Never allocate a player for an avatar.

## Resources and subprocesses

- Avoid a persistent full-resolution player per saved channel; pane count is not capped, but the application must stay responsive and report errors instead of freezing when resources run out.
- Cancel outstanding extraction and capture work when a channel is removed or the application exits.
- Keep network and extraction work off the GUI thread and marshal UI updates safely onto it.
- Release mpv instances, render contexts, and preview jobs deterministically. Stopping or disconnecting one player must not affect any other.
- Start `yt-dlp` and `ffmpeg` with `CREATE_NO_WINDOW`; never flash console windows.
- Kill the whole process tree on timeout, cancellation, and exit (for example with a Job Object).
- Capture stdout and stderr. Run `yt-dlp` in JSON output mode and parse the result off the GUI thread.
- Apply explicit timeouts to every subprocess. A hung extractor must surface as a pane error, not a frozen UI.

## Data and persistence

Model these concepts separately: `Channel` (local ID, platform, canonical URL, platform identifier, display name, online state, last check), `StreamInfo` (formats/qualities and extraction result), `PlayerSession` (session ID, channel ID, state, quality, volume, mute, backend), and `LayoutNode` (split orientation/ratio and children).

- Never use a channel ID as a player-session ID. The model must allow more than one session per channel later, even though v1 does not expose duplicate playback.
- SQLite database at `%LOCALAPPDATA%\StreamTile\channels.db`.
- Versioned schema with migrations; store the schema version in the database.
- The channel list, cached profile avatars, and application settings are persisted in SQLite. The last sidebar width is persisted as `ui/sidebar_width` in the settings table and restored on launch.

## Configuration

- Application settings live in the SQLite `settings` table as `section/key` rows mirroring the former `config.ini` layout. Missing keys fall back to defaults; unknown keys are preserved.
- A legacy `config.ini` next to the executable (or in `%LOCALAPPDATA%\StreamTile`) is imported once into an empty settings table on upgrade. The database is authoritative afterwards; the file is no longer written.
- The full-page channel browser opens a simple settings page from its top bar with **General**, **Components**, and **Logs** tabs. The General tab mirrors the settings sections and keys with UI controls; saving writes the database from either tab and changes take effect on the next launch.
- The Components tab shows `yt-dlp`, FFmpeg, and the optional WebView2 runtime with their installed version or custom path, progress, and errors. It offers explicit install / check-for-updates actions; updates are never checked automatically. When a component's dependency is available (explicit override, app-managed copy, a `yt-dlp` or FFmpeg executable found in `PATH`, or the system WebView2 runtime), its status summary is shown in green and states that the dependency is satisfied; a tool found in `PATH` or the system WebView2 runtime needs no download, while the optional app-managed copy can still be installed. The app-managed WebView2 runtime can be removed only while no chat tiles are open. Explicit path overrides in settings take precedence over the app-managed copy, `PATH` lookup, and the system runtime; there is no implicit fallback to binaries next to the executable.
- The Logs tab holds the `logging/level` control and a read-only viewer for the current and rotated log files, with a file picker, a Follow toggle that polls about once per second only while the tab is visible, Refresh, and Open folder. The viewer keeps a bounded tail (last 5000 lines), reads the log without disturbing the logger, and auto-scrolls only when the view is already at the bottom. No log content is edited or deleted from the UI.
- No external settings file is used at runtime.
- The key/default table lives in README. When adding or changing a key, update `config.cpp`, the settings page, and README together.
- DVR settings live under `[dvr]`: mode (`off`, `buffer`, or `separate`), directory (empty means the temporary default), window minutes and disk limit in MB (both zero mean unlimited).

## Runtime components

- `yt-dlp`, FFmpeg, and the optional WebView2 Fixed Version x64 runtime are not included in the portable package. They are installed under `<application directory>\Third party\<component>\<version>\` with a `current` marker, staged and activated atomically; the last working version is preserved on failure.
- The app resolves the latest official upstream releases directly over HTTPS when installing or when the user explicitly checks for updates: `yt-dlp` from its GitHub release, FFmpeg from the BtbN shared Windows build, and the WebView2 Fixed Version runtime from Microsoft's download page. Verify SHA-256 whenever upstream publishes it. No update polling runs automatically.
- On startup, missing `yt-dlp` and FFmpeg are installed automatically in the background unless an explicit path override is configured or the tool is already available from the app-managed copy or `PATH`. Playback and DVR report an actionable error/fallback while the needed tool is still missing.
- The app-managed WebView2 Fixed Version runtime is installed only through explicit action in Settings. The system Evergreen WebView2 runtime is never downloaded, installed, or modified by the app; when present it satisfies chat by default without a download. Without any WebView2 runtime (override, system, or app-managed) chat is disabled. Removal of the app-managed copy releases all WebView2 resources first and is refused while chat tiles are open.
- Component downloads and extraction run off the GUI thread with cancellation, retries or clear retry actions, bounded timeouts, safe staging, and logging. Never execute a partially downloaded file. Resolve Windows inbox extraction tools (`tar.exe`, `expand.exe`) from `%SystemRoot%`.
- Settings keys `media/ytdlp_path`, `media/ffmpeg_path`, and `webview/runtime_path` are explicit overrides. Empty means use the app-managed component if installed, then an executable found in `PATH` (`yt-dlp` and FFmpeg only); for WebView2 an empty override prefers the system runtime, then the app-managed copy.

## Packaging rules

- Keep the portable package small and self-contained for its own runtime: it must run without Qt, Python, a Visual C++ redistributable, `PATH` entries, or a system-installed WebView2 runtime.
- Ship only the executable, Qt, `libmpv`, `WebView2Loader.dll`, compiler runtime libraries, and the empty `Third party` folder. Do not ship `yt-dlp.exe`, `ffmpeg.exe`, or the WebView2 runtime; the application installs those on demand into `Third party`.
- Packaging is continuous: keep the package buildable at every checkpoint, and validate it on a clean Windows VM before calling a milestone done. On a clean offline machine the app must open and report the missing components.

## Logging and diagnostics

- Log files go to `%LOCALAPPDATA%\StreamTile\logs` with rotation and a small retention limit.
- Log level comes from the stored `logging/level` setting.
- Log every failed `yt-dlp` or FFmpeg invocation with its command line, exit code, and a bounded amount of stderr. Recorder startup and stall watchdogs count as failures; recording itself has no fixed total-duration timeout.
- Surface pane errors in both the UI and the log with enough context to diagnose them.

## Testing

- Do not test UI/UX yourself with simulated mouse or keyboard input, including scripted cursor movement, clicks, or synthetic input events. Ask the user to verify interactive UI behavior manually.
- Framework: Qt Test. Tests are separate CMake targets and are not shipped in the package.
- Cover URL recognition and channel identity parsing per platform, status lookup source parsing and the `yt-dlp` fallback, component release parsing, download verification, atomic component activation/removal, path precedence (override, app-managed, `PATH`), WebView2 runtime selection (override, system, app-managed), chat disabled without a runtime, avatar lookup sources and persistence, sorting (online first, then case-insensitive name, then platform/ID), duplicate detection, quality mapping, layout-tree operations (split, remove, collapse, ratios, rectangle computation), staleness policy, settings persistence and legacy configuration migration, and database migrations.
- Cover DVR segment ranges, retention and pinning, playlist generation, recorder arguments, and all three playback modes against a fake recorder and fake backend, including seeking, pausing, source switches, recorder failure, and cleanup.
- Test `PlayerManager` against an `IPlayerBackend` fake. The real libmpv backend is exercised through integration, not unit tests.
- No CI in v1; tests run locally from the build directory and must pass before a checkpoint commit.

## Git and commit conventions

### Workflow

- Trunk-based development. `main` is always buildable and test-passing.
- Do risky or exploratory work on a short-lived branch, then merge back quickly: `spike/<topic>`, `feat/<topic>`, `fix/<topic>`.
- Keep branches short-lived; do not accumulate long-running divergent branches.
- Tag validated milestones/releases on `main`.

### Atomic commits

- One logical change per commit. A commit must build and keep the existing tests green.
- Do not mix refactoring, formatting, and behavior changes in the same commit.
- Prefer several small, coherent commits over one large one. A commit should be reviewable in isolation and revertable without breaking unrelated code.
- Stage files explicitly by path. Never use `git add -A`, `git add .`, or `git commit -a`, so unrelated user changes are never swept in.
- Never commit work you did not intend to change, and never revert or rewrite the user's uncommitted changes.

### Commit messages

Format: Conventional Commits, English, imperative mood.

```
<type>(<scope>): <subject>

<body>

<footer>
```

- `type`: `feat`, `fix`, `refactor`, `perf`, `test`, `docs`, `build`, `chore`.
- `scope`: module or area, for example `player`, `layout`, `channel-browser`, `preview`, `db`, `platform/twitch`, `mpv`, `deps`, `packaging`.
- Subject: imperative, lowercase after the prefix, no trailing period, 72 characters or fewer.
- Body: explain what changed and why, wrapped at 100 characters. Skip it for trivial commits.
- Footer: `BREAKING CHANGE:` when behavior or file formats change; reference issues when relevant.
- Examples:
  - `feat(layout): split target pane on add`
  - `fix(mpv): recreate render context after view is hidden`
  - `refactor(player): move quality mapping out of pane widget`
  - `build(packaging): bundle yt-dlp.exe in portable folder`
  - `test(channel): cover case-insensitive name sorting`

### Autonomy: committing and rolling back

You do not need permission to commit or to undo your own work. Do it deliberately.

- Commit at coherent checkpoints: the project builds, tests pass, and the change is a single logical unit. Do not leave finished, working work uncommitted at the end of a task.
- Make a checkpoint commit before risky or exploratory steps (spike, refactor, dependency change), so rolling back is one command.
- Report what you did: commit hashes and subjects in the response, or the rollback you performed and why.
- Rolling back your own work is allowed at any time:
  - Uncommitted changes: `git restore <path>` or `git restore --staged <path>`.
  - Local commits not yet pushed: `git reset --soft` or `git reset --mixed`; use `git reset --hard <sha>` only when the working tree contains nothing but your own changes.
  - Commits that are already pushed or otherwise shared: `git revert`, never a history rewrite.
- Safety rules for rollback:
  - Never discard, stash, or reset the user's uncommitted changes or the user's commits.
  - Before a destructive reset, confirm with `git status` that only your own work would be lost; if unsure, create a `wip/<topic>` branch or commit first.
  - Never force-push, and never rewrite history that someone else may have based work on.
- Anything destructive beyond your own local work (deleting branches or tags you did not create, changing remotes, reverting the user's commits) requires an explicit request.

### Repository hygiene

- `.gitignore` must exclude at least: build directories, `third_party/`, `config.ini`, `*.db`, `logs/`, and IDE/OS artifacts.
- Do not commit third-party binaries (`yt-dlp.exe`, `ffmpeg.exe`, libmpv DLLs, WebView2 runtime) into Git. `tools/fetch-deps.ps1` downloads the pinned build dependencies into `third_party/`; the pins and their hashes are committed in `third_party/versions.json`. Runtime components are resolved by the application at install time instead of being pinned in the repository.
- Do not commit cookies files, tokens, credentials, or the local database.
- Local commits and rollbacks of your own work are autonomous (see above). Pushing, force-pushing, amending pushed commits, rewriting shared history, and changing remotes require an explicit request.

## Development guidelines

- Prefer small, testable components with explicit ownership and lifecycle rules.
- Keep platform-specific code behind adapter interfaces.
- Keep blocking work off the GUI thread.
- Keep controls keyboard-reachable with sensible focus behavior.
- Document user-facing behavior, platform limitations, and configuration changes in README.md.
- Anything that differs from the fixed decisions above is a change to this document first, then to the code.

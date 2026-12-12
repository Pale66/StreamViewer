# AGENTS.md — Stream Viewer

## Terminology and scope

- The product name is **Stream Viewer**. The repository directory is named `StreamDVR_proto` for historical reasons only.
- "DVR" in that name refers to watching multiple streams side by side in a camera-wall style tiling layout. It does **not** mean recording.
- Recording, clip export, rewind, and any form of stream archival are **out of scope**.
- The user-facing UI, all source comments, and all documentation are written in **English**.

## Project goal

Build a local Windows desktop application for browsing and watching live streams from multiple platforms. The initial supported platforms are Twitch, Kick, and YouTube. The architecture must allow additional platform adapters to be added without changing the UI or player-management core.

## Fixed v1 decisions

These decisions are settled for the first version. Do not re-litigate them while implementing; raise a question only if a new, concrete requirement invalidates one of them.

| Area | Decision |
| --- | --- |
| Scope | Browsing and watching only. No recording, export, or DVR buffering. |
| Distribution | Portable, self-contained folder. No dependencies on anything installed in the OS. |
| Previews | Platform thumbnail URL as the primary path; an FFmpeg single-frame capture as fallback. |
| Online status | Periodic `yt-dlp` probing. No platform API keys, no OAuth. |
| Multi-view layout | Custom split-tree layout manager. No widget reparenting of render surfaces. |
| Channel management | Add and remove. No duplicate playback: opening an already-open channel focuses its pane. |
| Persistence | Channel list only (SQLite). Multi-view state is not persisted. |
| Pane count | No hard limit in v1. |
| Audio | All panes play audio simultaneously; volume and mute are independent per pane. |
| Audio focus / solo | Out of scope. |
| Toolchain | Visual Studio 2022 Build Tools 17.x with MSVC v143; Qt 6.12.1 `win64_msvc2022_64`. |
| Settings | No settings dialog. A `config.ini` file with documented defaults is enough. |
| Tests | Qt Test. |
| UI language | English. |

## Non-goals for v1

- Recording, clip export, stream archival, rewind.
- Platform API keys, OAuth, account login, subscription/follower state.
- Authentication UI. Only the extension point for cookies described below.
- Audio focus / solo / "listen to one pane" modes.
- Settings dialog.
- Duplicate playback of the same channel in several panes.
- Automatic restoration or auto-start of playback on application launch.
- Embedded webview or browser engine.
- Internationalization beyond English.
- CI pipeline.

## Technology decisions

- Language: C++ (C++20).
- Toolchain: Visual Studio 2022 Build Tools 17.x, MSVC v143, Windows SDK 10.0.26100.
- GUI: Qt 6.12 Widgets, pinned to 6.12.1 `win64_msvc2022_64`.
- Build system: CMake (presets) + Ninja or the Visual Studio generator.
- Video playback: libmpv, using its render API (`mpv_render_context`) rather than native window embedding.
- Stream URL and metadata extraction: `yt-dlp`.
- Frame capture for preview fallback: bundled `ffmpeg`.
- Local persistence: SQLite.
- Initial target: Windows 10/11, x64.

Why MSVC 2022 despite Qt 6.12 also supporting MSVC 2026: the official Qt binaries are built with MSVC 2022, so compiling with the same toolset keeps the combination exactly as tested by Qt. Revisit this if Qt starts shipping MSVC 2026 builds.

Note that Qt 6.12 is the last Qt release line that supports Windows 10. Upgrading Qt beyond it means dropping Windows 10 support and must be an explicit decision.

## Build environment and dependencies

Nothing is installed system-wide except the MSVC toolchain. Everything else lives in the git-ignored `third_party/` folder.

- `third_party/versions.json` — committed pins (Qt, libmpv, ffmpeg, yt-dlp, SQLite, 7-Zip extractor). Non-Qt archives also carry a SHA-256; Qt archives are verified against the `.sha1` files published next to them. This is the single source of truth for versions.
- `tools/setup-machine.ps1` — installs or verifies Visual Studio 2022 Build Tools via winget. The only system-level change.
- `tools/fetch-deps.ps1` — downloads Qt directly from the Qt online repository into `third_party/qt/<version>/<archDir>` (exposed as the stable junction `third_party/qt/current`), verifies each archive against the `.sha1` published next to it, downloads and verifies the other pinned binaries, and generates the MSVC import library `libmpv.lib` from the libmpv DLL exports (the package ships a MinGW import library only). Extraction uses the pinned standalone `7zr.exe`, because `Expand-Archive` cannot read every filter used by the published archives. `aqtinstall` is deliberately not used: it does not understand the current Qt repository layout.
- `tools/build.ps1` — configure, build and test via CMake presets.
- `tools/package.ps1` — assemble the portable folder in `dist/`.
- `CMakePresets.json` — the `dev` configure preset points at `third_party/qt/current` and `third_party/libmpv`, so no system Qt or system mpv is ever used.

Never hard-code a toolchain path in CMake or in the source. Paths come from the presets and from `third_party/`.

## Distribution and packaging

The shipped artifact must run on a clean Windows 10/11 machine with nothing preinstalled: no Qt installation, no Python, no FFmpeg, no Visual C++ redistributable, no PATH entries.

- Ship a portable folder containing the executable plus all runtime files. No installer is required in v1.
- Use `windeployqt` to collect Qt DLLs and plugins. Prefer dynamic Qt libraries bundled in the package over a static Qt build.
- Ship libmpv as a DLL next to the executable. Do not rely on a system-wide mpv installation.
- Ship `yt-dlp.exe` as a standalone binary. Never ship the `.py` script and never require a Python interpreter.
- Ship `ffmpeg.exe` (and any required companion libraries) inside the package. Never resolve it through `PATH`.
- Build with the dynamic CRT (`/MD`) and bundle `vcruntime140.dll`, `vcruntime140_1.dll`, and `msvcp140.dll` in the package. Do not use `/MT`: the Qt DLLs are built against the dynamic CRT, and mixing runtimes across the DLL boundary is a known source of heap corruption.
- All third-party artifacts come from `third_party/` and are produced by `tools/fetch-deps.ps1` from the pins in `third_party/versions.json`. Do not download dependencies by hand or copy them in from a local installation.
- Resolve all third-party binary paths relative to the application executable, never from `PATH` or registry.
- Validate the package by running it on a clean Windows VM before calling a milestone done.
- Packaging is a continuous requirement, not a final step: keep the packaged folder buildable at every milestone.

## Core architecture

Keep the UI, platform-specific logic, stream extraction, and playback lifecycle separate.

Suggested modules:

- `app`: application bootstrap, wiring, `config.ini` loading, logging setup.
- `core/channel`: channel model, validation, sorting, persistence-facing operations.
- `core/platform`: platform adapter interface and platform registry.
- `platforms/twitch`, `platforms/kick`, `platforms/youtube`: URL recognition, channel identity parsing, metadata/status lookup, stream extraction, and preview capabilities.
- `core/player`: player model, player state, quality selection, and player manager.
- `core/layout`: split-tree layout model, geometry computation, and serialization.
- `players/mpv`: libmpv wrapper and rendering integration.
- `ui/channel_browser`: channel-list view and preview tiles.
- `ui/multiview`: multi-view page, pane widgets, and per-pane controls.
- `database`: SQLite access and migrations.
- `services`: background workers for extraction, status polling, and preview capture.

Use a common platform adapter interface. UI code must not contain platform-specific URL parsing or platform-specific playback logic. Avoid scattering platform checks throughout the application.

The `PlayerManager` owns active playback instances and their lifecycle. Playback instances must not be owned by a page widget, because switching between the two main views must not stop or recreate active streams.

## Main application views

The application has two independent main views. Switching between them must preserve the state and activity of the other view.

### 1. Channel browser

Purpose: browse saved channels and quickly open them in multi-view.

Requirements:

- Display all channels added by the user.
- Channels are initially displayed in two columns.
- Sort channels with online channels first, then by channel name. Sorting must be deterministic and case-insensitive for names; break ties by platform, then by channel ID.
- Each channel tile contains a preview image, channel name, platform, and online/offline indication.
- Refresh previews approximately every 5 seconds for online channels while the browser view is active. Use the two-stage pipeline described in "Preview pipeline".
- Do not create a full, audible playback session for every channel just to generate previews.
- Preview generation must be isolated from the main playback instances. Never use the multi-view players for previews.
- Preview updates must not interrupt, seek, mute, or otherwise affect streams playing in the multi-view.
- If a preview cannot be obtained, show a stable placeholder and retain the channel tile.
- Clicking the tile opens that channel in the multi-view. If the channel is already open there, focus the existing pane instead of creating a duplicate.
- Provide a clearly visible overlay action on each tile to add the channel to multi-view. This action must not also trigger the tile's normal click action.
- Adding a channel to multi-view must not require leaving the channel browser.
- Support adding channels by pasting a channel URL. Recognize the platform and parse the channel identity automatically.
- Provide a per-channel context menu with at least: open in multi-view, copy URL, remove.
- Removing a channel prompts for confirmation. Removing a channel that is currently open in multi-view also closes its pane.
- Persist the channel list locally.

### 2. Multi-view player

Purpose: watch one or more channels simultaneously in a dynamically managed tiling layout.

Requirements:

- Channels can be added from the channel browser.
- Multiple streams can play simultaneously in one application window.
- The layout behaves like a tiling window manager: panes occupy the available workspace, and users can dynamically resize and rearrange panes.
- Use a custom split-tree layout manager. All panes are children of a single stable container widget, and pane geometry is computed from the layout tree. Nested `QSplitter` instances are not the reference design.
- Adding or removing a stream must recalculate the layout without restarting or re-creating any other stream's render surface.
- Each stream pane has its own controls:
  - Play/resume.
  - Stop playback while retaining the pane/channel entry, so it can be started again.
  - Select stream quality from the available formats/qualities reported by yt-dlp.
  - Disconnect/remove the stream from the multi-view and remove its pane from the window manager, including when it is the last remaining stream.
  - Volume control.
  - Mute/unmute.
- Stopping and disconnecting are distinct operations. Stop retains the pane; disconnect destroys/removes the pane and releases its player resources.
- Quality changes apply to the selected player only. Re-extract and re-initialize only that pane; do not interrupt other streams.
- Volume and mute state are independent per stream.
- Show useful loading, playing, stopped, unavailable, and error states.
- If a stream fails, provide an error state and a retry path without crashing or disturbing other players.
- Do not persist multi-view state. The multi-view starts empty on every launch.

#### Layout model

- Model the workspace as a tree: a leaf holds one player-session ID, an internal node holds an orientation (horizontal or vertical), a ratio, and exactly two children.
- Compute pane rectangles from the tree and the container size. Do not use nested `QSplitter` widgets as the source of truth; the tree is authoritative.
- Dragging a splitter handle updates the ratio in the tree and re-lays out the panes.
- Adding a pane splits the target leaf. Removing a pane collapses its parent and gives the sibling the freed space.
- Never reparent a pane widget after creation. All panes stay in the same parent for their whole lifetime; only geometry changes.
- Keep the layout tree serializable even though v1 does not persist it, so that a future feature can store it without redesign.

#### Player lifecycle

- `Stop` keeps the session and pane, pauses playback, and releases nothing that is needed to resume.
- `Play` after `Stop`: if the resolved stream URL is older than the staleness threshold (`playback/stale_url_minutes`, default 10), re-extract before resuming; otherwise resume the existing stream.
- `Disconnect` deterministically destroys the mpv render context, releases the mpv instance, removes the pane, and updates the layout tree. No other pane may be affected.
- Pane state transitions must be explicit and testable: `Idle`, `Resolving`, `Starting`, `Playing`, `Paused`, `Stopped`, `Error`, `Unavailable`.

## Independence of the two views

This is a critical architectural requirement.

- The channel browser and multi-view are separate views over shared application services, not owners of each other's resources.
- Switching from multi-view to the channel browser must not stop, pause, mute, destroy, or recreate any active stream.
- Streams in multi-view continue playing, including audio, while the channel browser is visible.
- Switching back to multi-view must show the existing players and their current state.
- The `PlayerManager` and player render surfaces must have a lifetime independent of the currently visible page.
- Do not tie playback lifetime to `QStackedWidget` page visibility, widget destruction, or page activation/deactivation.
- While the multi-view is hidden, do not call `mpv_render_context_render`; the decoder and audio keep running. On return, resume rendering. If the platform destroyed the OpenGL context, recreate the render context without stopping playback and without an audible gap. This behavior must be proven in the libmpv spike milestone.
- Preview capture must not interfere with the audio or video state of active multi-view players.

## Platform and stream handling

- Initial platforms: Twitch, Kick, and YouTube.
- Use `yt-dlp` to inspect channels and extract playable stream formats/URLs where supported.
- Use libmpv for playback and per-player controls.
- Determine online status by periodically probing with `yt-dlp`. Do not launch a playback instance merely to check status.
- Probe each channel roughly every 60 seconds, staggered across channels, with exponential backoff on repeated failures. Never probe a channel that already has a probe in flight.
- Treat online status, stream extractability, and playback availability as separate states. A channel can be reported online while its stream is unavailable to the current extractor.
- Quality choices must be derived from the formats actually returned for that stream. Group by resolution (and frame rate where it differs meaningfully), keep the best bitrate per group, label them plainly (for example `1080p60`, `720p`, `480p`), and always offer a "best available" default. Never promise qualities the extractor did not return.
- Map a selected quality to `yt-dlp` format selection; do not hard-code format IDs.
- Handle extractor failures, expired URLs, geo/age restrictions, network failures, and platform changes gracefully.
- Do not assume that all channels are publicly playable or that all platform features remain stable.
- Supported URL forms per platform belong to the adapter, not the UI. At minimum: Twitch channel pages and `twitch.tv/<name>`; Kick channel pages and `kick.com/<name>`; YouTube `@handle`, `/channel/<id>`, `/c/<name>`, `/user/<name>`, and live watch URLs. Store a canonical channel URL plus the stable platform identifier.
- Cookies extension point: an optional `network/cookies_file` config entry that is passed to `yt-dlp` (and FFmpeg where relevant) when set. There is no authentication UI and no OAuth in v1. The interface must allow richer auth later without touching the UI.

## Preview pipeline

Two independent stages. Keep them separate and cached separately.

1. **Resolve** — obtain a preview source for a channel.
   - Prefer the platform's public thumbnail URL when the platform provides one without authentication.
   - Otherwise resolve a stream URL with `yt-dlp` and cache it with a TTL of 2–5 minutes.
   - Cache per channel. Refresh the cached source only when it expires; failing resolution must not spin.
2. **Capture** — produce the image shown in the tile.
   - Fetch the thumbnail URL, or when no thumbnail exists run `ffmpeg` for a single frame at roughly 320×180 with a short timeout (~10 s).
   - Run approximately every 5 seconds per online channel while the browser view is active.
   - Failed captures fall back to the last good image, then to the placeholder.

Limits and isolation:

- At most 3 capture jobs concurrently. At most one in-flight job per channel.
- Cancel all pending jobs when the browser view is hidden, when the channel is removed, and on application exit.
- Never allocate a libmpv instance for a preview.
- Thumbnail loading uses the network stack only; no player, no audio, no seek.

## Resource management

- Multiple simultaneous decoders and preview captures can consume significant CPU, GPU, memory, and bandwidth.
- Avoid one persistent full-resolution player per saved channel.
- Pane count is not hard-capped in v1, but the application must remain responsive and report errors instead of freezing when resources are exhausted.
- Limit preview capture concurrency and avoid overlapping refresh jobs for the same channel.
- Cancel outstanding extraction/capture jobs when a channel is removed or the application exits.
- Keep network/extraction work off the GUI thread.
- Marshal UI updates safely onto the Qt GUI thread.
- Release libmpv instances, render contexts, and associated resources deterministically when a player is disconnected.
- Ensure stopping one player does not affect any other player.

## Windows subprocess hygiene

- Start `yt-dlp` and `ffmpeg` with `CREATE_NO_WINDOW`; never flash console windows.
- Kill the whole process tree on timeout, cancellation, and application exit (for example via a Job Object).
- Capture stdout and stderr. `yt-dlp` runs in JSON output mode; parse the result off the GUI thread.
- Apply explicit timeouts to every subprocess invocation. A hung extractor must surface as a pane error, not a frozen UI.

## Data model expectations

At minimum, model these concepts separately:

- `Channel`: stable local ID, platform, canonical channel URL, platform channel identifier/name, display name, online status, and last status-check time.
- `StreamInfo`: available formats/qualities and extracted stream information for a particular playback attempt.
- `PlayerSession`: unique session ID, channel ID, playback state, selected quality, volume, mute state, and associated libmpv instance.
- `LayoutNode`: split orientation/ratio and references to child panes or player-session IDs.

Do not use a channel ID as the player-session ID. The model must allow the same channel to be opened in more than one session later, even though v1 does not expose duplicate playback.

Persistence:

- SQLite database at `%LOCALAPPDATA%\StreamViewer\channels.db`.
- Versioned schema with migrations; the schema version is stored in the database.
- Only the channel list is persisted in v1. Multi-view state and playback are not.

## Configuration file

- Location: `config.ini` next to the executable. If that location is not writable, use `%LOCALAPPDATA%\StreamViewer\config.ini`.
- Created with documented defaults on first start. Missing keys fall back to defaults; unknown keys are preserved.
- No settings UI in v1; editing the file requires a restart.

| Section | Key | Default | Meaning |
| --- | --- | --- | --- |
| `ui` | `columns` | `2` | Channel browser column count. |
| `preview` | `interval_ms` | `5000` | Preview refresh interval. |
| `preview` | `concurrency` | `3` | Maximum concurrent capture jobs. |
| `preview` | `resolve_ttl_minutes` | `3` | Cache lifetime for a resolved preview source. |
| `status` | `interval_seconds` | `60` | Online-status probe interval per channel. |
| `media` | `ytdlp_path` | *(empty)* | Override for `yt-dlp.exe`; empty means next to the executable. |
| `media` | `ffmpeg_path` | *(empty)* | Override for `ffmpeg.exe`; empty means next to the executable. |
| `playback` | `default_quality` | `best` | Initial quality selection. |
| `playback` | `stale_url_minutes` | `10` | Age after which a resolved URL must be re-extracted. |
| `network` | `cookies_file` | *(empty)* | Optional cookies file passed to extractors. |
| `logging` | `level` | `info` | `error`, `warn`, `info`, or `debug`. |

## Logging and diagnostics

- Log files go to `%LOCALAPPDATA%\StreamViewer\logs` with rotation and a small retention limit.
- Log level comes from `config.ini`.
- Every failed `yt-dlp` or FFmpeg invocation is logged with its command line, exit code, and a bounded amount of stderr.
- Pane errors surface both in the UI and in the log with enough context to diagnose them.

## UI and interaction principles

- Keep the interface responsive while extraction, status checks, and preview capture run asynchronously.
- Make the distinction between Stop and Disconnect clear to the user.
- Make the add-to-multi-view overlay action discoverable and ensure it does not conflict with opening the channel.
- Use clear status indicators and actionable error messages.
- Support keyboard navigation and sensible focus behavior for controls.
- The initial channel browser uses two columns, but avoid data/layout structures that prevent configurable column counts later.

## Initial implementation milestones

1. Application shell and build tooling: Qt 6 Widgets + CMake presets, `tools/setup-machine.ps1` and `tools/fetch-deps.ps1` producing a reproducible `third_party/`, `config.ini` loading, logging, and a packaged portable folder that starts on a clean machine.
2. libmpv spike: prove that two independent libmpv render contexts can be displayed in one Qt window, and that hiding the view stops rendering while audio keeps playing and rendering resumes without a playback restart.
3. Custom split-tree layout with per-pane play, stop, quality, disconnect, volume, and mute controls.
4. View independence: verify streams keep playing with audio while the channel browser is shown.
5. yt-dlp integration: stream extraction, quality enumeration, and staggered online-status probing.
6. Channel URL parsing, SQLite persistence, and channel removal.
7. Two-column channel browser with the two-stage preview pipeline.
8. Error handling, resource cleanup, and final portable packaging validated on a clean Windows VM.

## Acceptance criteria

The initial implementation is not complete until all of the following are demonstrated:

- A channel can be added using its URL and is saved locally.
- A channel can be removed, and removing an open channel also closes its pane.
- The channel browser displays channels in two columns, online first, then alphabetically by name.
- Online channel previews refresh approximately every five seconds without starting audible full playback sessions for every saved channel.
- Clicking a tile opens the channel in multi-view; opening it again focuses the existing pane.
- The overlay action adds the channel to multi-view without opening it twice and without triggering the tile click.
- At least two independent streams play simultaneously in separate resizable panes.
- Each pane supports play, stop, quality selection where multiple qualities are available, disconnect, volume, and mute.
- Resizing a split does not restart any stream.
- Disconnecting the last pane leaves a valid empty multi-view state.
- Switching to the channel browser does not stop or pause multi-view streams; their audio continues.
- Returning to multi-view restores the existing panes and their current playback state.
- Removing or stopping one stream does not interrupt any other stream.
- Network/extraction failures are handled without freezing or crashing the UI.
- The packaged application folder runs on a clean Windows 10/11 VM with no Qt, Python, FFmpeg, or redistributable installed.

## Testing

- Framework: Qt Test. Tests are built as separate CMake targets and are not required in the shipped package.
- Pure-logic unit tests: URL recognition and channel identity parsing per platform, sorting (online first, then case-insensitive name, then platform/ID), duplicate detection, quality mapping from a format list, layout-tree operations (split, remove, collapse, ratios, rectangle computation), staleness policy.
- `PlayerManager` is tested against an `IPlayerBackend` interface with a fake implementation; the real libmpv backend is exercised through the integration spike only.
- Persistence tests use a temporary database file and cover migrations.
- No CI in v1; tests must run locally from the build directory.

## Known platform limitations

- The pinned libmpv build imports `vulkan-1.dll` at load time and renders through OpenGL. A machine without a Vulkan loader, or without an OpenGL-capable display driver, cannot start playback; the portable package does not ship a software OpenGL fallback.
- YouTube channels are extracted through their `/live` URL, so a channel that is not currently broadcasting reports as offline instead of opening an older upload.
- Kick does not expose an unauthenticated thumbnail URL, so Kick previews always use the FFmpeg single-frame fallback.

## Git and commit conventions

### Workflow

- Trunk-based development. `main` is always buildable and test-passing.
- Do risky or exploratory work (libmpv spike, layout experiments) on a short-lived branch, then merge back quickly. Branch names: `spike/<topic>`, `feat/<topic>`, `fix/<topic>`.
- Keep branches short-lived; do not accumulate long-running divergent branches.
- Tag milestone completions on `main`: `v0.1.0-m1`, `v0.1.0-m2`, and so on, matching the milestone list in this document.

### Atomic commits

- One logical change per commit. A commit must build and keep the existing tests green.
- Do not mix refactoring, formatting, and behavior changes in the same commit.
- Prefer several small, coherent commits over one large one. "Convenient commit" means reviewable in isolation and revertable without breaking unrelated code.
- Stage files explicitly by path. Never use `git add -A`, `git add .`, or `git commit -a`, so that unrelated user changes are never swept in.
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
- Do not commit third-party binaries (`yt-dlp.exe`, `ffmpeg.exe`, libmpv DLLs) into Git. `tools/fetch-deps.ps1` downloads pinned versions into `third_party/`; the pins and their SHA-256 hashes are committed in `third_party/versions.json`.
- Do not commit cookies files, tokens, credentials, or the local database.
- Local commits and rollbacks of your own work are autonomous (see above). Pushing, force-pushing, amending pushed commits, rewriting shared history, and changing remotes require an explicit request.

## Development guidelines

- Prefer small, testable components with explicit ownership and lifecycle rules.
- Keep platform-specific code behind adapter interfaces.
- Keep blocking work off the GUI thread.
- Document any platform-specific limitations discovered during implementation in this file.
- Do not introduce a browser engine or authentication system unless a concrete requirement makes it necessary.
- Anything that differs from the fixed decisions above is a change to this document first, then to the code.

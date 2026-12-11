# AGENTS.md — Stream Viewer

## Project goal

Build a local Windows desktop application for browsing and watching live streams from multiple platforms. The initial supported platforms are Twitch, Kick, and YouTube. The architecture must allow additional platform adapters to be added without changing the UI or player-management core.

## Technology decisions

- Language: C++.
- GUI: Qt 6 Widgets.
- Build system: CMake.
- Video playback: libmpv, using its render API where practical.
- Stream URL and metadata extraction: yt-dlp.
- Local persistence: SQLite.
- Initial target: Windows 10/11.
- No webview, embedded Chromium, application backend, account system, or OAuth integration is required for the initial version.
- Keep an extension point for supplying cookies/authentication later, but do not implement an authentication UI in the initial version.

## Core architecture

Keep the UI, platform-specific logic, stream extraction, and playback lifecycle separate.

Suggested modules:

- `core/channel`: channel model, validation, sorting, persistence-facing operations.
- `core/platform`: platform adapter interface and platform registry.
- `platforms/twitch`, `platforms/kick`, `platforms/youtube`: URL recognition, channel identity parsing, metadata/status lookup, stream extraction, and preview capabilities.
- `core/player`: player model, player state, quality selection, and player manager.
- `players/mpv`: libmpv wrapper and rendering integration.
- `ui/channel_browser`: channel-list view and preview tiles.
- `ui/multiview`: independent multi-view page and tiling layout manager.
- `database`: SQLite access and migrations.

Use a common platform adapter interface. UI code must not contain platform-specific URL parsing or platform-specific playback logic. Avoid scattering platform checks throughout the application.

The `PlayerManager` owns active playback instances and their lifecycle. Playback instances must not be owned by a page widget, because switching between the two main views must not stop or recreate active streams.

## Main application views

The application has two independent main views. Switching between them must preserve the state and activity of the other view.

### 1. Channel browser

Purpose: browse saved channels and quickly open or add them to multi-view.

Requirements:

- Display all channels added by the user.
- Channels are initially displayed in two columns.
- Sort channels with online channels first, then sort by channel name. Sorting should be deterministic and case-insensitive for names.
- Each channel tile contains a preview image, channel name, platform, and online/offline indication.
- The preview is a still frame obtained from the channel's live stream, refreshed approximately every 5 seconds while the channel is online and the browser view is active.
- Do not create a full, audible playback session for every channel just to generate previews.
- Preview generation must be isolated from the main playback instances. Prefer a lightweight snapshot/extraction path using yt-dlp/FFmpeg or a dedicated muted, short-lived capture mechanism, subject to platform support and resource limits.
- Preview updates must not interrupt, seek, mute, or otherwise affect streams playing in the multi-view.
- If a preview cannot be obtained, show a stable placeholder and retain the channel tile.
- Clicking the preview/tile opens that channel in the multi-view as a normal playback item. If the channel is already present there, focus/select the existing item rather than creating a duplicate.
- Provide a clearly visible overlay action on each preview tile to add the channel to multi-view. This action must not trigger the tile's normal click action as well.
- Adding a channel to multi-view must not require leaving the channel browser.
- Support adding channels by pasting a channel URL. Recognize the platform and parse the channel identity automatically.
- Persist the channel list locally.

### 2. Multi-view player

Purpose: watch one or more channels simultaneously in a dynamically managed tiling layout.

Requirements:

- Channels can be added from the channel browser.
- Multiple streams can play simultaneously in one application window.
- The layout behaves like a tiling window manager: stream panes occupy the available workspace, and users can dynamically resize and rearrange panes.
- Use split containers (for example, nested `QSplitter` instances) or an equivalent layout model. Do not hard-code a fixed grid as the only layout.
- Adding or removing a stream must recalculate the layout without unnecessarily restarting other streams.
- Each stream pane has its own controls:
  - Play/resume.
  - Stop playback while retaining the pane/channel entry, so it can be started again.
  - Select stream quality from the available formats/qualities reported by yt-dlp.
  - Disconnect/remove the stream from the multi-view and remove its pane from the window manager, including when it is the last remaining stream.
  - Volume control.
  - Mute/unmute.
- Stopping and disconnecting are distinct operations. Stop retains the pane; disconnect destroys/removes the pane and releases its player resources.
- Quality changes should apply to the selected player only. Reopen/reconfigure only that stream when required; do not interrupt other streams.
- Volume and mute state are independent per stream.
- Show useful loading, playing, stopped, unavailable, and error states.
- If a stream fails, provide an error state and a retry path without crashing or disturbing other players.
- Persist useful multi-view state and layout where practical, but do not require automatic restoration of active playback in the initial milestone.

## Independence of the two views

This is a critical architectural requirement.

- The channel browser and multi-view are separate views over shared application services, not owners of each other's resources.
- Switching from multi-view to the channel browser must not stop, pause, mute, destroy, or recreate any active stream.
- Streams in multi-view continue playing, including audio, while the channel browser is visible.
- Switching back to multi-view must show the existing players and their current state.
- The `PlayerManager` and player render surfaces must have a lifetime independent of the currently visible page.
- Do not tie playback lifetime to `QStackedWidget` page visibility, widget destruction, or page activation/deactivation.
- Ensure hidden multi-view widgets do not accidentally cause playback teardown. If rendering surfaces need special handling while hidden, preserve decoder/playback state and restore rendering when the view becomes visible.
- Preview capture must not interfere with the audio or video state of active multi-view players.

## Platform and stream handling

- Initial platforms: Twitch, Kick, and YouTube.
- Use yt-dlp to inspect channels and extract playable stream formats/URLs where supported.
- Use libmpv for playback and per-player controls.
- Prefer platform APIs or lightweight metadata extraction for online status; do not launch a full playback instance merely to check status.
- Treat online status, stream extractability, and playback availability as separate states. A channel can be reported online while its stream is unavailable to the current extractor.
- Quality choices must be derived from the formats actually available for that stream. Do not promise qualities that are not returned by the extractor.
- Handle extractor failures, expired URLs, geo/age restrictions, network failures, and platform changes gracefully.
- Do not assume that all channels are publicly playable or that all platform features remain stable.

## Resource management

- Multiple simultaneous decoders and preview captures can consume significant CPU, GPU, memory, and bandwidth.
- Avoid one persistent full-resolution player per saved channel.
- Limit preview capture concurrency and avoid overlapping refresh jobs for the same channel.
- Cancel outstanding extraction/capture jobs when a channel is removed or the application exits.
- Keep network/extraction work off the GUI thread.
- Marshal UI updates safely onto the Qt GUI thread.
- Release libmpv instances, render contexts, and associated resources deterministically when a player is disconnected.
- Ensure stopping one player does not affect any other player.

## Data model expectations

At minimum, model these concepts separately:

- `Channel`: stable local ID, platform, canonical channel URL, platform channel identifier/name, display name, online status, and last status-check time.
- `StreamInfo`: available formats/qualities and extracted stream information for a particular playback attempt.
- `PlayerSession`: unique session ID, channel ID, playback state, selected quality, volume, mute state, and associated libmpv instance.
- `LayoutNode`: split orientation/ratio and references to child panes or player-session IDs.

Do not use a channel ID as the player-session ID: the same channel may eventually be opened in more than one context or session. For the initial UI, prevent accidental duplicate additions to multi-view unless the user explicitly requests duplicate playback.

## UI and interaction principles

- Keep the interface responsive while extraction, status checks, and preview capture run asynchronously.
- Make the distinction between Stop and Disconnect clear to the user.
- Make the add-to-multi-view overlay action discoverable and ensure it does not conflict with opening the channel.
- Use clear status indicators and actionable error messages.
- Support keyboard navigation and sensible focus behavior for controls.
- The initial channel browser uses two columns, but avoid data/layout structures that prevent configurable column counts later.

## Initial implementation milestones

1. Create the Qt 6 Widgets/CMake application shell for Windows.
2. Implement a libmpv wrapper and prove that two independent libmpv render instances can be displayed in one Qt window.
3. Implement a resizable tiling workspace and per-player play, stop, disconnect, volume, and mute controls.
4. Verify that streams continue playing with audio when switching to the channel-browser view and back.
5. Integrate yt-dlp for Twitch, Kick, and YouTube stream extraction and quality enumeration.
6. Implement channel URL parsing, local SQLite persistence, and online-status updates.
7. Implement the two-column channel browser and isolated five-second preview refresh pipeline.
8. Add error handling, resource limits, cleanup, and Windows packaging.

## Acceptance criteria

The initial implementation is not complete until all of the following are demonstrated:

- A channel can be added using its URL and is saved locally.
- The channel browser displays channels in two columns, online first, then alphabetically by name.
- Online channel previews refresh approximately every five seconds without starting audible full playback sessions for every saved channel.
- Clicking a preview opens the channel in multi-view.
- The overlay action adds the channel to multi-view without opening it twice or triggering the tile click.
- At least two independent streams can play simultaneously in separate resizable panes.
- Each pane supports play, stop, quality selection where multiple qualities are available, disconnect, volume, and mute.
- Disconnecting the last pane leaves a valid empty multi-view state.
- Switching to the channel browser does not stop or pause multi-view streams; their audio continues.
- Returning to multi-view restores the existing panes and their current playback state.
- Removing or stopping one stream does not interrupt any other stream.
- Network/extraction failures are handled without freezing or crashing the UI.

## Development guidelines

- Prefer small, testable components with explicit ownership and lifecycle rules.
- Keep platform-specific code behind adapter interfaces.
- Keep blocking work off the GUI thread.
- Add tests for URL recognition, sorting, duplicate handling, player lifecycle, and layout-tree operations.
- Document any platform-specific limitations discovered during implementation.
- Do not introduce a browser engine or authentication system unless a concrete requirement makes it necessary.

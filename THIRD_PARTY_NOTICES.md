# Third-party software notices

StreamViewer redistributes the third-party components below. Each component remains under its own license; StreamViewer's GPL-3.0-only license does not replace or relicense these components.

This inventory reflects the pinned versions and packaging scripts in this repository. Where an upstream binary is a prebuilt bundle, its exact internal build configuration and complete source provenance should be retained with each release.

## Runtime components

| Component | Pinned version / build | License and notes |
| --- | --- | --- |
| Qt 6 framework (Core, Gui, Widgets, Network, Sql, Concurrent, OpenGLWidgets) | 6.12.1 | LGPL-3.0. Qt's licensing documentation also identifies module-specific GPL exceptions and third-party code; the modules used here are from the LGPL-eligible Qt framework set. See [Qt licensing](https://doc.qt.io/qt-6.12/licensing.html), [Qt third-party code](https://doc.qt.io/qt-6.12/licenses-used-in-qt.html), and the [Qt 6.12 SBOM information](https://doc.qt.io/qt-6.12/licensing.html). |
| Qt Image Formats WebP plugin / libwebp | 6.12.1 addon | Qt plugin licensing applies to the plugin; libwebp is BSD-3-Clause. See [libwebp](https://chromium.googlesource.com/webm/libwebp/). License text: [BSD-3-Clause-libwebp.txt](third_party/licenses/BSD-3-Clause-libwebp.txt). |
| libmpv | shinchiro Windows build 20261210; mpv revision afd386480c | mpv core is LGPL-2.1-or-later; enabling mpv's GPL code makes the resulting libmpv build GPL-2.0-or-later. The bundled build is treated as GPL-2.0-or-later. See [mpv](https://github.com/mpv-player/mpv) and the [pinned build recipe](https://github.com/shinchiro/mpv-winbuild-cmake/tree/75033c1). |
| FFmpeg | shinchiro Windows build 20261210; revision a08586ab6 | Built with `--enable-gpl` and `--enable-version3`; the resulting FFmpeg build is GPL-3.0-or-later. FFmpeg identifies x264, x265 and librubberband as GPLv2-or-later compatible libraries; the version-3 option selects the GPLv3 license variant for the combined FFmpeg build. See [FFmpeg licensing](https://ffmpeg.org/doxygen/trunk/md_LICENSE.html), [FFmpeg](https://github.com/FFmpeg/FFmpeg/tree/a08586ab6) and the [pinned build recipe](https://github.com/shinchiro/mpv-winbuild-cmake/tree/75033c1). |
| x264 | Included in the FFmpeg build | GPL-2.0-or-later according to FFmpeg's external-library licensing notes. See [x264 licensing](https://x264.org/licensing/) and [FFmpeg's compatibility notes](https://ffmpeg.org/doxygen/trunk/md_LICENSE.html). |
| x265 | Included in the FFmpeg build | GPL-2.0-or-later. See [x265](https://github.com/Multicorewareinc/x265) and [FFmpeg's compatibility notes](https://ffmpeg.org/doxygen/trunk/md_LICENSE.html). |
| Rubber Band Library | Included in the FFmpeg build | GPL-2.0-or-later. See [Rubber Band licensing](https://breakfastquay.com/rubberband/license.html) and [FFmpeg's compatibility notes](https://ffmpeg.org/doxygen/trunk/md_LICENSE.html). |
| yt-dlp | 2026.12.06 standalone PyInstaller executable | yt-dlp's source is Unlicense, but the PyInstaller executable includes GPL-3.0-or-later code and other third-party components. The executable is therefore distributed with the bundled third-party notices from the exact pinned release. See [yt-dlp licensing](https://github.com/yt-dlp/yt-dlp#licensing). |
| SQLite | 3.55.0 amalgamation | Public domain. See [SQLite copyright](https://sqlite.org/copyright.html) and [SQLite-Public-Domain.txt](third_party/licenses/SQLite-Public-Domain.txt). |
| Microsoft Visual C++ runtime | Visual Studio 2022 / MSVC v143 | Proprietary Microsoft runtime DLLs redistributed under Microsoft's Visual Studio redistribution terms. See [Microsoft-Visual-Cpp-Runtime.txt](third_party/licenses/Microsoft-Visual-Cpp-Runtime.txt). |

## Build-time-only tools

| Component | Version | License / distribution status |
| --- | --- | --- |
| 7-Zip standalone extractor (7zr.exe) | 26.04 | Used only by `tools/fetch-deps.ps1` to unpack dependency archives. It is not copied into the application package, so its license is not part of the runtime package notices. |

## License texts

The `third_party/licenses/` directory contains the relevant GPL, LGPL, BSD and Unlicense texts, plus the complete third-party license notice file shipped by yt-dlp 2026.12.06.

- [GPL-3.0](third_party/licenses/GPL-3.0.txt)
- [GPL-2.0](third_party/licenses/GPL-2.0.txt)
- [LGPL-3.0](third_party/licenses/LGPL-3.0.txt)
- [LGPL-2.1](third_party/licenses/LGPL-2.1.txt)
- [libwebp BSD-3-Clause](third_party/licenses/BSD-3-Clause-libwebp.txt)
- [yt-dlp Unlicense](third_party/licenses/Unlicense-yt-dlp.txt)
- [yt-dlp bundled third-party notices](third_party/licenses/yt-dlp-THIRD_PARTY_LICENSES.txt)

## Corresponding source

For GPL-covered binaries, the corresponding source must be made available as required by the applicable GPL version. The pinned media-engine build recipe and source revisions are:

- [mpv build recipe at 75033c1](https://github.com/shinchiro/mpv-winbuild-cmake/tree/75033c1)
- [mpv source revision afd386480c](https://github.com/mpv-player/mpv/tree/afd386480c)
- [FFmpeg source revision a08586ab6](https://github.com/FFmpeg/FFmpeg/tree/a08586ab6)
- [yt-dlp source release 2026.12.06](https://github.com/yt-dlp/yt-dlp/tree/2026.12.06)

For each binary release, publish or link the exact corresponding source and build scripts for the binaries actually included in that release. A link to an upstream project homepage alone is not sufficient if it does not identify the exact source used.

Qt is dynamically linked and its plugins are separate DLLs. When redistributing the Qt binaries, comply with LGPL-3.0 requirements, including providing the corresponding Qt source for the exact version (including any patches), preserving users' ability to replace/relink the LGPL libraries, and retaining the relevant notices. The package script copies the Qt SBOM into `licenses/qt-sbom` when the installed Qt kit provides it. See [Qt's LGPL obligations](https://www.qt.io/development/open-source-lgpl-obligations).

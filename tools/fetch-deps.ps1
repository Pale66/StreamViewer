#Requires -Version 7.0
<#
.SYNOPSIS
    Downloads the pinned build dependencies into the repository-local third_party/ folder.

.DESCRIPTION
    Installs nothing system-wide. Everything lands in third_party/, which is
    git-ignored except for third_party/versions.json.

    Produces:
      third_party/qt/current                 junction to the pinned Qt kit
      third_party/libmpv                     headers, libmpv-2.dll, libmpv.lib
      third_party/ffmpeg/bin/ffmpeg.exe      preview frame capture
      third_party/sqlite                     SQLite amalgamation
      third_party/bin/yt-dlp.exe             stream extraction
      third_party/webview2/sdk               WebView2 SDK headers and loader
      third_party/webview2/runtime           fixed-version WebView2 runtime
      third_party/.stamp                     record of what was installed

    Re-running is cheap: cached archives and installed folders are reused.

.PARAMETER Force
    Re-download archives and reinstall Qt even when the pinned version is present.

.PARAMETER SkipQt
    Skip the Qt download (useful when only the small binaries are needed).

.PARAMETER SkipBinaries
    Skip libmpv, ffmpeg, yt-dlp, SQLite and WebView2.

.EXAMPLE
    pwsh -File tools/fetch-deps.ps1
    pwsh -File tools/fetch-deps.ps1 -Force
#>
[CmdletBinding()]
param(
    [switch]$Force,
    [switch]$SkipQt,
    [switch]$SkipBinaries
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ThirdParty = Join-Path $RepoRoot 'third_party'
$VersionsPath = Join-Path $ThirdParty 'versions.json'
$StampPath = Join-Path $ThirdParty '.stamp'
$CacheDir = Join-Path $ThirdParty 'cache'
$QtRoot = Join-Path $ThirdParty 'qt'
$LibmpvDir = Join-Path $ThirdParty 'libmpv'
$FfmpegDir = Join-Path $ThirdParty 'ffmpeg'
$SqliteDir = Join-Path $ThirdParty 'sqlite'
$WebView2Dir = Join-Path $ThirdParty 'webview2'
$BinDir = Join-Path $ThirdParty 'bin'

function Write-Step([string]$Message) {
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Write-Warn([string]$Message) {
    Write-Host "!!! $Message" -ForegroundColor Yellow
}

function Get-Sha256([string]$Path) {
    return (Get-FileHash -Algorithm SHA256 -Path $Path).Hash.ToLowerInvariant()
}

function Get-FileFromUrl([string]$Url, [string]$Destination) {
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        try {
            Write-Step "downloading $Url (attempt $attempt)"
            Invoke-WebRequest -Uri $Url -OutFile $Destination -UseBasicParsing
            return
        } catch {
            if ($attempt -eq 3) { throw }
            Start-Sleep -Seconds (5 * $attempt)
        }
    }
}

function Get-PinnedDownload([string]$Url, [string]$Destination, [string]$ExpectedSha256) {
    if ((Test-Path $Destination) -and -not $Force) {
        if ((Get-Sha256 $Destination) -eq $ExpectedSha256) {
            Write-Step "cached $(Split-Path $Destination -Leaf)"
            return
        }
        Write-Warn "cached $(Split-Path $Destination -Leaf) does not match the pinned hash, downloading again"
        Remove-Item $Destination -Force
    }

    Get-FileFromUrl $Url $Destination

    $actual = Get-Sha256 $Destination
    if ($actual -ne $ExpectedSha256) {
        Remove-Item $Destination -Force
        throw "SHA256 mismatch for $Url`n  expected: $ExpectedSha256`n  actual:   $actual"
    }
}

function Expand-SevenZip([string]$Archive, [string]$Destination, [switch]$KeepDestination) {
    if ((Test-Path $Destination) -and -not $KeepDestination) { Remove-Item $Destination -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $Destination | Out-Null
    & $script:SevenZipExe x $Archive "-o$Destination" -y | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Failed to extract $Archive." }
}

function Flatten-SingleSubdirectory([string]$Directory) {
    $files = @(Get-ChildItem $Directory -File -Force -ErrorAction SilentlyContinue)
    $dirs = @(Get-ChildItem $Directory -Directory -Force -ErrorAction SilentlyContinue)
    if ($files.Count -eq 0 -and $dirs.Count -eq 1) {
        $inner = $dirs[0].FullName
        Get-ChildItem $inner -Force | Move-Item -Destination $Directory -Force
        Remove-Item $inner -Recurse -Force
    }
}

function Find-MsvcTool([string]$ToolName) {
    $roots = @(
        (Join-Path ${env:ProgramFiles} 'Microsoft Visual Studio\2022'),
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\2022')
    )
    foreach ($root in $roots) {
        if (-not (Test-Path $root)) { continue }
        $hit = Get-ChildItem $root -Filter $ToolName -Recurse -Depth 10 -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match 'Hostx64\\x64\\' } |
            Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

function New-ImportLibrary([string]$DllPath, [string]$OutLib) {
    $dumpbin = Find-MsvcTool 'dumpbin.exe'
    $libExe = Find-MsvcTool 'lib.exe'
    if (-not $dumpbin -or -not $libExe) { return $false }

    Write-Step "reading exports from $(Split-Path $DllPath -Leaf)"
    $dumpbinOutput = & $dumpbin /nologo /exports $DllPath
    if ($LASTEXITCODE -ne 0) { throw "dumpbin failed for $DllPath." }

    $exportNames = @(
        foreach ($line in $dumpbinOutput) {
            if ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(\S+)\s*$') {
                $matches[1]
            }
        }
    )
    if ($exportNames.Count -eq 0) { throw "No exported symbols found in $DllPath." }

    $defPath = [System.IO.Path]::ChangeExtension($OutLib, '.def')
    $defLines = @("LIBRARY $(Split-Path $DllPath -Leaf)", 'EXPORTS') + ($exportNames | ForEach-Object { "  $_" })
    Set-Content -Path $defPath -Value $defLines -Encoding ascii

    Write-Step "generating $(Split-Path $OutLib -Leaf) from $($exportNames.Count) exports"
    & $libExe "/def:$defPath" '/machine:x64' "/out:$OutLib" | Out-Null
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $OutLib)) {
        throw 'Failed to generate the MSVC import library for libmpv.'
    }
    return $true
}

function Set-QtCurrentJunction([string]$Link, [string]$Target) {
    if (Test-Path $Link) {
        $item = Get-Item $Link -Force
        if ($item.LinkType -eq 'Junction' -and @($item.Target) -contains $Target) { return }
        if ($item.LinkType -eq 'Junction') {
            & cmd /c rmdir "$Link" | Out-Null
        } else {
            throw "$Link exists and is not a junction. Remove it manually and re-run."
        }
    }
    Write-Step "linking $Link -> $Target"
    New-Item -ItemType Junction -Path $Link -Target $Target | Out-Null
}

function Get-QtRepoUrl {
    $qt = $script:Versions.qt
    return "https://download.qt.io/online/qtsdkrepository/$($qt.host)_x86/$($qt.target)/$($qt.repoFolder)/$($qt.archFolder)/"
}

function Get-QtArchive([string]$RepoUrl, [string]$PackageName, [string]$PackageVersion, [string]$ArchiveName) {
    # Qt publishes every archive under <packageVersion><archiveName>, with a
    # sibling .sha1 file. Verify against that checksum before extracting.
    $fileName = "$PackageVersion$ArchiveName"
    $destination = Join-Path $CacheDir $fileName
    $sha1Path = "$destination.sha1"

    if ((Test-Path $destination) -and -not $Force) {
        Write-Step "cached $fileName"
    } else {
        Get-FileFromUrl "$RepoUrl$PackageName/$fileName" $destination
    }

    Get-FileFromUrl "$RepoUrl$PackageName/$fileName.sha1" $sha1Path
    $expected = (Get-Content $sha1Path -Raw).Trim().ToLowerInvariant()
    $actual = (Get-FileHash -Algorithm SHA1 -Path $destination).Hash.ToLowerInvariant()
    if ($actual -ne $expected) {
        Remove-Item $destination -Force
        throw "SHA1 mismatch for $fileName`n  expected: $expected`n  actual:   $actual"
    }

    return $destination
}

function Install-QtPackage {
    param(
        [xml]$Metadata,
        [string]$RepoUrl,
        [string]$PackageName,
        [string]$PackageVersion,
        [string]$Destination
    )

    $package = @($Metadata.Updates.PackageUpdate) | Where-Object { $_.Name -eq $PackageName }
    if (-not $package) {
        throw "Package $PackageName was not found in $($RepoUrl)Updates.xml. Qt changed the repository layout; update tools/fetch-deps.ps1."
    }
    if ($package.Version -ne $PackageVersion) {
        throw "Qt package $PackageName has version $($package.Version), but third_party/versions.json pins $PackageVersion. Update the pin deliberately and re-run."
    }

    $archives = @($package.DownloadableArchives -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    if ($archives.Count -eq 0) {
        throw "Package $PackageName lists no downloadable archives."
    }

    foreach ($archiveName in $archives) {
        $archivePath = Get-QtArchive $RepoUrl $PackageName $PackageVersion $archiveName
        Write-Step "extracting $archiveName"
        Expand-SevenZip $archivePath $Destination -KeepDestination
    }
}

function Install-Qt {
    $qt = $script:Versions.qt
    $qtKit = Join-Path $QtRoot (Join-Path $qt.version $qt.archDir)
    $qtMarker = Join-Path $qtKit 'bin\qmake.exe'
    $qtConfig = Join-Path $qtKit 'lib\cmake\Qt6\Qt6Config.cmake'
    # Platform profile images are WebP. The plugin ships in a separate addon
    # package, so its presence decides whether the kit is complete.
    $qtWebpPlugin = Join-Path $qtKit 'plugins\imageformats\qwebp.dll'

    $baseInstalled = (Test-Path $qtMarker) -and (Test-Path $qtConfig)
    if ($baseInstalled -and (Test-Path $qtWebpPlugin) -and -not $Force) {
        Write-Step "Qt $($qt.version) $($qt.archDir): already installed"
        return $qtKit
    }

    $repoUrl = Get-QtRepoUrl
    $metadataPath = Join-Path $CacheDir 'qt-Updates.xml'
    Write-Step 'reading Qt package metadata'
    Get-FileFromUrl ($repoUrl + 'Updates.xml') $metadataPath

    [xml]$metadata = Get-Content $metadataPath -Raw

    if (-not $baseInstalled -or $Force) {
        if (Test-Path $qtKit) { Remove-Item $qtKit -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $qtKit | Out-Null
        Install-QtPackage $metadata $repoUrl $qt.package $qt.packageVersion $qtKit
    } else {
        Write-Step "Qt $($qt.version) base: already installed"
    }

    foreach ($addon in @($qt.addons)) {
        if ($null -eq $addon) { continue }
        Install-QtPackage $metadata $repoUrl $addon.package $addon.packageVersion $qtKit
    }

    if (-not (Test-Path $qtMarker) -or -not (Test-Path $qtConfig)) {
        throw "Qt was extracted to $qtKit, but bin\qmake.exe or lib\cmake\Qt6\Qt6Config.cmake is missing. The archive layout changed; update tools/fetch-deps.ps1."
    }
    if (-not (Test-Path $qtWebpPlugin)) {
        throw "Qt image formats plugin (plugins\imageformats\qwebp.dll) is missing from $qtKit. Platform avatars cannot be decoded without it."
    }

    return $qtKit
}

if (-not (Test-Path $VersionsPath)) {
    throw "Missing $VersionsPath."
}

$script:Versions = Get-Content $VersionsPath -Raw | ConvertFrom-Json
New-Item -ItemType Directory -Force -Path $ThirdParty, $CacheDir, $BinDir | Out-Null

# 7-Zip extraction. The published Qt, mpv and ffmpeg archives use compression
# filters that Expand-Archive cannot read, so everything goes through the
# pinned standalone 7zr.exe.
if (-not $SkipQt -or -not $SkipBinaries) {
    $sevenZip = $script:Versions.sevenzip
    $script:SevenZipExe = Join-Path $CacheDir $sevenZip.archive
    Get-PinnedDownload $sevenZip.url $script:SevenZipExe $sevenZip.sha256
}

# ---------------------------------------------------------------- Qt
if ($SkipQt) {
    Write-Step 'Qt: skipped'
} else {
    $qtKit = Install-Qt
    Set-QtCurrentJunction (Join-Path $QtRoot 'current') $qtKit
}

# ---------------------------------------------------------------- binaries
if ($SkipBinaries) {
    Write-Step 'libmpv, ffmpeg, yt-dlp, sqlite: skipped'
} else {
    # libmpv
    $mpv = $script:Versions.libmpv
    $mpvArchive = Join-Path $CacheDir $mpv.archive
    Get-PinnedDownload $mpv.url $mpvArchive $mpv.sha256

    $mpvMarker = Join-Path $LibmpvDir 'libmpv-2.dll'
    if ($Force -or -not (Test-Path $mpvMarker)) {
        Write-Step "extracting $($mpv.archive)"
        Expand-SevenZip $mpvArchive $LibmpvDir
        Flatten-SingleSubdirectory $LibmpvDir
    } else {
        Write-Step "libmpv $($mpv.version): already extracted"
    }

    $mpvDll = Get-ChildItem $LibmpvDir -Filter 'libmpv*.dll' -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
    $mpvInclude = Join-Path $LibmpvDir 'include\mpv\client.h'
    if (-not $mpvDll -or -not (Test-Path $mpvInclude)) {
        throw "Unexpected libmpv archive layout in $LibmpvDir. Expected include\mpv\client.h and libmpv*.dll; update tools/fetch-deps.ps1 if the package layout changed."
    }

    # MSVC import library. The package ships a MinGW import library only, so the
    # exports are read from the DLL with dumpbin and turned into a .def.
    $importLib = Join-Path $LibmpvDir 'libmpv.lib'
    if ($Force -or -not (Test-Path $importLib)) {
        $created = New-ImportLibrary -DllPath $mpvDll.FullName -OutLib $importLib
        if (-not $created) {
            Write-Warn 'MSVC tools (dumpbin.exe, lib.exe) not found: run tools/setup-machine.ps1, then re-run this script to generate libmpv.lib'
        }
    }

    # ffmpeg
    $ff = $script:Versions.ffmpeg
    $ffArchive = Join-Path $CacheDir $ff.archive
    Get-PinnedDownload $ff.url $ffArchive $ff.sha256

    $ffExe = Join-Path $FfmpegDir 'bin\ffmpeg.exe'
    if ($Force -or -not (Test-Path $ffExe)) {
        Write-Step "extracting $($ff.archive)"
        Expand-SevenZip $ffArchive $FfmpegDir
        Flatten-SingleSubdirectory $FfmpegDir
        $found = Get-ChildItem $FfmpegDir -Filter 'ffmpeg.exe' -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $found) { throw "ffmpeg.exe was not found after extracting $($ff.archive)." }
        if ($found.DirectoryName -ne (Join-Path $FfmpegDir 'bin')) {
            New-Item -ItemType Directory -Force -Path (Join-Path $FfmpegDir 'bin') | Out-Null
            Get-ChildItem $found.DirectoryName -Filter 'ff*.exe' | Move-Item -Destination (Join-Path $FfmpegDir 'bin') -Force
        }
    } else {
        Write-Step "ffmpeg $($ff.version): already extracted"
    }

    # yt-dlp
    $ytdlp = $script:Versions.ytdlp
    $ytdlpExe = Join-Path $BinDir 'yt-dlp.exe'
    Get-PinnedDownload $ytdlp.url $ytdlpExe $ytdlp.sha256

    # SQLite amalgamation
    $sqlite = $script:Versions.sqlite
    $sqliteArchive = Join-Path $CacheDir $sqlite.archive
    Get-PinnedDownload $sqlite.url $sqliteArchive $sqlite.sha256

    if ($Force -or -not (Test-Path (Join-Path $SqliteDir 'sqlite3.c'))) {
        Write-Step "extracting $($sqlite.archive)"
        if (Test-Path $SqliteDir) { Remove-Item $SqliteDir -Recurse -Force }
        Expand-Archive -Path $sqliteArchive -DestinationPath $SqliteDir -Force
        Flatten-SingleSubdirectory $SqliteDir
    } else {
        Write-Step "sqlite $($sqlite.version): already extracted"
    }
    if (-not (Test-Path (Join-Path $SqliteDir 'sqlite3.c'))) {
        throw "sqlite3.c was not found after extracting $($sqlite.archive)."
    }

    # WebView2 SDK (headers and loader import library)
    $webview = $script:Versions.webview2
    $webviewSdkArchive = Join-Path $CacheDir $webview.sdkArchive
    Get-PinnedDownload $webview.sdkUrl $webviewSdkArchive $webview.sdkSha256
    $webviewSdkDir = Join-Path $WebView2Dir 'sdk'
    $webviewSdkLoader = Join-Path $webviewSdkDir 'build\native\x64\WebView2Loader.dll'
    if ($Force -or -not (Test-Path $webviewSdkLoader)) {
        Write-Step "extracting $($webview.sdkArchive)"
        if (Test-Path $webviewSdkDir) { Remove-Item $webviewSdkDir -Recurse -Force }
        Expand-Archive -Path $webviewSdkArchive -DestinationPath $webviewSdkDir -Force
    } else {
        Write-Step "WebView2 SDK $($webview.sdkVersion): already extracted"
    }
    $webviewSdkHeader = Join-Path $webviewSdkDir 'build\native\include\WebView2.h'
    $webviewSdkImport = Join-Path $webviewSdkDir 'build\native\x64\WebView2Loader.dll.lib'
    if (-not (Test-Path $webviewSdkHeader) -or -not (Test-Path $webviewSdkLoader) -or -not (Test-Path $webviewSdkImport)) {
        throw 'WebView2 SDK is incomplete after extraction. Expected build\native\include\WebView2.h, x64\WebView2Loader.dll and x64\WebView2Loader.dll.lib.'
    }

    # WebView2 fixed-version runtime (x64), extracted directly inside runtime/.
    $webviewRuntimeArchive = Join-Path $CacheDir $webview.runtimeArchive
    Get-PinnedDownload $webview.runtimeUrl $webviewRuntimeArchive $webview.runtimeSha256
    $webviewRuntimeDir = Join-Path $WebView2Dir 'runtime'
    $webviewRuntimeExe = Join-Path $webviewRuntimeDir 'msedgewebview2.exe'
    if ($Force -or -not (Test-Path $webviewRuntimeExe)) {
        Write-Step "extracting $($webview.runtimeArchive)"
        if (Test-Path $webviewRuntimeDir) { Remove-Item $webviewRuntimeDir -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $webviewRuntimeDir | Out-Null
        & "$env:SystemRoot\System32\expand.exe" -F:* $webviewRuntimeArchive $webviewRuntimeDir | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Failed to extract $($webview.runtimeArchive)." }
        Flatten-SingleSubdirectory $webviewRuntimeDir
    } else {
        Write-Step "WebView2 runtime $($webview.runtimeVersion): already extracted"
    }
    if (-not (Test-Path $webviewRuntimeExe)) {
        throw "msedgewebview2.exe was not found after extracting $($webview.runtimeArchive)."
    }
}

# ---------------------------------------------------------------- stamp
$stamp = [ordered]@{
    generated = (Get-Date).ToUniversalTime().ToString('o')
    qt        = "$($script:Versions.qt.version) $($script:Versions.qt.arch)"
    libmpv    = $script:Versions.libmpv.version
    ffmpeg    = $script:Versions.ffmpeg.version
    ytdlp     = $script:Versions.ytdlp.version
    sqlite    = $script:Versions.sqlite.version
    webview2  = "$($script:Versions.webview2.sdkVersion) / $($script:Versions.webview2.runtimeVersion)"
}
$stamp | ConvertTo-Json | Set-Content -Path $StampPath -Encoding utf8

Write-Step "done; recorded $StampPath"
Write-Host ''
Write-Host 'Configure the build with:' -ForegroundColor Green
Write-Host '    cmake --preset dev'
Write-Host '    cmake --build --preset dev-release'

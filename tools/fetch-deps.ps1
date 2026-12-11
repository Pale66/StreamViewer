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
      third_party/bin/yt-dlp.exe             stream extraction
      third_party/.stamp                     record of what was installed

    Re-running is cheap: cached archives and installed folders are reused.

.PARAMETER Force
    Re-download archives and reinstall Qt even when the pinned version is present.

.PARAMETER SkipQt
    Skip the Qt download (useful when only the small binaries are needed).

.PARAMETER SkipBinaries
    Skip libmpv, ffmpeg and yt-dlp.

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
$VenvDir = Join-Path $ThirdParty '.venv'
$QtRoot = Join-Path $ThirdParty 'qt'
$LibmpvDir = Join-Path $ThirdParty 'libmpv'
$FfmpegDir = Join-Path $ThirdParty 'ffmpeg'
$SqliteDir = Join-Path $ThirdParty 'sqlite'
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

function Get-PinnedDownload([string]$Url, [string]$Destination, [string]$ExpectedSha256) {
    if ((Test-Path $Destination) -and -not $Force) {
        if ((Get-Sha256 $Destination) -eq $ExpectedSha256) {
            Write-Step "cached $(Split-Path $Destination -Leaf)"
            return
        }
        Write-Warn "cached $(Split-Path $Destination -Leaf) does not match the pinned hash, downloading again"
        Remove-Item $Destination -Force
    }

    for ($attempt = 1; $attempt -le 3; $attempt++) {
        try {
            Write-Step "downloading $Url (attempt $attempt)"
            Invoke-WebRequest -Uri $Url -OutFile $Destination -UseBasicParsing
            break
        } catch {
            if ($attempt -eq 3) { throw }
            Start-Sleep -Seconds (5 * $attempt)
        }
    }

    $actual = Get-Sha256 $Destination
    if ($actual -ne $ExpectedSha256) {
        Remove-Item $Destination -Force
        throw "SHA256 mismatch for $Url`n  expected: $ExpectedSha256`n  actual:   $actual"
    }
}

function Get-VenvPython {
    $venvPython = Join-Path $VenvDir 'Scripts\python.exe'
    if (-not (Test-Path $venvPython)) {
        $python = Get-Command python -ErrorAction SilentlyContinue
        if (-not $python) {
            throw 'python was not found in PATH. Install Python 3.11+ to bootstrap aqtinstall, or install Qt manually and pass -SkipQt.'
        }
        Write-Step "creating virtual environment at $VenvDir"
        & $python.Source -m venv $VenvDir
        if ($LASTEXITCODE -ne 0) { throw 'Failed to create the Python virtual environment.' }
    }
    return $venvPython
}

function Install-PythonTools {
    $venvPython = Get-VenvPython
    Write-Step 'installing aqtinstall and py7zr into the local virtual environment'
    & $venvPython -m pip install --disable-pip-version-check --quiet "aqtinstall==$($script:Versions.qt.aqtinstall)" py7zr
    if ($LASTEXITCODE -ne 0) { throw 'pip install failed.' }
    return $venvPython
}

function Expand-SevenZip([string]$Archive, [string]$Destination) {
    if (Test-Path $Destination) { Remove-Item $Destination -Recurse -Force }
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
        $hit = Get-ChildItem $root -Filter $ToolName -Recurse -Depth 7 -ErrorAction SilentlyContinue |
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

if (-not (Test-Path $VersionsPath)) {
    throw "Missing $VersionsPath."
}

$script:Versions = Get-Content $VersionsPath -Raw | ConvertFrom-Json
New-Item -ItemType Directory -Force -Path $ThirdParty, $CacheDir, $BinDir | Out-Null

# ---------------------------------------------------------------- Qt
if ($SkipQt) {
    Write-Step 'Qt: skipped'
} else {
    $qt = $script:Versions.qt
    $qtKit = Join-Path $QtRoot (Join-Path $qt.version $qt.arch)
    $qtMarker = Join-Path $qtKit 'bin\qmake.exe'

    if ((Test-Path $qtMarker) -and -not $Force) {
        Write-Step "Qt $($qt.version) $($qt.arch): already installed"
    } else {
        $venvPython = Install-PythonTools
        Write-Step "installing Qt $($qt.version) $($qt.arch)"
        & $venvPython -m aqt install-qt $qt.host $qt.target $qt.version $qt.arch -O $QtRoot
        if ($LASTEXITCODE -ne 0) { throw "aqt failed to install Qt $($qt.version) $($qt.arch)." }
        if (-not (Test-Path $qtMarker)) { throw "Qt installation finished but $qtMarker is missing." }
    }

    Set-QtCurrentJunction (Join-Path $QtRoot 'current') $qtKit
}

# ---------------------------------------------------------------- binaries
if ($SkipBinaries) {
    Write-Step 'libmpv, ffmpeg, yt-dlp, sqlite: skipped'
} else {
    $venvPython = Install-PythonTools

    # py7zr cannot read every compression filter used by the published mpv and
    # ffmpeg archives, so extraction goes through the standalone 7zr.exe.
    $sevenZip = $script:Versions.sevenzip
    $script:SevenZipExe = Join-Path $CacheDir $sevenZip.archive
    Get-PinnedDownload $sevenZip.url $script:SevenZipExe $sevenZip.sha256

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
}

# ---------------------------------------------------------------- stamp
$stamp = [ordered]@{
    generated = (Get-Date).ToUniversalTime().ToString('o')
    qt        = "$($script:Versions.qt.version) $($script:Versions.qt.arch)"
    libmpv    = $script:Versions.libmpv.version
    ffmpeg    = $script:Versions.ffmpeg.version
    ytdlp     = $script:Versions.ytdlp.version
    sqlite    = $script:Versions.sqlite.version
}
$stamp | ConvertTo-Json | Set-Content -Path $StampPath -Encoding utf8

Write-Step "done; recorded $StampPath"
Write-Host ''
Write-Host 'Configure the build with:' -ForegroundColor Green
Write-Host '    cmake --preset dev'
Write-Host '    cmake --build --preset dev-release'

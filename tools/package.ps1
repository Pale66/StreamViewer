#Requires -Version 7.0
<#
.SYNOPSIS
    Assembles the portable application folder in dist/.

.DESCRIPTION
    Copies the executable, deploys Qt with windeployqt (including the compiler
    runtime DLLs), and bundles the pinned yt-dlp, ffmpeg and libmpv binaries.
    The result must run on a clean Windows machine with nothing installed.

.PARAMETER Configuration
    Debug or Release. Debug packages are useful for local testing only.

.EXAMPLE
    pwsh -File tools/package.ps1
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ThirdParty = Join-Path $RepoRoot 'third_party'
$AppName = 'StreamViewer'

function Write-Step([string]$Message) {
    Write-Host "==> $Message" -ForegroundColor Cyan
}

$exe = Join-Path $RepoRoot "build\dev\$Configuration\$AppName.exe"
if (-not (Test-Path $exe)) {
    throw "Executable not found: $exe. Run tools/build.ps1 first."
}

$windeployqt = Join-Path $ThirdParty 'qt\current\bin\windeployqt.exe'
if (-not (Test-Path $windeployqt)) {
    throw 'windeployqt not found in third_party/qt/current. Run tools/fetch-deps.ps1 first.'
}

$dist = Join-Path $RepoRoot "dist\$AppName-$Configuration"
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force -Path $dist | Out-Null

Write-Step "copying $AppName.exe"
Copy-Item $exe $dist

Write-Step 'deploying Qt (with compiler runtime)'
$deployArgs = @(
    "--$($Configuration.ToLowerInvariant())",
    '--compiler-runtime',
    '--no-translations',
    '--no-system-d3d-compiler',
    '--no-opengl-sw',
    (Join-Path $dist "$AppName.exe")
)
& $windeployqt @deployArgs
if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed.' }

# Platform profile images are WebP. Image formats come from the qtimageformats
# addon, and windeployqt only copies what the kit contains.
$webpPlugin = Join-Path $dist 'imageformats\qwebp.dll'
if (-not (Test-Path $webpPlugin)) {
    throw 'qwebp.dll is missing from the package. Re-run tools/fetch-deps.ps1 so the Qt imageformats addon is installed.'
}

$binaries = @(
    @{ Name = 'yt-dlp.exe'; Path = Join-Path $ThirdParty 'bin\yt-dlp.exe' },
    @{ Name = 'ffmpeg.exe'; Path = Join-Path $ThirdParty 'ffmpeg\bin\ffmpeg.exe' }
)
foreach ($binary in $binaries) {
    if (-not (Test-Path $binary.Path)) {
        throw "Missing $($binary.Name): $($binary.Path). Run tools/fetch-deps.ps1 first."
    }
    Write-Step "bundling $($binary.Name)"
    Copy-Item $binary.Path $dist
}

$libmpv = Get-ChildItem (Join-Path $ThirdParty 'libmpv') -Filter 'libmpv*.dll' -Recurse -ErrorAction SilentlyContinue |
    Select-Object -First 1
if (-not $libmpv) {
    throw 'libmpv DLL not found in third_party/libmpv. Run tools/fetch-deps.ps1 first.'
}
Write-Step "bundling $($libmpv.Name)"
Copy-Item $libmpv.FullName $dist

$runtimeDlls = @('msvcp140.dll', 'msvcp140_1.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')
$missingRuntime = @($runtimeDlls | Where-Object { -not (Test-Path (Join-Path $dist $_)) })

if ($missingRuntime.Count -gt 0) {
    # windeployqt only finds the compiler runtime when VCINSTALLDIR is set, which
    # is not the case outside a developer prompt. Locate the redistributable
    # folder through vswhere and copy the required DLLs explicitly.
    Write-Step 'bundling compiler runtime'
    $redistRoot = $null
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $installPath = & $vswhere -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
            -property installationPath
        if ($installPath) {
            $redistRoot = Join-Path $installPath.Trim() 'VC\Redist\MSVC'
        }
    }

    $crtDir = $null
    if ($redistRoot -and (Test-Path $redistRoot)) {
        $crtDir = Get-ChildItem $redistRoot -Directory |
            Sort-Object Name -Descending |
            ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC143.CRT' } |
            Where-Object { Test-Path $_ } |
            Select-Object -First 1
    }

    if (-not $crtDir) {
        throw 'Could not locate the MSVC redistributable folder. Run this script from a Visual Studio developer prompt or install the VC++ toolset.'
    }

    foreach ($dll in $missingRuntime) {
        $source = Join-Path $crtDir $dll
        if (-not (Test-Path $source)) {
            throw "Compiler runtime DLL not found: $source"
        }
        Copy-Item $source $dist
    }
}

$stillMissing = @($runtimeDlls | Where-Object { -not (Test-Path (Join-Path $dist $_)) })
if ($stillMissing.Count -gt 0) {
    throw "Compiler runtime DLLs missing from the package: $($stillMissing -join ', ')"
}

$licenseSource = Join-Path $ThirdParty 'licenses'
$noticesSource = Join-Path $RepoRoot 'THIRD_PARTY_NOTICES.md'
if (-not (Test-Path $licenseSource)) {
    throw 'Third-party license texts are missing. Restore third_party/licenses from the repository.'
}
if (-not (Test-Path $noticesSource)) {
    throw 'THIRD_PARTY_NOTICES.md is missing.'
}
Write-Step 'bundling third-party license texts and notices'
Copy-Item $licenseSource (Join-Path $dist 'licenses') -Recurse
Copy-Item $noticesSource $dist
$qtSbom = Join-Path $ThirdParty 'qt\current\sbom'
if (Test-Path $qtSbom) {
    Write-Step 'bundling Qt SBOM'
    Copy-Item $qtSbom (Join-Path $dist 'licenses\qt-sbom') -Recurse
} else {
    Write-Warning 'Qt SBOM directory was not found; inspect the installed Qt kit and add its SBOM before distributing the package.'
}

Write-Step "package ready: $dist"

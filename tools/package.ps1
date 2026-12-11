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

function Write-Warn([string]$Message) {
    Write-Host "!!! $Message" -ForegroundColor Yellow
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

$runtimeDlls = @('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll')
$missingRuntime = $runtimeDlls | Where-Object { -not (Test-Path (Join-Path $dist $_)) }
if ($missingRuntime) {
    Write-Warn "compiler runtime DLLs missing from the package: $($missingRuntime -join ', ')"
    Write-Warn 'The package will not start on a clean machine. Check the windeployqt output.'
}

Write-Step "package ready: $dist"

#Requires -Version 7.0
<#
.SYNOPSIS
    Installs or verifies the machine-level build toolchain (MSVC 2022).

.DESCRIPTION
    The only system-wide dependency of this project is the MSVC v143 toolchain.
    Build dependencies (Qt, libmpv, SQLite, WebView2 SDK) are downloaded into
    the repository-local third_party/ folder by tools/fetch-deps.ps1. Runtime
    tools (yt-dlp, FFmpeg, WebView2 runtime) are installed on demand by the
    application itself.

    Run this script once per machine, elevated, then run tools/fetch-deps.ps1.

.PARAMETER Check
    Only report what is present. Changes nothing.

.EXAMPLE
    pwsh -File tools/setup-machine.ps1 -Check
    pwsh -File tools/setup-machine.ps1
#>
[CmdletBinding()]
param(
    [switch]$Check
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$VsRoots = @(
    (Join-Path ${env:ProgramFiles} 'Microsoft Visual Studio\2022'),
    (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\2022')
)
$VsProductId = 'Microsoft.VisualStudio.2022.BuildTools'
$VsOverride = '--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'

function Write-Step([string]$Message) {
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Get-MsvcToolsets {
    $toolsets = @()
    foreach ($root in $VsRoots) {
        if (-not (Test-Path $root)) { continue }
        $toolsets += Get-ChildItem $root -Directory -ErrorAction SilentlyContinue |
            ForEach-Object { Join-Path $_.FullName 'VC\Tools\MSVC' } |
            Where-Object { Test-Path $_ } |
            ForEach-Object { Get-ChildItem $_ -Directory -ErrorAction SilentlyContinue } |
            ForEach-Object { $_.FullName }
    }
    return $toolsets
}

function Get-VcVarsPath {
    foreach ($root in $VsRoots) {
        if (-not (Test-Path $root)) { continue }
        $hit = Get-ChildItem $root -Filter 'vcvars64.bat' -Recurse -Depth 5 -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

$toolsets = @(Get-MsvcToolsets)
$vcvars = Get-VcVarsPath

if ($toolsets.Count -gt 0) {
    Write-Step 'MSVC toolset found:'
    $toolsets | ForEach-Object { Write-Host "    $_" }
    if ($vcvars) { Write-Host "    vcvars64: $vcvars" }
} else {
    Write-Step 'MSVC toolset not found.'
}

if ($Check) {
    if ($toolsets.Count -eq 0) {
        Write-Host ''
        Write-Host 'Run tools/setup-machine.ps1 (elevated) to install: ' -NoNewline
        Write-Host $VsProductId
        exit 1
    }
    exit 0
}

if ($toolsets.Count -gt 0) {
    Write-Step 'Nothing to install. Run tools/fetch-deps.ps1 next.'
    exit 0
}

$winget = Get-Command winget -ErrorAction SilentlyContinue
if (-not $winget) {
    throw 'winget was not found. Install App Installer, or install Visual Studio 2022 Build Tools manually with the "Desktop development with C++" workload.'
}

Write-Step "Installing $VsProductId (this may take 10-20 minutes and needs elevation)"
& $winget.Source install --id $VsProductId --exact --source winget `
    --accept-package-agreements --accept-source-agreements --override $VsOverride

if ($LASTEXITCODE -ne 0) {
    throw "winget exited with code $LASTEXITCODE."
}

$toolsets = @(Get-MsvcToolsets)
if ($toolsets.Count -eq 0) {
    throw 'Installation finished but no MSVC toolset was detected. Open the Visual Studio Installer and verify the "Desktop development with C++" workload.'
}

Write-Step 'MSVC installed:'
$toolsets | ForEach-Object { Write-Host "    $_" }
Write-Step 'Next: pwsh -File tools/fetch-deps.ps1'

#Requires -Version 7.0
<#
.SYNOPSIS
    Configures and builds the application, then runs the tests.

.PARAMETER Configuration
    Debug or Release. Defaults to Release.

.PARAMETER SkipTests
    Build only, do not run ctest.

.EXAMPLE
    pwsh -File tools/build.ps1
    pwsh -File tools/build.ps1 -Configuration Debug -SkipTests
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [switch]$SkipTests
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot

function Write-Step([string]$Message) {
    Write-Host "==> $Message" -ForegroundColor Cyan
}

if (-not (Test-Path (Join-Path $RepoRoot 'CMakeLists.txt'))) {
    throw 'No CMakeLists.txt found in the repository root. Run this script from a checkout of the project.'
}

$qtConfig = Join-Path $RepoRoot 'third_party\qt\current\lib\cmake\Qt6\Qt6Config.cmake'
if (-not (Test-Path $qtConfig)) {
    throw 'Qt is not installed in third_party/qt/current. Run tools/fetch-deps.ps1 first.'
}

Write-Step "configuring (preset: dev)"
& cmake --preset dev
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }

$buildPreset = "dev-$($Configuration.ToLowerInvariant())"
Write-Step "building (preset: $buildPreset)"
& cmake --build --preset $buildPreset
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }

if ($SkipTests) { return }

Write-Step "testing (preset: $buildPreset)"
& ctest --preset $buildPreset
if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }

# Builds the project with MSVC + Ninja via CMake presets. Run from anywhere:
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Preset debug
#
# Presets (CMakePresets.json): debug, release, relwithdebinfo, ci. Release
# is the default and keeps the historical build\ output path; the other
# presets use build\<preset>\.

[CmdletBinding()]
param(
    [ValidateSet('debug', 'release', 'relwithdebinfo', 'ci')]
    [string]$Preset = 'release'
)

$ErrorActionPreference = 'Stop'

# Pick up tools installed after this shell started.
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
            [Environment]::GetEnvironmentVariable('Path', 'User')

$root = Split-Path -Parent $PSScriptRoot
$buildDir = if ($Preset -eq 'release') {
    Join-Path $root 'build'
} else {
    Join-Path $root "build\$Preset"
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw "Visual Studio Build Tools not found. Run scripts\setup.ps1 first."
}

$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw "MSVC C++ tools not found. Run scripts\setup.ps1 first."
}

$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found under $vsPath"
}

# Find a Qt 6 MSVC kit: $env:QTDIR wins, otherwise newest C:\Qt\6.*\msvc2022_64.
# The presets read QTDIR (CMakePresets.json: CMAKE_PREFIX_PATH = $env{QTDIR}),
# so exporting the discovered path keeps manual CMake builds consistent with
# the script.
$qtPath = $env:QTDIR
if (-not $qtPath -or -not (Test-Path (Join-Path $qtPath 'lib\cmake\Qt6'))) {
    $qtPath = Get-ChildItem -Path 'C:\Qt' -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '^6\.' } |
        Sort-Object Name -Descending |
        ForEach-Object { Join-Path $_.FullName 'msvc2022_64' } |
        Where-Object { Test-Path (Join-Path $_ 'lib\cmake\Qt6') } |
        Select-Object -First 1
}

if (-not $qtPath) {
    throw "Qt 6 MSVC kit not found under C:\Qt. Run scripts\setup.ps1 first."
}

Write-Host "Qt:    $qtPath"
Write-Host "MSVC:  $vsPath"
Write-Host "Preset: $Preset"

$env:QTDIR = $qtPath

$batch = Join-Path $env:TEMP "musicplayer-build-$PID.cmd"
@"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$root"
cmake --preset $Preset
if errorlevel 1 exit /b 1
cmake --build --preset $Preset
"@ | Set-Content -Path $batch -Encoding ASCII

try {
    cmd /c "`"$batch`""
    $code = $LASTEXITCODE
} finally {
    Remove-Item $batch -ErrorAction SilentlyContinue
}

if ($code -ne 0) {
    throw "Build failed with exit code $code"
}

Write-Host ""
Write-Host "Built: $buildDir\Moodify.exe"

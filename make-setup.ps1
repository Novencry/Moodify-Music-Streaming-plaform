<#
.SYNOPSIS
    Builds Moodify and packages it into a shareable installer (dist\Moodify-Setup.exe).

.DESCRIPTION
    1. Builds the MusicPlayer target (Debug/Release follows the existing build dir).
    2. Stages the executable + deployed Qt runtime into dist\stage.
    3. Compiles setup\Moodify.nsi with NSIS into dist\Moodify-Setup.exe.

    NSIS is looked up in, in order: $env:MAKENSIS, PATH,
    C:\Users\denze\tools\nsis\makensis.exe, C:\Program Files (x86)\NSIS\makensis.exe.
    A portable copy can be dropped at C:\Users\denze\tools\nsis (see README).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\make-setup.ps1
#>
[CmdletBinding()]
param(
    [string]$Makensis = "",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$buildDir = Join-Path $root "build"
$distDir = Join-Path $root "dist"
$stageDir = Join-Path $distDir "stage"
$setupExe = Join-Path $distDir "Moodify-Setup.exe"

function Find-Makensis {
    if ($Makensis -and (Test-Path $Makensis)) { return $Makensis }
    if ($env:MAKENSIS -and (Test-Path $env:MAKENSIS)) { return $env:MAKENSIS }
    $cmd = Get-Command makensis -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($candidate in @(
        "C:\Users\denze\tools\nsis\makensis.exe",
        "C:\Program Files (x86)\NSIS\makensis.exe",
        "C:\Program Files\NSIS\makensis.exe"
    )) {
        if (Test-Path $candidate) { return $candidate }
    }
    throw "makensis.exe not found. Install NSIS (https://nsis.sourceforge.io) or extract the portable zip to C:\Users\denze\tools\nsis, or pass -Makensis <path>."
}

# Verify a vendored tool against the hashes that scripts\fetch-tools.ps1
# recorded. Fail closed: a vendored copy that cannot be verified aborts
# packaging instead of silently shipping unverified bits. Tools installed
# system-wide (PATH fallbacks) are not checked: they are not the bits this
# installer ships.
function Assert-VendoredTool([string]$Path) {
    $name = Split-Path $Path -Leaf
    $lockPath = Join-Path $root "assets\tools\tools.lock.json"
    if (-not (Test-Path $lockPath)) {
        throw "No tools.lock.json; cannot verify vendored $name. Run scripts\fetch-tools.ps1 to download verified copies."
    }
    $lock = Get-Content -Path $lockPath -Raw | ConvertFrom-Json
    $entry = $lock.PSObject.Properties[$name]
    if (-not $entry -or -not $entry.Value.sha256) {
        throw "No SHA-256 recorded for vendored $name in tools.lock.json. Re-run scripts\fetch-tools.ps1."
    }
    $expected = [string]$entry.Value.sha256
    $actual = (Get-FileHash -Path $Path -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $expected.ToLowerInvariant()) {
        throw "Checksum mismatch for $name (expected $expected, got $actual). Re-run scripts\fetch-tools.ps1."
    }
    Write-Host "Verified $name (SHA-256 $actual)" -ForegroundColor Green
}

function Invoke-Build {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found; cannot locate the MSVC environment." }
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $batch = Join-Path $env:TEMP "moodify-make-setup.cmd"
    @"
@echo off
call "$vsPath\VC\Auxiliary\Build\vcvars64.bat" >nul
cmake --build "$buildDir" --target MusicPlayer
"@ | Set-Content -Path $batch -Encoding ASCII
    & cmd /c $batch
    if ($LASTEXITCODE -ne 0) { throw "cmake build failed with exit code $LASTEXITCODE" }
}

if (-not $SkipBuild) {
    Write-Host "Building MusicPlayer..." -ForegroundColor Cyan
    Invoke-Build
}
else {
    Write-Host "Skipping build (-SkipBuild)" -ForegroundColor Yellow
}

$exe = Join-Path $buildDir "Moodify.exe"
if (-not (Test-Path $exe)) { throw "Built executable not found: $exe" }

Write-Host "Staging files into $stageDir ..." -ForegroundColor Cyan
if (Test-Path $stageDir) { Remove-Item $stageDir -Recurse -Force }
New-Item -ItemType Directory -Force $stageDir | Out-Null
Copy-Item $exe $stageDir

# Qt runtime deployed next to the exe by windeployqt (dlls in the build root).
# Safety net: never stage the software-OpenGL / shader-compiler DLLs even if
# windeployqt was run without its --no-* flags (CMake post-build passes them).
# The Qt6Qml/Qt6Quick/Qt6OpenGL chain is likewise excluded while
# MOODIFY_ARCH_MODULES is OFF (the default); remove those names from the
# exclusion list if you build with it ON.
Get-ChildItem $buildDir -File -Filter *.dll |
    Where-Object { $_.Name -notin @("opengl32sw.dll", "dxcompiler.dll", "dxil.dll",
                                    "d3dcompiler_47.dll", "Qt6Qml.dll", "Qt6QmlMeta.dll",
                                    "Qt6QmlModels.dll", "Qt6QmlWorkerScript.dll",
                                    "Qt6Quick.dll", "Qt6OpenGL.dll",
                                    "Qt6MultimediaWidgets.dll", "Qt6Concurrent.dll") } |
    ForEach-Object { Copy-Item $_.FullName $stageDir }
$redist = Join-Path $buildDir "vc_redist.x64.exe"
if (Test-Path $redist) { Copy-Item $redist $stageDir }

# ffmpeg.exe is required by the Player DSP pipeline (10-band EQ); without it
# the EQ silently bypasses on machines that have no ffmpeg on PATH.
# A vendored trimmed/essentials build in assets\tools wins over the full
# ~220 MB build in the build dir / PATH (drop one there to slim the installer;
# only the decoders + -af filters used by Player::startDspPipeline are needed).
$ffmpegExe = $null
$vendoredFfmpeg = Join-Path $root "assets\tools\ffmpeg.exe"
$buildFfmpeg = Join-Path $buildDir "ffmpeg.exe"
if (Test-Path $vendoredFfmpeg) {
    $ffmpegExe = $vendoredFfmpeg
}
elseif (Test-Path $buildFfmpeg) {
    $ffmpegExe = $buildFfmpeg
}
else {
    $ffmpegCmd = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if ($ffmpegCmd) { $ffmpegExe = $ffmpegCmd.Source }
}
if ($ffmpegExe) {
    if ($ffmpegExe -eq $vendoredFfmpeg) { Assert-VendoredTool $ffmpegExe }
    Copy-Item $ffmpegExe $stageDir
    Write-Host "Staged ffmpeg.exe from $ffmpegExe" -ForegroundColor Cyan
}
else {
    Write-Warning "ffmpeg.exe not found; the installed app's EQ DSP will be unavailable (playback still works)."
}

# Bundle yt-dlp so search/playback work on machines without it installed
# (YtDlp::executable() checks the app directory). Prefer the vendored copy.
$ytdlpExe = $null
foreach ($candidate in @(
    (Join-Path $root "assets\tools\yt-dlp.exe"),
    (Join-Path $buildDir "yt-dlp.exe")
)) {
    if (Test-Path $candidate) { $ytdlpExe = $candidate; break }
}
if (-not $ytdlpExe) {
    $ytdlpCmd = Get-Command yt-dlp -ErrorAction SilentlyContinue
    if ($ytdlpCmd) { $ytdlpExe = $ytdlpCmd.Source }
}
if ($ytdlpExe) {
    if ($ytdlpExe -eq (Join-Path $root "assets\tools\yt-dlp.exe")) {
        Assert-VendoredTool $ytdlpExe
    }
    Copy-Item $ytdlpExe $stageDir
    Write-Host "Staged yt-dlp.exe from $ytdlpExe" -ForegroundColor Cyan
}
else {
    Write-Warning "yt-dlp.exe not found; download it to assets\tools\yt-dlp.exe (https://github.com/yt-dlp/yt-dlp/releases) so the installed app can search/play. It is gitignored and fetched by the release workflow."
}

# Qt plugin folders deployed by windeployqt. "texttospeech" is essential:
# without qtexttospeech_sapi/winrt plugins QTextToSpeech finds no engines
# and DJ narration silently degrades to status text (shipped broken in
# 3.4.0/3.4.1 because this list omitted it).
foreach ($dir in @("platforms", "imageformats", "audio", "multimedia", "tls",
                   "iconengines", "styles", "networkinformation", "generic",
                   "sqldrivers", "texttospeech")) {
    $src = Join-Path $buildDir $dir
    if (Test-Path $src) {
        Copy-Item $src (Join-Path $stageDir $dir) -Recurse -Force
    }
}
# Fail packaging rather than ship a silently speech-less installer: if the
# TTS runtime DLL was deployed, its engine plugins must be staged too.
$ttsDllDeployed = Test-Path (Join-Path $buildDir "Qt6TextToSpeech.dll")
$ttsPluginsStaged = Test-Path (Join-Path $stageDir "texttospeech")
if ($ttsDllDeployed -and -not $ttsPluginsStaged) {
    throw "Qt6TextToSpeech.dll is deployed but no texttospeech plugins were staged; DJ narration would be silent. Check the windeployqt output in $buildDir."
}

$makensisExe = Find-Makensis
Write-Host "Compiling installer with $makensisExe ..." -ForegroundColor Cyan
Push-Location (Join-Path $root "setup")
try {
    & $makensisExe "Moodify.nsi"
    if ($LASTEXITCODE -ne 0) { throw "makensis failed with exit code $LASTEXITCODE" }
}
finally {
    Pop-Location
}

if (-not (Test-Path $setupExe)) { throw "Installer was not produced: $setupExe" }
$sizeMb = [math]::Round((Get-Item $setupExe).Length / 1MB, 1)
Write-Host "Done: $setupExe ($sizeMb MB)" -ForegroundColor Green

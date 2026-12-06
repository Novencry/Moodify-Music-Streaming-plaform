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

# Pick up tools installed after this shell started (ffmpeg, yt-dlp, NSIS).
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
            [Environment]::GetEnvironmentVariable('Path', 'User')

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

function Assert-PeBinary {
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][string]$Label
    )
    if (-not (Test-Path $Path)) { throw "$Label not found: $Path" }

    $item = Get-Item $Path
    if ($item.Length -lt 64KB) {
        throw "$Label looks like a Git LFS pointer or truncated file ($($item.Length) bytes): $Path. Run 'git lfs pull' and retry."
    }

    $stream = [System.IO.File]::OpenRead($Path)
    try {
        $b0 = $stream.ReadByte()
        $b1 = $stream.ReadByte()
    }
    finally {
        $stream.Dispose()
    }
    if ($b0 -ne 0x4D -or $b1 -ne 0x5A) {
        throw "$Label is not a Windows executable (missing MZ header): $Path"
    }
}

function Invoke-Build {
    if (-not (Test-Path (Join-Path $buildDir "CMakeCache.txt"))) {
        throw "Build directory is not configured: $buildDir. Run scripts\build.ps1 once, then re-run make-setup.ps1."
    }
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

$exe = Join-Path $buildDir "MusicPlayer.exe"
if (-not (Test-Path $exe)) { throw "Built executable not found: $exe" }
Assert-PeBinary -Path $exe -Label "Built executable"

Write-Host "Staging files into $stageDir ..." -ForegroundColor Cyan
if (Test-Path $stageDir) { Remove-Item $stageDir -Recurse -Force }
New-Item -ItemType Directory -Force $stageDir | Out-Null
Copy-Item $exe $stageDir

# Qt runtime deployed next to the exe by windeployqt (dlls in the build root).
Get-ChildItem $buildDir -File -Filter *.dll | ForEach-Object { Copy-Item $_.FullName $stageDir }

# windeployqt does not copy the Microsoft VC++ redistributable. Look in the
# build directory first, then in the installed MSVC toolchain.
$redist = Join-Path $buildDir "vc_redist.x64.exe"
if (-not (Test-Path $redist)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) {
            $candidate = Get-ChildItem (Join-Path $vsPath "VC\Redist\MSVC") -Recurse -File -Filter "vc_redist.x64.exe" -ErrorAction SilentlyContinue |
                Sort-Object FullName -Descending |
                Select-Object -First 1
            if ($candidate) { $redist = $candidate.FullName }
        }
    }
}
if (Test-Path $redist) {
    Copy-Item $redist $stageDir
    Write-Host "Staged vc_redist.x64.exe from $redist" -ForegroundColor Cyan
}
else {
    Write-Warning "vc_redist.x64.exe not found; the installer will require the VC++ 2015-2022 x64 runtime to be installed separately."
}

# ffmpeg.exe is required by the Player DSP pipeline (10-band EQ); without it
# the EQ silently bypasses on machines that have no ffmpeg on PATH.
$ffmpegExe = $null
$buildFfmpeg = Join-Path $buildDir "ffmpeg.exe"
if (Test-Path $buildFfmpeg) {
    $ffmpegExe = $buildFfmpeg
}
else {
    $ffmpegCmd = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if ($ffmpegCmd) { $ffmpegExe = $ffmpegCmd.Source }
}
if ($ffmpegExe) {
    Assert-PeBinary -Path $ffmpegExe -Label "ffmpeg"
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
    if (Test-Path $candidate) {
        try {
            Assert-PeBinary -Path $candidate -Label "yt-dlp"
            $ytdlpExe = $candidate
            break
        }
        catch {
            Write-Warning $_.Exception.Message
        }
    }
}
if (-not $ytdlpExe) {
    $ytdlpCmd = Get-Command yt-dlp -ErrorAction SilentlyContinue
    if ($ytdlpCmd) { $ytdlpExe = $ytdlpCmd.Source }
}
if ($ytdlpExe) {
    try {
        Assert-PeBinary -Path $ytdlpExe -Label "yt-dlp"
        Copy-Item $ytdlpExe $stageDir
        Write-Host "Staged yt-dlp.exe from $ytdlpExe" -ForegroundColor Cyan
    }
    catch {
        Write-Warning "$($_.Exception.Message) Not bundling yt-dlp; YouTube search/playback will need it on PATH."
    }
}
else {
    Write-Warning "yt-dlp.exe not found; download it to assets\tools\yt-dlp.exe so the installed app can search/play."
}

# Qt plugin folders deployed by windeployqt.
foreach ($dir in @("platforms", "imageformats", "audio", "multimedia", "tls",
                   "iconengines", "styles", "networkinformation", "generic")) {
    $src = Join-Path $buildDir $dir
    if (Test-Path $src) {
        Copy-Item $src (Join-Path $stageDir $dir) -Recurse -Force
    }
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

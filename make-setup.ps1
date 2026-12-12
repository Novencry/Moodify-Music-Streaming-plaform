<#
.SYNOPSIS
    Builds Moodify and packages it into a shareable installer (dist\Moodify-Setup.exe).

.DESCRIPTION
    1. Builds the MusicPlayer target (Debug/Release follows the existing build dir).
    2. Stages the executable + deployed Qt runtime into dist\stage.
    3. Compiles setup\Moodify.nsi with NSIS into dist\Moodify-Setup.exe.

    With -Updater it instead stages into dist\updater-stage WITHOUT
    ffmpeg.exe/yt-dlp.exe (the updater never ships or replaces them;
    pinned copies are downloaded on demand), then runs
    MoodifyPayloadPacker to append that payload to the built
    MoodifyUpdater.exe, producing the single-file
    dist\MoodifyUpdater.exe (fresh install + update + uninstall, no
    PowerShell, no NSIS). The tool download pins come from
    assets\tools\tools.lock.json when present.

    NSIS is looked up in, in order: $env:MAKENSIS, PATH,
    C:\Users\denze\tools\nsis\makensis.exe, C:\Program Files (x86)\NSIS\makensis.exe.
    A portable copy can be dropped at C:\Users\denze\tools\nsis (see README).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\make-setup.ps1
#>
[CmdletBinding()]
param(
    [string]$Makensis = "",
    [switch]$SkipBuild,
    [switch]$Updater
)

$ErrorActionPreference = "Stop"

# Pick up tools installed after this shell started (ffmpeg, yt-dlp, NSIS).
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
            [Environment]::GetEnvironmentVariable('Path', 'User')
$root = $PSScriptRoot
$buildDir = Join-Path $root "build"
$distDir = Join-Path $root "dist"
$stageDir = Join-Path $distDir "stage"
if ($Updater) { $stageDir = Join-Path $distDir "updater-stage" }
$setupExe = Join-Path $distDir "Moodify-Setup.exe"
$updaterExe = Join-Path $distDir "MoodifyUpdater.exe"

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

# A vendored binary that was never pulled through Git LFS is a ~130-byte
# text pointer, and a truncated copy can pass Test-Path while being
# useless. Require a real PE header and a sane size before staging.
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

# Return the DLL names imported by a PE file (the loader's dependency list).
# Used to decide what must be staged: a name on this list that windeployqt
# deployed into the build dir must never be filtered out of the stage, or
# the installed exe dies at launch with e.g. "Qt6Qml.dll was not found"
# before main() even runs. Parsed directly so packaging needs no dumpbin.
function Get-PeImportedDlls {
    param(
        [Parameter(Mandatory)][string]$Path
    )
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 64 -or $bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) {
        throw "Not a PE file: $Path"
    }
    $peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
    $sectionCount = [BitConverter]::ToUInt16($bytes, $peOffset + 6)
    $optionalSize = [BitConverter]::ToUInt16($bytes, $peOffset + 20)
    $optionalOffset = $peOffset + 24
    $magic = [BitConverter]::ToUInt16($bytes, $optionalOffset)
    # PE32+ puts the data directories 16 bytes later than PE32.
    $dataDirOffset = $optionalOffset + $(if ($magic -eq 0x20B) { 112 } else { 96 })
    $importRva = [BitConverter]::ToInt32($bytes, $dataDirOffset + 8)
    if ($importRva -eq 0) { return @() }

    $sections = @()
    $sectionOffset = $optionalOffset + $optionalSize
    for ($i = 0; $i -lt $sectionCount; $i++) {
        $s = $sectionOffset + $i * 40
        $sections += [PSCustomObject]@{
            VirtualAddress = [BitConverter]::ToInt32($bytes, $s + 12)
            VirtualSize    = [Math]::Max([BitConverter]::ToInt32($bytes, $s + 8), [BitConverter]::ToInt32($bytes, $s + 16))
            RawOffset      = [BitConverter]::ToInt32($bytes, $s + 20)
        }
    }
    $convertRva = {
        param([int]$Rva)
        foreach ($section in $sections) {
            if ($Rva -ge $section.VirtualAddress -and $Rva -lt $section.VirtualAddress + $section.VirtualSize) {
                return $section.RawOffset + ($Rva - $section.VirtualAddress)
            }
        }
        return $Rva
    }

    $names = @()
    $descriptorOffset = & $convertRva $importRva
    while ($true) {
        $nameRva = [BitConverter]::ToInt32($bytes, $descriptorOffset + 12)
        if ($nameRva -eq 0) { break }
        $nameOffset = & $convertRva $nameRva
        $end = $nameOffset
        while ($bytes[$end] -ne 0) { $end++ }
        $names += [System.Text.Encoding]::ASCII.GetString($bytes, $nameOffset, $end - $nameOffset)
        $descriptorOffset += 20
    }
    return $names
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
    if (-not (Test-Path (Join-Path $buildDir "CMakeCache.txt"))) {
        throw "Build directory is not configured: $buildDir. Run scripts\build.ps1 once, then re-run make-setup.ps1."
    }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw "vswhere.exe not found; cannot locate the MSVC environment." }
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $batch = Join-Path $env:TEMP "moodify-make-setup.cmd"
    $targets = "MusicPlayer"
    if ($Updater) { $targets = "MusicPlayer MoodifyUpdater MoodifyPayloadPacker" }
    @"
@echo off
call "$vsPath\VC\Auxiliary\Build\vcvars64.bat" >nul
cmake --build "$buildDir" --target $targets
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
Assert-PeBinary -Path $exe -Label "Built executable"

Write-Host "Staging files into $stageDir ..." -ForegroundColor Cyan
if (Test-Path $stageDir) { Remove-Item $stageDir -Recurse -Force }
New-Item -ItemType Directory -Force $stageDir | Out-Null
Copy-Item $exe $stageDir

# Qt runtime deployed next to the exe by windeployqt (dlls in the build root).
# Safety net: never stage the software-OpenGL / shader-compiler DLLs even if
# windeployqt was run without its --no-* flags (CMake post-build passes them).
# The Qt6Qml/Qt6Quick/Qt6OpenGL chain is only excludable while the exe does
# not import it. MOODIFY_ARCH_MODULES is ON by default (CMakePresets) and
# links Qt6::Qml for QJSEngine, so such a build imports Qt6Qml.dll directly
# and fails to launch on any machine without it -- the previous
# unconditional exclusion shipped exactly that broken installer ("The code
# execution cannot proceed because Qt6Qml.dll was not found"). Decide from
# the exe's import table, not from a CMake cache flag: the cache still says
# ON for a build where Qml was auto-disabled, and stale DLLs from an older
# build can linger in the build dir either way.
$exeDllImports = @(Get-PeImportedDlls -Path $exe)
$excludedDlls = @("opengl32sw.dll", "dxcompiler.dll", "dxil.dll", "d3dcompiler_47.dll")
$qmlChainDlls = @("Qt6Qml.dll", "Qt6QmlMeta.dll", "Qt6QmlModels.dll",
                 "Qt6QmlWorkerScript.dll", "Qt6Quick.dll", "Qt6OpenGL.dll",
                 "Qt6MultimediaWidgets.dll", "Qt6Concurrent.dll")
if ($exeDllImports -contains "Qt6Qml.dll") {
    Write-Host "Moodify.exe imports Qt6Qml.dll (QJSEngine / MOODIFY_ARCH_MODULES); staging the Qt Qml chain." -ForegroundColor Cyan
}
else {
    $excludedDlls += $qmlChainDlls
}
Get-ChildItem $buildDir -File -Filter *.dll |
    Where-Object { $_.Name -notin $excludedDlls } |
    ForEach-Object { Copy-Item $_.FullName $stageDir }
# windeployqt does not copy the Microsoft VC++ redistributable, and
# nothing puts vc_redist.x64.exe in the build dir: look in the installed
# MSVC toolchain when it is not already staged there.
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
if ($Updater) {
    Write-Host "Updater mode: ffmpeg.exe is not shipped or replaced (downloaded on demand when missing)." -ForegroundColor Cyan
}
elseif ($ffmpegExe) {
    Assert-PeBinary -Path $ffmpegExe -Label "ffmpeg"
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
    if (Test-Path $candidate) {
        # An unpulled LFS pointer would otherwise be packaged as a
        # ~130-byte yt-dlp.exe: warn and try the next candidate / PATH.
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
if ($Updater) {
    Write-Host "Updater mode: yt-dlp.exe is not shipped or replaced (downloaded on demand when missing)." -ForegroundColor Cyan
}
elseif ($ytdlpExe) {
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

# Fail packaging rather than ship an exe the Windows loader cannot start:
# every DLL imported by Moodify.exe (and by every staged DLL) that
# windeployqt deployed into the build dir must actually be in the stage.
# DLLs with no file in the build dir (system / VC++ runtime) are provided
# by Windows or vc_redist above and are not checked. This is the check
# that would have caught the unconditional Qt6Qml exclusion before it
# reached a user.
$buildDllNames = @(Get-ChildItem $buildDir -File -Filter *.dll -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
$stagedDllNames = @(Get-ChildItem $stageDir -File -Filter *.dll -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
$missingDlls = @()
$binariesToCheck = @($exe) + @(Get-ChildItem $stageDir -File -Filter *.dll | ForEach-Object { $_.FullName })
foreach ($binary in $binariesToCheck) {
    foreach ($imported in @(Get-PeImportedDlls -Path $binary)) {
        if ($buildDllNames -contains $imported -and $stagedDllNames -notcontains $imported) {
            $missingDlls += "$imported (imported by $(Split-Path $binary -Leaf))"
        }
    }
}
$missingDlls = @($missingDlls | Sort-Object -Unique)
if ($missingDlls.Count -gt 0) {
    throw "Staged files are missing DLLs the app imports, so the installed Moodify would not start:`n  $($missingDlls -join "`n  ")"
}
Write-Host "Verified every imported DLL deployed in the build dir is staged." -ForegroundColor Green

# Updater mode: pack the (helper-free) stage into a copy of the built
# MoodifyUpdater.exe. The packer compresses each file (LZMS) and writes
# a SHA-256 manifest; the tool pins below let the updater download
# hash-verified yt-dlp/FFmpeg on demand when the user has no copy.
if ($Updater) {
    $updaterTemplate = Join-Path $buildDir "MoodifyUpdater.exe"
    $packerExe = Join-Path $buildDir "MoodifyPayloadPacker.exe"
    if (-not (Test-Path $updaterTemplate) -or -not (Test-Path $packerExe)) {
        throw "Updater binaries not built ($updaterTemplate / $packerExe). Re-run without -SkipBuild, or build the MoodifyUpdater and MoodifyPayloadPacker targets first."
    }
    # App version from the CMake project version (NSIS hardcodes a copy).
    $cmakeText = Get-Content (Join-Path $root "CMakeLists.txt") -Raw
    $appVersion = if ($cmakeText -match 'project\(MusicPlayer VERSION ([0-9.]+)') { $Matches[1] } else { $null }
    if (-not $appVersion) { throw "Could not read the project version from CMakeLists.txt." }

    $packArgs = @("--template", $updaterTemplate, "--stage", $stageDir, "--out", $updaterExe, "--version", $appVersion)
    $lockPath = Join-Path $root "assets\tools\tools.lock.json"
    if (Test-Path $lockPath) {
        $lock = Get-Content $lockPath -Raw | ConvertFrom-Json
        $ytEntry = $lock.PSObject.Properties['yt-dlp.exe'].Value
        if ($ytEntry -and $ytEntry.url -and $ytEntry.sha256) {
            $packArgs += @("--tool", "yt-dlp.exe", [string]$ytEntry.url, [string]$ytEntry.sha256)
        }
        $ffEntry = $lock.PSObject.Properties['ffmpeg.exe'].Value
        if ($ffEntry -and $ffEntry.url -and $ffEntry.zipSha256 -and $ffEntry.sha256) {
            $packArgs += @("--tool-zip", "ffmpeg.exe", [string]$ffEntry.url, [string]$ffEntry.zipSha256, [string]$ffEntry.sha256)
        }
        Write-Host "Updater will manage helper downloads from tools.lock.json pins." -ForegroundColor Cyan
    }
    else {
        Write-Warning "No tools.lock.json; the updater will not download yt-dlp/FFmpeg (users need them on PATH or in the install folder)."
    }

    Write-Host "Packing MoodifyUpdater.exe (version $appVersion)..." -ForegroundColor Cyan
    & $packerExe @packArgs
    if ($LASTEXITCODE -ne 0) { throw "MoodifyPayloadPacker failed with exit code $LASTEXITCODE" }
    if (-not (Test-Path $updaterExe)) { throw "Updater was not produced: $updaterExe" }
    Assert-PeBinary -Path $updaterExe -Label "MoodifyUpdater"
    $sizeMb = [math]::Round((Get-Item $updaterExe).Length / 1MB, 1)
    Write-Host "Done: $updaterExe ($sizeMb MB)" -ForegroundColor Green
    return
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

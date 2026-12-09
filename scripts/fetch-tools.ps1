# Downloads the third-party binaries that ship inside the installer and
# verifies them against checked-in pins.
#
#   powershell -ExecutionPolicy Bypass -File scripts\fetch-tools.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\fetch-tools.ps1 -Force
#
# Pins live in this file on purpose: bumping yt-dlp/FFmpeg is a reviewed
# change, not whatever upstream published this morning. Qt is pinned in
# scripts\setup.ps1 / .github/workflows/*.yml and aqtinstall verifies the
# Qt archive SHA-256 itself.
#
# The script writes assets\tools\tools.lock.json with the SHA-256 of the
# files it produced; make-setup.ps1 re-verifies the staged copies against
# that lock.

[CmdletBinding()]
param(
    [string]$Destination = '',
    [string]$YtDlpVersion = '2026.12.06',
    [string]$YtDlpSha256 = 'ac8abef21e2c2a6a341cff7969b05497aad40390b22beb5ab1bd1cdcf8792df5',
    [string]$FfmpegUrl = 'https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip',
    [string]$FfmpegSha256 = 'b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd',
    [switch]$Force
)

$ErrorActionPreference = 'Stop'

if (-not $Destination) {
    $Destination = Join-Path (Split-Path -Parent $PSScriptRoot) 'assets\tools'
}

function Get-Sha256([string]$Path) {
    return (Get-FileHash -Path $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Assert-Sha256([string]$Path, [string]$Expected, [string]$Label) {
    $actual = Get-Sha256 $Path
    if ($actual -ne $Expected.ToLowerInvariant()) {
        throw "Checksum mismatch for ${Label}:`n  expected $Expected`n  actual   $actual"
    }
    Write-Host "Verified $Label (SHA-256 $actual)"
}

New-Item -ItemType Directory -Force $Destination | Out-Null
$lockPath = Join-Path $Destination 'tools.lock.json'
$existingLock = $null
if (Test-Path $lockPath) {
    $existingLock = Get-Content -Path $lockPath -Raw | ConvertFrom-Json
}

# --- yt-dlp ---------------------------------------------------------------
$ytDlpUrl = "https://github.com/yt-dlp/yt-dlp/releases/download/$YtDlpVersion/yt-dlp.exe"
$ytDlpPath = Join-Path $Destination 'yt-dlp.exe'
if ($Force -or -not (Test-Path $ytDlpPath)) {
    $download = Join-Path $env:TEMP "moodify-yt-dlp-$YtDlpVersion.exe"
    Write-Host "Downloading yt-dlp $YtDlpVersion ..."
    Invoke-WebRequest -Uri $ytDlpUrl -OutFile $download -UseBasicParsing
    Assert-Sha256 $download $YtDlpSha256 "yt-dlp.exe $YtDlpVersion"
    Move-Item -Path $download -Destination $ytDlpPath -Force
} else {
    Write-Host "yt-dlp.exe already present; verifying pinned hash."
    Assert-Sha256 $ytDlpPath $YtDlpSha256 'existing yt-dlp.exe'
}

# --- FFmpeg ---------------------------------------------------------------
$ffmpegPath = Join-Path $Destination 'ffmpeg.exe'
$needFfmpeg = $Force -or -not (Test-Path $ffmpegPath)
if (-not $needFfmpeg -and $existingLock) {
    $lockedFfmpeg = $existingLock.PSObject.Properties['ffmpeg.exe']
    if ($lockedFfmpeg -and $lockedFfmpeg.Value.sha256) {
        Assert-Sha256 $ffmpegPath ([string]$lockedFfmpeg.Value.sha256) 'existing ffmpeg.exe'
    } else {
        Write-Warning "Existing ffmpeg.exe has no recorded hash; pass -Force to re-download and verify it."
    }
}
if ($needFfmpeg) {
    $work = Join-Path $env:TEMP 'moodify-ffmpeg'
    $zip = Join-Path $work 'ffmpeg-essentials.zip'
    $extract = Join-Path $work 'extract'
    New-Item -ItemType Directory -Force $work | Out-Null
    Write-Host "Downloading FFmpeg essentials ..."
    Invoke-WebRequest -Uri $FfmpegUrl -OutFile $zip -UseBasicParsing
    Assert-Sha256 $zip $FfmpegSha256 'FFmpeg essentials archive'
    if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
    Expand-Archive -Path $zip -DestinationPath $extract -Force
    $ffmpeg = Get-ChildItem $extract -Recurse -Filter ffmpeg.exe |
        Select-Object -First 1
    if (-not $ffmpeg) { throw "ffmpeg.exe was not found inside $FfmpegUrl" }
    Copy-Item $ffmpeg.FullName $ffmpegPath -Force
    Write-Host "Extracted ffmpeg.exe."
}

# --- Record what was verified --------------------------------------------
$lock = @{
    'yt-dlp.exe' = @{
        version = $YtDlpVersion
        url     = $ytDlpUrl
        sha256  = (Get-Sha256 $ytDlpPath)
    }
    'ffmpeg.exe' = @{
        url       = $FfmpegUrl
        zipSha256 = $FfmpegSha256
        sha256    = (Get-Sha256 $ffmpegPath)
    }
}
$lock | ConvertTo-Json -Depth 4 | Set-Content -Path $lockPath -Encoding UTF8
Write-Host "Wrote $lockPath"
Write-Host "Tools ready in $Destination"

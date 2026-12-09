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
    [string]$FfmpegVersion = '9.1',
    [string]$FfmpegUrl = '',
    [string]$FfmpegSha256 = 'b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd',
    [string]$FfmpegExeSha256 = 'ed8f66cb877087a96f5bbb40a2944f0e764f2ad8870d5cb647360d912e62bc07',
    [switch]$Force
)

$ErrorActionPreference = 'Stop'

# Versioned archive (not the rolling ffmpeg-release-* alias): the URL and
# the pinned archive SHA-256 below must move together when FFmpeg is bumped.
if (-not $FfmpegUrl) {
    $FfmpegUrl = "https://www.gyan.dev/ffmpeg/builds/packages/ffmpeg-$FfmpegVersion-essentials_build.zip"
}

if (-not $Destination) {
    $Destination = Join-Path (Split-Path -Parent $PSScriptRoot) 'assets\tools'
}

function Get-Sha256([string]$Path) {
    return (Get-FileHash -Path $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Invoke-DownloadWithRetry([string]$Uri, [string]$OutFile) {
    # gyan.dev (FFmpeg) intermittently answers 503 under load (observed
    # outages outlasting 45 s); retry with backoff instead of failing
    # the whole release build on a transient.
    $maxAttempts = 6
    for ($attempt = 1; $attempt -le $maxAttempts; $attempt++) {
        try {
            Invoke-WebRequest -Uri $Uri -OutFile $OutFile -UseBasicParsing
            return
        } catch {
            if ($attempt -eq $maxAttempts) { throw }
            $waitSeconds = 5 * $attempt
            Write-Warning "Download failed for $Uri (attempt $attempt/$maxAttempts): $($_.Exception.Message) - retrying in ${waitSeconds}s"
            Start-Sleep -Seconds $waitSeconds
        }
    }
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

# --- yt-dlp ---------------------------------------------------------------
$ytDlpUrl = "https://github.com/yt-dlp/yt-dlp/releases/download/$YtDlpVersion/yt-dlp.exe"
$ytDlpPath = Join-Path $Destination 'yt-dlp.exe'
if ($Force -or -not (Test-Path $ytDlpPath)) {
    $download = Join-Path $env:TEMP "moodify-yt-dlp-$YtDlpVersion.exe"
    Write-Host "Downloading yt-dlp $YtDlpVersion ..."
    Invoke-DownloadWithRetry $ytDlpUrl $download
    Assert-Sha256 $download $YtDlpSha256 "yt-dlp.exe $YtDlpVersion"
    Move-Item -Path $download -Destination $ytDlpPath -Force
} else {
    Write-Host "yt-dlp.exe already present; verifying pinned hash."
    Assert-Sha256 $ytDlpPath $YtDlpSha256 'existing yt-dlp.exe'
}

# --- FFmpeg ---------------------------------------------------------------
$ffmpegPath = Join-Path $Destination 'ffmpeg.exe'
$needFfmpeg = $Force -or -not (Test-Path $ffmpegPath)
if (-not $needFfmpeg) {
    # Verified against the pin in this file, not only against whatever a
    # previous run recorded in the (gitignored, rewritable) lock file.
    Write-Host "ffmpeg.exe already present; verifying pinned hash."
    Assert-Sha256 $ffmpegPath $FfmpegExeSha256 "existing ffmpeg.exe $FfmpegVersion"
}
if ($needFfmpeg) {
    $work = Join-Path $env:TEMP 'moodify-ffmpeg'
    $zip = Join-Path $work 'ffmpeg-essentials.zip'
    $extract = Join-Path $work 'extract'
    New-Item -ItemType Directory -Force $work | Out-Null
    Write-Host "Downloading FFmpeg essentials ..."
    Invoke-DownloadWithRetry $FfmpegUrl $zip
    Assert-Sha256 $zip $FfmpegSha256 'FFmpeg essentials archive'
    if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
    Expand-Archive -Path $zip -DestinationPath $extract -Force
    $ffmpeg = Get-ChildItem $extract -Recurse -Filter ffmpeg.exe |
        Select-Object -First 1
    if (-not $ffmpeg) { throw "ffmpeg.exe was not found inside $FfmpegUrl" }
    # The archive hash pins the zip; this pins the extracted binary itself
    # (the same hash existing copies are checked against above).
    Assert-Sha256 $ffmpeg.FullName $FfmpegExeSha256 "ffmpeg.exe $FfmpegVersion (extracted)"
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
        version   = $FfmpegVersion
        url       = $FfmpegUrl
        zipSha256 = $FfmpegSha256
        sha256    = (Get-Sha256 $ffmpegPath)
    }
}
$lock | ConvertTo-Json -Depth 4 | Set-Content -Path $lockPath -Encoding UTF8
Write-Host "Wrote $lockPath"
Write-Host "Tools ready in $Destination"

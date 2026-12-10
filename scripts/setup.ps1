# Installs the tools needed to build and run this project on Windows.
#   powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
#
# Installs: Python, Git, CMake, Ninja, FFmpeg, yt-dlp, VS 2022 Build Tools
# (C++ workload) and Qt 6.8 (MSVC 2022 64-bit + Qt Multimedia).
# Safe to re-run: winget skips already-installed packages.

$ErrorActionPreference = 'Continue'

$log = Join-Path $env:TEMP 'musicplayer-setup.log'
Set-Content -Path $log -Value "setup start $(Get-Date -Format s)" -Encoding utf8

function Log([string]$message) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss'), $message
    Write-Host $line
    Add-Content -Path $log -Value $line -Encoding utf8
}

function RefreshPath {
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path', 'User')
}

function Install-Winget([string]$id, [string[]]$extra = @()) {
    Log "Installing $id ..."
    $arguments = @('install', '--id', $id, '-e', '--silent', '--disable-interactivity',
        '--accept-package-agreements', '--accept-source-agreements') + $extra
    & winget @arguments *>&1 | Out-File -FilePath $log -Append -Encoding utf8
    Log "$id finished (exit $LASTEXITCODE)"
    RefreshPath
}

Log "Log file: $log"
Log 'Installing base tools'
Install-Winget 'Python.Python.3.12'
Install-Winget 'Git.Git'
Install-Winget 'Kitware.CMake'
Install-Winget 'Ninja-build.Ninja'
Install-Winget 'Gyan.FFmpeg'
Install-Winget 'yt-dlp.yt-dlp'

$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
$hasVc = $false
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
    if ($vsPath) {
        $hasVc = $true
        Log "MSVC C++ tools already present at $vsPath"
    }
}

if (-not $hasVc) {
    Log 'Installing Visual Studio 2022 Build Tools + C++ workload (this is the big download)'
    Install-Winget 'Microsoft.VisualStudio.2022.BuildTools' @(
        '--override',
        '--wait --quiet --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'
    )
} else {
    Log 'Skipping Visual Studio Build Tools'
}

RefreshPath

$python = (Get-Command python.exe -ErrorAction SilentlyContinue).Source
if (-not $python) {
    $candidate = "$env:LOCALAPPDATA\Programs\Python\Python312\python.exe"
    if (Test-Path $candidate) { $python = $candidate }
}
if (-not $python) {
    Log 'ERROR: Python was not found. Install Python 3.12 and re-run.'
    exit 1
}
Log "Python: $python"

Log 'Installing aqtinstall (Qt installer)'
& $python -m pip install --upgrade pip aqtinstall *>&1 | Out-File -FilePath $log -Append -Encoding utf8

$versions = & $python -m aqt list-qt windows desktop 2>&1 | Out-String
$versionList = ($versions -split '\s+') | Where-Object { $_ -match '^\d+\.\d+\.\d+$' }
$qtVersion = $versionList | Where-Object { $_ -like '6.8.*' } |
    Sort-Object { [version]$_ } -Descending | Select-Object -First 1
if (-not $qtVersion) {
    $qtVersion = $versionList | Sort-Object { [version]$_ } -Descending | Select-Object -First 1
}
if (-not $qtVersion) {
    Log 'ERROR: Could not determine a Qt 6 version. See the log for aqt output.'
    exit 1
}

Log "Installing Qt $qtVersion (MSVC 2022 64-bit) + Qt Multimedia"
& $python -m aqt install-qt windows desktop $qtVersion win64_msvc2022_64 -m qtmultimedia qtspeech -O C:\Qt *>&1 |
    Out-File -FilePath $log -Append -Encoding utf8
Log "aqt finished (exit $LASTEXITCODE)"

Log 'Setup complete. Next: powershell -ExecutionPolicy Bypass -File scripts\build.ps1'

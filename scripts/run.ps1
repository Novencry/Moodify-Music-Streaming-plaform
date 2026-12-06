# Build (if needed) and launch the player.
#   powershell -ExecutionPolicy Bypass -File scripts\run.ps1

$ErrorActionPreference = 'Stop'

# Pick up tools installed after this shell started.
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
            [Environment]::GetEnvironmentVariable('Path', 'User')

& (Join-Path $PSScriptRoot 'build.ps1')

$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'build\MusicPlayer.exe'
if (-not (Test-Path $exe)) {
    throw "Executable not found at $exe"
}

Start-Process -FilePath $exe -WorkingDirectory (Split-Path -Parent $exe)

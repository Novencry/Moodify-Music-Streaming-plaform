<#
.SYNOPSIS
  Start, stop or check the Moodify Discord bot on this PC.
.DESCRIPTION
  The bot never starts on its own: there is no service, autostart or
  scheduled task. It runs only between "start" and "stop" (or until the PC
  restarts). It needs DISCORD_BOT_TOKEN, which Moodify passes when it starts
  the bot (or set it in bot\.env). ALLOWED_GUILD_IDS optionally limits the
  servers it may play in (empty means every server it was invited to).
.EXAMPLE
  scripts\bot.ps1 start
#>
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateSet('start', 'stop', 'restart', 'status')]
    [string]$Command
)

$ErrorActionPreference = 'Stop'
$botDir = Join-Path (Split-Path -Parent $PSScriptRoot) 'bot'
$pidFile = Join-Path $botDir '.bot.pid'
$logFile = Join-Path $botDir '.bot.log'
$readyTimeoutSec = 30

function Get-BotProcess {
    if (-not (Test-Path $pidFile)) { return $null }
    $botPid = [int](Get-Content $pidFile -Raw)
    $proc = Get-CimInstance Win32_Process -Filter "ProcessId = $botPid" -ErrorAction SilentlyContinue
    if ($proc -and $proc.Name -eq 'node.exe' -and $proc.CommandLine -match 'src[\\/]index\.js') { return $proc }
    Remove-Item $pidFile -Force
    return $null
}

function Stop-Bot {
    $proc = Get-BotProcess
    if (-not $proc) { Write-Host 'The bot is not running.'; return }
    Stop-Process -Id $proc.ProcessId -Force
    Remove-Item $pidFile -Force
    Write-Host 'Bot stopped.'
}

function Start-Bot {
    if (Get-BotProcess) { Write-Host 'The bot is already running.'; return }
    if (-not (Test-Path (Join-Path $botDir '.env'))) {
        throw "bot\.env is missing. Set the bot up in Moodify Settings > Discord voice bot, or copy bot\.env.example to bot\.env."
    }
    if (-not (Test-Path (Join-Path $botDir 'node_modules'))) {
        Push-Location $botDir
        try { npm ci --omit=dev --no-audit --no-fund } finally { Pop-Location }
    }
    Remove-Item $logFile, "$logFile.err" -Force -ErrorAction SilentlyContinue
    # Moodify's private Node (Settings > Install bot) when set, else PATH.
    $node = if ($env:MOODIFY_NODE -and (Test-Path -LiteralPath $env:MOODIFY_NODE)) { $env:MOODIFY_NODE } else { 'node' }
    $proc = Start-Process -FilePath $node -ArgumentList '--max-old-space-size=64', 'src/index.js' `
        -WorkingDirectory $botDir -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput $logFile -RedirectStandardError "$logFile.err"
    Set-Content -Path $pidFile -Value $proc.Id -Encoding ascii
    # Ready once the API is listening (it logs "API on"), or failed if
    # the process exits first.
    $deadline = (Get-Date).AddSeconds($readyTimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ($proc.HasExited) {
            Remove-Item $pidFile -Force -ErrorAction SilentlyContinue
            Get-Content "$logFile.err", $logFile -ErrorAction SilentlyContinue
            throw 'The bot stopped right after starting (see the output above).'
        }
        if (Select-String -Path $logFile -Pattern 'API on' -Quiet -ErrorAction SilentlyContinue) { break }
        Start-Sleep -Milliseconds 300
    }
    Write-Host "Bot started (PID $($proc.Id)). Log: $logFile"
    Get-Content $logFile -ErrorAction SilentlyContinue | Select-String 'Pairing code|API on|Logged in|Owner'
}

switch ($Command) {
    'start' { Start-Bot }
    'stop' { Stop-Bot }
    'restart' { Stop-Bot; Start-Bot }
    'status' {
        $proc = Get-BotProcess
        if ($proc) { Write-Host "Running (PID $($proc.ProcessId))." } else { Write-Host 'Not running.' }
    }
}

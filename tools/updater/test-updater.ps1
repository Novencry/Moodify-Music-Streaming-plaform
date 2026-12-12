<#
.SYNOPSIS
    End-to-end test for MoodifyUpdater.exe + MoodifyPayloadPacker.exe.

.DESCRIPTION
    Builds tiny dummy "Moodify.exe" programs, packs them as an update
    payload around the built updater template, and verifies:
      1. graceful WM_CLOSE update: Moodify closes itself, files swap,
         Moodify reopens (Spotify-style), loose ffmpeg/yt-dlp and user
         files in the install folder are untouched, companion installed;
      2. forced close: a Moodify that ignores WM_CLOSE is terminated;
      3. corrupt payload: updater fails BEFORE touching the install;
      4. uninstall: payload files removed, user files kept, AppData-safe.

    Requires MoodifyUpdater.exe + MoodifyPayloadPacker.exe in the build
    dir (cmake --build build --target MoodifyUpdater MoodifyPayloadPacker)
    and MSVC (cl) for the dummies. Runs in %TEMP%, --quiet throughout.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\updater\test-updater.ps1
#>
[CmdletBinding()]
param(
    [string]$BuildDir = "",
    [switch]$KeepWork
)

$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $BuildDir) { $BuildDir = Join-Path $root "build" }
$templateExe = Join-Path $BuildDir "MoodifyUpdater.exe"
$packerExe = Join-Path $BuildDir "MoodifyPayloadPacker.exe"
foreach ($need in @($templateExe, $packerExe)) {
    if (-not (Test-Path $need)) {
        throw "$need not found. Build it first: cmake --build build --target MoodifyUpdater MoodifyPayloadPacker"
    }
}

$work = Join-Path $env:TEMP ("moodify-updater-test-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null
Write-Host "work dir: $work"
$failures = @()

function Assert([bool]$Cond, [string]$What) {
    if ($Cond) { Write-Host "  PASS  $What" -ForegroundColor Green }
    else { Write-Host "  FAIL  $What" -ForegroundColor Red; $script:failures += $What }
}

function Run-Updater([string]$Exe, [string[]]$ArgList) {
    $p = Start-Process $Exe -ArgumentList $ArgList -Wait -PassThru
    return $p.ExitCode
}

function HashOf([string]$Path) { (Get-FileHash $Path -Algorithm SHA256).Hash }

# --- dummy Moodify programs ---------------------------------------------------
$dummySrc = @'
#include <windows.h>
#include <string>
static std::wstring exeDir() {
    wchar_t b[MAX_PATH];
    GetModuleFileNameW(nullptr, b, MAX_PATH);
    std::wstring p = b;
    const size_t s = p.find_last_of(L"\\");
    return s == std::wstring::npos ? L"." : p.substr(0, s);
}
static void marker(const wchar_t *name) {
    const std::wstring p = exeDir() + L"\\" + name;
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) { const char *m = "x"; DWORD w = 0; WriteFile(h, m, 1, &w, nullptr); CloseHandle(h); }
}
#ifdef LAUNCH_MARKER
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { marker(L"launched.txt"); Sleep(300); return 0; }
#else
static LRESULT CALLBACK Wnd(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) {
#ifndef IGNORE_CLOSE
        marker(L"closed-gracefully.txt");
        DestroyWindow(h);
#else
        marker(L"ignored-close.txt");
#endif
        return 0;
    }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE i, HINSTANCE, PWSTR, int) {
    WNDCLASSW c{}; c.lpfnWndProc = Wnd; c.hInstance = i; c.lpszClassName = L"DummyMoodify";
    RegisterClassW(&c);
    HWND hwnd = CreateWindowW(c.lpszClassName, L"Dummy Moodify", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, nullptr, nullptr, i, nullptr);
    ShowWindow(hwnd, 5);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
#endif
'@
$dummyCpp = Join-Path $work "dummy.cpp"
Set-Content $dummyCpp $dummySrc -Encoding ASCII

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$batch = Join-Path $work "build-dummies.cmd"
@"
@echo off
call "$vsPath\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /O2 "$dummyCpp" /Fe:"$work\DummyGraceful.exe" /link /subsystem:windows user32.lib || exit /b 1
cl /nologo /EHsc /O2 /DIGNORE_CLOSE "$dummyCpp" /Fe:"$work\DummyIgnoreClose.exe" /link /subsystem:windows user32.lib || exit /b 1
cl /nologo /EHsc /O2 /DLAUNCH_MARKER "$dummyCpp" /Fe:"$work\DummyV2.exe" /link /subsystem:windows user32.lib || exit /b 1
"@ | Set-Content $batch -Encoding ASCII
& cmd /c $batch | Out-Null
if ($LASTEXITCODE -ne 0) { throw "dummy build failed (cl not found?)" }

# --- payload stage (the "new version") -----------------------------------------
$stage = Join-Path $work "stage"
New-Item -ItemType Directory -Force (Join-Path $stage "sub") | Out-Null
Copy-Item (Join-Path $work "DummyV2.exe") (Join-Path $stage "Moodify.exe")
Set-Content (Join-Path $stage "sub\data.txt") "new-data" -Encoding ASCII -NoNewline
Set-Content (Join-Path $stage "Qt6Core.dll") "fake-qt-core" -Encoding ASCII -NoNewline

$packed = Join-Path $work "MoodifyUpdater-packed.exe"
& $packerExe --template $templateExe --stage $stage --out $packed --version 9.9.9
Assert ($LASTEXITCODE -eq 0) "packer packed the dummy payload"

function New-FakeInstall([string]$Name, [string]$DummyExe) {
    $dir = Join-Path $work $Name
    New-Item -ItemType Directory -Force $dir | Out-Null
    Copy-Item $DummyExe (Join-Path $dir "Moodify.exe")
    Set-Content (Join-Path $dir "ffmpeg.exe") "KEEP-ME-ffmpeg" -Encoding ASCII -NoNewline
    Set-Content (Join-Path $dir "yt-dlp.exe") "KEEP-ME-ytdlp" -Encoding ASCII -NoNewline
    Set-Content (Join-Path $dir "user.txt") "mine" -Encoding ASCII -NoNewline
    return $dir
}

$quietArgs = @("--quiet", "--no-tools", "--no-shortcuts", "--no-registry")

# --- scenario 1: graceful close, swap, reopen ----------------------------------
Write-Host "`nScenario 1: graceful WM_CLOSE update + reopen"
$install1 = New-FakeInstall "install1" (Join-Path $work "DummyGraceful.exe")
$proc1 = Start-Process (Join-Path $install1 "Moodify.exe") -WorkingDirectory $install1 -PassThru
Start-Sleep -Milliseconds 700
$code1 = Run-Updater $packed ($quietArgs + @("--install-dir", $install1))
Start-Sleep -Milliseconds 1000
$proc1.Refresh()
Assert ($code1 -eq 0) "updater exit 0 (got $code1)"
Assert ($proc1.HasExited) "running Moodify was closed"
Assert (Test-Path (Join-Path $install1 "closed-gracefully.txt")) "Moodify closed gracefully (saved its state)"
Assert ((HashOf (Join-Path $install1 "Moodify.exe")) -eq (HashOf (Join-Path $work "DummyV2.exe"))) "Moodify.exe replaced with new build"
Assert (Test-Path (Join-Path $install1 "launched.txt")) "Moodify reopened automatically after update"
Assert ((Get-Content (Join-Path $install1 "ffmpeg.exe") -Raw) -eq "KEEP-ME-ffmpeg") "existing ffmpeg.exe untouched"
Assert ((Get-Content (Join-Path $install1 "yt-dlp.exe") -Raw) -eq "KEEP-ME-ytdlp") "existing yt-dlp.exe untouched"
Assert ((Get-Content (Join-Path $install1 "user.txt") -Raw) -eq "mine") "unrelated user file untouched"
Assert ((Get-Content (Join-Path $install1 "sub\data.txt") -Raw) -eq "new-data") "new subfolder file installed"
Assert (Test-Path (Join-Path $install1 "MoodifyUpdater.exe")) "companion MoodifyUpdater.exe installed"
Assert (-not (Test-Path (Join-Path $install1 ".moodify-update"))) "staging folder cleaned up"
Assert (-not (Get-ChildItem $install1 -Recurse -Filter "*.moodify-old")) "no .moodify-old backups left"

# --- scenario 2: ignores WM_CLOSE -> forced ------------------------------------
Write-Host "`nScenario 2: WM_CLOSE ignored -> forced close"
$install2 = New-FakeInstall "install2" (Join-Path $work "DummyIgnoreClose.exe")
$proc2 = Start-Process (Join-Path $install2 "Moodify.exe") -WorkingDirectory $install2 -PassThru
Start-Sleep -Milliseconds 700
$code2 = Run-Updater $packed ($quietArgs + @("--install-dir", $install2, "--no-launch"))
$proc2.Refresh()
Assert ($code2 -eq 0) "updater exit 0 (got $code2)"
Assert ($proc2.HasExited) "stubborn Moodify was terminated"
Assert ((HashOf (Join-Path $install2 "Moodify.exe")) -eq (HashOf (Join-Path $work "DummyV2.exe"))) "Moodify.exe replaced after forced close"

# --- scenario 3: corrupt payload fails before touching install ------------------
Write-Host "`nScenario 3: corrupt payload"
$install3 = Join-Path $work "install3"
New-Item -ItemType Directory -Force $install3 | Out-Null
Set-Content (Join-Path $install3 "Moodify.exe") "ORIGINAL" -Encoding ASCII -NoNewline
$corrupt = Join-Path $work "MoodifyUpdater-corrupt.exe"
Copy-Item $packed $corrupt
$bytes = [IO.File]::ReadAllBytes($corrupt)
$flipAt = (Get-Item $templateExe).Length + 1000
$bytes[$flipAt] = $bytes[$flipAt] -bxor 0xFF
[IO.File]::WriteAllBytes($corrupt, $bytes)
$code3 = Run-Updater $corrupt ($quietArgs + @("--install-dir", $install3, "--no-launch"))
Assert ($code3 -ne 0) "updater failed on corrupt payload (got $code3)"
Assert ((Get-Content (Join-Path $install3 "Moodify.exe") -Raw) -eq "ORIGINAL") "install untouched after corrupt payload"
Assert (-not (Test-Path (Join-Path $install3 ".moodify-update"))) "staging cleaned after failure"

# --- scenario 4: uninstall via installed companion ------------------------------
Write-Host "`nScenario 4: uninstall"
$companion = Join-Path $install1 "MoodifyUpdater.exe"
$code4 = Run-Updater $companion ($quietArgs + @("--uninstall", "--install-dir", $install1))
Assert ($code4 -eq 0) "uninstall exit 0 (got $code4)"
Assert (-not (Test-Path (Join-Path $install1 "Moodify.exe"))) "Moodify.exe removed"
Assert (-not (Test-Path (Join-Path $install1 "Qt6Core.dll"))) "payload DLL removed"
Assert (-not (Test-Path (Join-Path $install1 "ffmpeg.exe"))) "legacy loose ffmpeg.exe removed on uninstall"
Assert ((Get-Content (Join-Path $install1 "user.txt") -Raw) -eq "mine") "user files kept on uninstall (folder not force-deleted)"

# --- cleanup ---------------------------------------------------------------------
if ($KeepWork) {
    Write-Host "`nwork dir kept: $work"
} else {
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
}

if ($failures.Count -gt 0) {
    Write-Host "`n$($failures.Count) FAILURE(S):" -ForegroundColor Red
    $failures | ForEach-Object { Write-Host "  - $_" }
    exit 1
}
Write-Host "`nAll updater scenarios passed." -ForegroundColor Green
exit 0

# Contributing to Moodify

Thanks for helping out. Moodify is a Qt 6 / C++20 desktop music player for
Windows; the build is MSVC + Ninja.

## Set up the toolchain

```powershell
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
```

This installs Python, Git, CMake, Ninja, FFmpeg, `yt-dlp`, the VS 2022 Build
Tools C++ workload, and Qt 6.8 (MSVC 2022 64-bit + Qt Multimedia) into
`C:\Qt\6.8.x\msvc2022_64`. It is safe to re-run. Logs go to
`%TEMP%\musicplayer-setup.log`.

## Build and test

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1
ctest --preset release
```

`build.ps1` discovers Qt (`$env:QTDIR` wins, otherwise the newest
`C:\Qt\6.*\msvc2022_64`), exports it, and drives the CMake presets:

| Preset | Build directory | Use |
|---|---|---|
| `release` | `build\` | default; what `scripts\run.ps1` and packaging use |
| `debug` | `build\debug\` | debugging |
| `relwithdebinfo` | `build\relwithdebinfo\` | symbols without full `-O0` |
| `ci` | `build\ci\` | GitHub Actions |

Manual equivalent (x64 Native Tools Command Prompt):

```bat
set QTDIR=C:\Qt\6.8.0\msvc2022_64
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

Useful test invocations:

```powershell
ctest --preset debug --output-on-failure
ctest --preset debug -R lyrics --output-on-failure
ctest --test-dir build\debug -N
```

Tests must not touch real user data or the network. Use temporary directories
and isolated `QSettings`/SQLite connections, as the existing suites do.

To measure cold-start phases (app/style, each service singleton, and the
`MainWindow` construction steps) without a profiler, run the app with
`MOODIFY_PROFILE_TIMING=1` — timings land in `MusicPlayer.log` under the
app-data directory. Heavy construction is deferred past the first frame
where measured worthwhile (the `Player`/`QMediaPlayer` on first playback
use, the queue page on first show); check there before adding eager work
to startup.

## Code style

- `.clang-format` (WebKit-derived, 4-space, Allman braces, 100 columns) and
  `.editorconfig` describe the target style. Run
  `clang-format -i path\to\file.cpp` on files you touch.
- MSVC builds with `/W3 /WX /permissive-`: warnings, including deprecations,
  fail the build. Do not suppress a warning unless the alternative is worse.
- CI checks formatting and `cppcheck` on changed C/C++ files only. Those two
  checks are currently non-blocking while the existing tree is normalized;
  new code should still be format-clean.
- Keep presentation code in `src/theme/`, `src/widgets/`, `src/panels/`,
  `src/pages/` free of persistence/transport decisions. See
  [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).
- Do not call `X::instance()` from widgets. Pages, panels, and widgets take
  `moodify::AppContext &` in their constructor (see `src/app/AppContext.h`
  and `docs/ARCHITECTURE.md`); `main()` builds the bundle from the
  singletons and passes it down. Singleton access belongs in `main()` and
  inside the services themselves.

## Tests

QtTest suites live in `tests/` and link the shared `moodify_core` library.
Register a suite with the helper in `tests/CMakeLists.txt`:

```cmake
moodify_add_test(mysuite
    SOURCES tst_mysuite.cpp
    LIBS Qt6::Widgets        # optional extra libraries
    SQLITE                    # optional: deploy the QSQLITE driver
    OFFSCREEN)                # optional: run with QT_QPA_PLATFORM=offscreen
```

The helper builds `tst_<name>`, links `moodify_core` + `Qt6::Test`, applies
the project warning flags, deploys the Qt runtime next to the executable, and
registers the CTest entry.

Pure parser/format logic should be testable without constructing a widget or
opening the network. `tests/tst_fuzz.cpp` is a seeded, deterministic fuzz
pass over the search/play-history/cache parsing entry points; extend it when
you add a new parser.

## CI

`.github/workflows/build.yml` runs three jobs on pushes to `main` and PRs:

- **build-and-test** — `/WX` Release build, all 19 suites.
- **coverage** — Debug build under OpenCppCoverage, Cobertura XML uploaded as
  the `coverage-xml` artifact.
- **quality** — `clang-format` and `cppcheck` on the changed C/C++ files
  (non-blocking for now), with a `cppcheck-report` artifact.

Qt archives are cached between runs. The CI builds are the source of truth for
warnings; keep them green.

## Third-party binaries

The installer bundles `yt-dlp.exe` and `ffmpeg.exe`. Fetch them with pins and
checksum verification:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\fetch-tools.ps1
```

The script pins the yt-dlp version and SHA-256 and the FFmpeg essentials
version (9.1 `essentials_build` archive), its archive SHA-256, and the
extracted `ffmpeg.exe` SHA-256 in `scripts\fetch-tools.ps1`, verifies both
before use, and writes `assets\tools\tools.lock.json` (gitignored) with the
hashes of the files it produced. `make-setup.ps1` re-verifies vendored
copies against that lock and fails packaging when a vendored copy cannot
be verified. To bump a pin, update the version/hash in the script in a
dedicated commit — do not switch back to `releases/latest` or to FFmpeg's
rolling `ffmpeg-release-*` alias.

Qt is pinned to 6.8.0 in CI and installed by aqtinstall, which verifies the
downloaded archive against download.qt.io's SHA-256 by default.

Do not commit binaries (`assets/tools/*.exe` and `dist/*.exe` are ignored).

## Packaging

```powershell
powershell -ExecutionPolicy Bypass -File .\make-setup.ps1
powershell -ExecutionPolicy Bypass -File .\make-setup.ps1 -SkipBuild
```

NSIS is looked up in `$env:MAKENSIS`, `PATH`, then the conventional install
locations. The output is `dist\Moodify-Setup.exe`. Version tags (`v*`) build
and publish the installer from `.github/workflows/release.yml`; keep
`CHANGELOG.md` and the NSIS version in sync with the tag.

The single-file native updater is packaged from the same staging with
`-Updater` (helper-free stage; `MoodifyPayloadPacker` appends the
compressed payload to the built `MoodifyUpdater.exe`):

```powershell
powershell -ExecutionPolicy Bypass -File .\make-setup.ps1 -Updater
```

The output is `dist\MoodifyUpdater.exe` — one EXE that fresh-installs,
updates (closes Moodify natively, no PowerShell), and uninstalls. It
never ships or replaces loose `ffmpeg.exe`/`yt-dlp.exe`; when the user
has no usable copy it downloads the pinned builds from
`tools.lock.json` into `%LOCALAPPDATA%\Moodify\tools\`. Test it end to
end (dummy Moodify processes, no install touched) with:

```powershell
powershell -ExecutionPolicy Bypass -File tools\updater\test-updater.ps1
```

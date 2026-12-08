# Changelog

All notable changes to Moodify are documented here. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html) — the version in
`CMakeLists.txt` (`MOODIFY_VERSION`) must stay in sync with the NSIS version
numbers in `setup/Moodify.nsi`.

## [2.5.6] - 2026-12-07

### Fixed
- **Local Liked Songs "disappearing" once Spotify was connected**: the
  sidebar's single Liked Songs entry silently switched from on-device
  likes to Spotify saved tracks when authenticated. Local and Spotify
  likes are now separate playlists — the pinned local "Liked Songs"
  (heart-button likes on this device) always shows local tracks, and a
  new pinned "Spotify Liked Songs" entry appears only while a Spotify
  account is connected.
- **Installer "Error opening file for writing: …\ffmpeg.exe"** when updating
  over a running Moodify. Setup now detects a running Moodify before
  extracting, asks for confirmation (Retry/Cancel), closes it gracefully
  (falling back to a force-close), and stops leftover bundled
  `ffmpeg.exe`/`yt-dlp.exe` helpers from the install folder — scoped by
  executable path so unrelated system FFmpeg installs are never touched.
  The uninstaller does the same before removing files.
- In-app updates no longer race the installer: confirming an install now
  stops playback, the FFmpeg DSP pipeline and any yt-dlp download before
  the installer is launched, so bundled binaries are never locked.

### Added
- **Themed update confirmation UI** (`UpdateDialog`, in the frosted-card
  style of the other in-app dialogs) replacing the plain system prompts:
  update available (with installer size), download progress with
  byte counts and Cancel, "ready to restart" confirmation that explains
  Moodify will close, and error state with Retry.
- `YtDlp::stopAllProcesses()` to halt search/download helpers on demand.
- `setup/kill-moodify-helpers.ps1`: the install-folder-scoped helper
  cleanup used by the installer/uninstaller.
- Fresh README screenshots, including the new update dialog, Settings
  and Equalizer pages.

## [2.5.0] - 2026-12-07

- Notifications with Windows toasts, persistent local profile, playback
  improvements (see the `Release 2.5.0` commit for details).

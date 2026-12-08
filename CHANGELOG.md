# Changelog

All notable changes to Moodify are documented here. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html) — the version in
`CMakeLists.txt` (`MOODIFY_VERSION`) must stay in sync with the NSIS version
numbers in `setup/Moodify.nsi`.

## [2.5.7] - 2026-12-08

### Fixed
- **Volume stuck/reset**: the saved volume was overwritten with 40 on
  every launch instead of being restored, `effectiveVolume()` capped
  output at 70% (slider 100% could never reach full volume; 50% ≈ 29%
  output), and click-scrubbing the volume/seek sliders froze the value
  when the cursor left the thin slider rect. Saved volume is now
  restored, the curve spans the full range, and scrub drags grab the
  mouse until release.
- **Music videos not playing**: yt-dlp's generic MP4 selector picked
  AV1-in-MP4 streams, which Windows Media Foundation cannot decode
  (black surface). Downloads now force H.264 (`vcodec^=avc`, degrading
  720p → 480p), new cache files are marked `.video.avc.` so legacy AV1
  cache entries are discarded instead of replayed, and a video that
  still fails to decode falls back to its audio stream.
- **Settings toggles showing on while actually off**: toggle defaults
  are now persisted on first bind so stored settings cannot diverge
  from what consumers read, and the Discord/Normalize defaults were
  aligned with their toggles.

### Added
- **Precise lyrics matching**: LRCLIB search and KuGou candidates are
  now scored by normalized title/artist identity (diacritic- and
  punctuation-insensitive, "(feat. …)"/"(Official Video)" tails
  stripped) plus duration proximity, with synced-ness only a small
  tiebreak — a synced wrong song (same title, different artist) no
  longer beats or passes as the right lyrics. Covered by a new
  `tst_lyrics` unit suite.
- Whole-app verification pass before this release (unit tests,
  installer install-over-running-app test, volume restore test, and
  a codec check of the new video download selector).

### Removed
- Screenshots from the README (and `docs/screenshots/`).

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

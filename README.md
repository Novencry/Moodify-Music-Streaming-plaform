# Moodify

![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11-blue)
![Language](https://img.shields.io/badge/C%2B%2B20-00599C)
![Framework](https://img.shields.io/badge/Qt-6.8%20Widgets-41CD52)
![License](https://img.shields.io/badge/license-GPL--3.0-blue)

A Windows desktop music player built with **C++20**, **Qt 6 Widgets**, **Qt Multimedia**, and **CMake** — combining a frosted-glass, Spicetify-Bloom-inspired UI with YouTube audio playback (`yt-dlp`), Spotify & YouTube metadata/library integration, multi-provider synced lyrics, Discord Rich Presence with Listen Along, and a 10-band hardware-accelerated DSP equalizer.

## ⚠️ Disclaimer

> **Moodify is a personal learning project. It is not affiliated with, endorsed by, or connected to Spotify, YouTube, Google, Discord, or any artist or label.**

- **YouTube access is via `yt-dlp`, which is not sanctioned by YouTube's Terms of Service.** Spotify's Web API does not stream audio either — it is used here for search, library, and metadata only. Any audio you hear in Moodify is resolved and cached locally on your own machine via `yt-dlp`.
- **Do not distribute or monetize this project**, and do not use it in ways that infringe copyright. All trademarks, artwork, lyrics, and recordings belong to their respective owners. Lyrics are fetched from third-party providers (or your own local Lyrica server) and are shown for personal, private listening only.
- The installer bundles third-party binaries (Qt runtime, FFmpeg, `yt-dlp`, VC++ runtime) under their own licenses; see the License section below.
- Software is provided **“as is”, without warranty of any kind**, express or implied. The authors are not liable for any damages arising from its use. Streaming availability, artwork, and lyrics depend on external services and may change or break at any time.
- If you enjoy the music, please support the artists through official channels.

---

## Features

- **Shell & navigation** — frameless window with custom [`TitleBar`](src/panels/TitleBar.h) (back/forward history, home, global search pill, profile, window controls), collapsible [`LibrarySidebar`](src/panels/LibrarySidebar.h), collapsible [`NowPlayingPanel`](src/panels/NowPlayingPanel.h) (reorderable queue, artist bio, credits), and a compact floating [`PlayerBar`](src/panels/PlayerBar.h) with seek scrubbing, volume, shuffle, and repeat.
- **Single-instance app** — launching Moodify again forwards to the already-running window and raises it, instead of opening a rival player with competing playback/Discord state. Set `MOODIFY_ALLOW_MULTIPLE_INSTANCES=1` to opt out.
- **Home & discovery** — `All / Music / Podcasts` filters, **Quick Picks** (recently played + chart tracks in random order), *Recently played* (local play history merged with Spotify history when connected), and a **Top 50** album-card rail for your country from the free iTunes chart feed.
- **Search that shows everything** — live search across YouTube (`yt-dlp`) and Spotify (when signed in) with `Songs / Artists / Playlists / Albums / Music Videos / Covers / Remixes / Podcasts` tabs. The specialised tabs show full scrollable lists with durations and variant badges (Live, Karaoke, slowed + reverb, …); the `All` view keeps the hero-card layout. Focusing the empty search bar opens a dropdown — flush-mounted to the bar with matched corners, a green accent outline, and a fade-in animation, like one continuous surface — holding your **persistent search history** (kept across restarts, most recent first). The country’s **Top 50** itself lives on the home page as an album rail, from the same free iTunes chart feed ([`CountryChartsManager`](src/services/CountryChartsManager.h), country configurable via `moodify/lastfm/country`, default Philippines).
- **Artist, album & playlist pages** — discography/bio pages, full album tracklist resolution ([`AlbumClient`](src/services/AlbumClient.h), [`DeezerAlbumClient`](src/services/DeezerAlbumClient.h), [`MusicBrainzClient`](src/services/MusicBrainzClient.h)), and playlist/album views backed by `QAbstractTableModel` + custom delegates.
- **Playback, prefetch & autoplay** — [`PlayerController`](src/player/PlayerController.h) manages queue/shuffle/repeat, resolves audio through [`YtDlp`](src/player/YtDlp.h) (disk-cached, with background prefetch of upcoming tracks), and continues with genre-matched tracks via Autoplay when the queue ends.
- **Repeat that’s easy to read** — the loop button cycles **Off → Repeat-One → Repeat-All → Off**, announcing each mode in the player bar (“Looping this song” / “Looping queue” / “Repeat off”). Manual Next always skips, even under Repeat-One. The chosen mode is persisted across restarts.
- **10-band equalizer & DSP** — [`EqualizerPage`](src/pages/EqualizerPage.h) is a page in the main content stack (not a separate window): a dark glass card with a power button, presets (*Flat, Bass Boost, Pop, Rock, Electronic, Vocal, Jazz, Late Night, Powerful, Custom*), and a draggable-dot graph over the live spectrum, with the preamp as a vertical slider on the right. Backed by `Player`’s FFmpeg PCM biquad pipeline. With the EQ off, playback uses the native Qt Multimedia path; enabling DSP features transparently switches pipelines (including on seek and restart).
- **Synced & karaoke lyrics** — [`LyricsPage`](src/pages/LyricsPage.h) talks to a local [Lyrica](https://github.com/Wilooper/Lyrica) server, falls back to multi-provider [`LyricsClient`](src/services/LyricsClient.h) and custom `.arch` JS modules ([`ArchModuleManager`](src/services/ArchModuleManager.h)), with click-to-seek and smooth scrolling.
- **Fullscreen player** — full-bleed blurred-artwork backdrop, cover art, transport/volume controls, and synced lyrics (`Esc` exits, `Space` toggles play/pause, `M` mutes, arrow keys seek / adjust volume).
- **Sanded-glass iTunes-style UI with dynamic accent** — the library, content panel and player bar are light frosted slabs (white tint over the glass, 24px radii, specular top-light) standing out from a blurred-artwork backdrop that crossfades (650ms) every time a new song plays; when idle the backdrop is a deep accent-tinted crimson/violet/teal mesh so the glass reads as frosted even before anything plays, while the right panel stays dark glass. The transport is a floating pill player bar with a dark inset now-playing capsule. [`Theme`](src/theme/Theme.h) extracts the accent color from the current track’s cover art and re-skins the whole UI live.
- **Artwork that heals itself** — covers are cached, retried after transient failures (with a short cooldown), refetched after cache eviction, and `.webp` artwork URLs are normalised to `.jpg` (no WebP image plugin is deployed).
- **Discord Rich Presence** — shows the current track as a **Listening** activity (title, artist, artwork, elapsed time). Activity updates are coalesced to at most one per 2 seconds so rapid skipping doesn’t trip rate limits. (The former Listen Along / Join sharing was removed.)
- **Desktop integration & persistence** — Windows 11 media controls (the system media flyout, lock screen, and media keys show the current track, artwork, seek bar, and transport/shuffle/repeat controls via SMTC), a minimal system-tray icon (click to open the main window; right-click menu has just Show and Close), minimize-to-tray, keyboard shortcuts, and persistent settings/state (volume, shuffle, repeat, queue, play history, listening stats) in `QSettings`/local files.
- **Languages** — Settings → Display → Language ships full **Filipino** and **Spanish** translations for Settings/dialogs (Indonesian/Japanese/Korean shells fall back to English source text), numbers/dates follow the system locale, and lyrics can be **translated or romanized** via your Lyrica server (Settings → Developer → Lyrics, or the Translate pill on the lyrics page) with timing intact.
- **Deezer search fallback** — keyless Deezer track search merges into Search results (with its own carousel) when Spotify isn't connected; tracks resolve through yt-dlp like Spotify ones.
- **Local files & playlists that move** — import a music folder into the "Local Files" playlist (Settings → Playback), import/export playlists as `.m3u` (sidebar create menu / playlist context menu), a **sleep timer**, a **download-cache manager** (size + clear), and one-click **diagnostics export** for bug reports.
- **Mini-player** — the pip button in the player bar opens a floating always-on-top pill with cover art and transport controls; drag it around, double-click or hit restore to return to the main window.
- **Scrobbling** — fully-played songs (>= 30 s) can be reported to your **ListenBrainz** account (Developer settings; token stored with DPAPI like your other keys), and the heart button now mirrors likes to **Spotify Liked Songs** for Spotify tracks.
- **Caches that survive restarts** — lyrics and metadata provider results are persisted to disk (`lyrics-cache.json`, `metadata-cache.json`) instead of being re-fetched on every launch.
- **In-app updates with a confirmation dialog** — Moodify checks GitHub Releases for a newer build (configurable repo via `moodify/updateRepo`, opt-out in Settings) and walks you through it in a themed [`UpdateDialog`](src/widgets/UpdateDialog.h): what's new and how big the installer is → download progress (with Cancel) → a restart confirmation that warns playback will stop. Confirming the install first stops playback, the FFmpeg DSP pipeline and any yt-dlp downloads, so setup never collides with a locked `ffmpeg.exe`; and if you run the installer manually while Moodify is open (including in the tray), setup itself now asks, closes Moodify gracefully, and only then extracts.
- **Local library database** — the sidebar “Create playlist” button (or + button) opens a frosted create popover with **Playlist**, **Blend** (your recent plays mixed with trending chart tracks), and **Folder** (organize playlists into collapsible folders you can delete and move playlists into). Playlists are created with a default name and renamed inline in the playlist header; folders are renamed inline in the sidebar row. Playlists can also be deleted from the sidebar; add tracks from any track’s menu (or create-and-add in one step), remove them from the playlist page, and everything persists in a local SQLite database (`moodify.db`, via [`LocalLibrary`](src/services/LocalLibrary.h)) — no account needed. Local playlists show in *Your Library* under the Playlists filter alongside your Spotify/YouTube ones. Liked songs are likewise split by source: the pinned **Liked Songs** always shows your on-device likes (heart button), while **Spotify Liked Songs** — shown only while a Spotify account is connected — shows your Spotify saved tracks, so connecting Spotify never makes your local likes “disappear”.

## Download

Grab **`Moodify-Setup.exe`** from the [GitHub Releases](https://github.com/Novencry/Moodify-Music-Streaming-plaform/releases) page (latest: **v3.0.9**, see [`CHANGELOG.md`](CHANGELOG.md)). Binaries are not committed to this repository (they are built and attached by the `release` workflow on version tags); a normal clone is source-only. The installer bundles the Qt runtime, FFmpeg (for the DSP equalizer), `yt-dlp` (for YouTube search/playback), and the VC++ runtime. Upgrading over a running Moodify is safe: setup asks first, closes the app (and any leftover bundled `ffmpeg.exe`/`yt-dlp.exe` helpers in the install folder), then installs.

To build the installer locally, drop `yt-dlp.exe` (and optionally `ffmpeg.exe`) into `assets\tools\` first — both are gitignored — then run `make-setup.ps1`, which writes `dist\Moodify-Setup.exe`.

## How it works

```mermaid
flowchart LR
    subgraph UI["Qt Widgets UI"]
        MR["MainWindow / TitleBar / Sidebar"]
        HP["Home · Search · Playlist · Artist"]
        PB["PlayerBar · NowPlaying · Fullscreen"]
        LY["Lyrics · Equalizer"]
    end
    PC["PlayerController<br/>queue · shuffle · repeat · autoplay"]
    PL["Player<br/>native QMediaPlayer ⇄ FFmpeg DSP pipeline"]
    YT["YtDlp resolver<br/>disk cache + prefetch"]
    SVC["Services<br/>Spotify · YouTube · Lyrics/Lyrica · Charts · Albums"]
    RPC["DiscordRichPresence<br/>Listening activity · 2s coalescing"]
    MR --- HP
    MR --- PB
    MR --- LY
    HP --> PC
    PB --> PC
    PC --> PL
    PC --> YT
    HP --> SVC
    PC -. track changes .-> RPC
```

Playback of a YouTube-sourced track resolves (or reuses from cache) an audio file via `yt-dlp`; music/lyric videos resolve a `.video.mp4`. Spotify is metadata-only. When DSP features (EQ above flat, preamp, EBU R128, pitch, spatial) are active, `Player` decodes with FFmpeg and runs 10 biquad bands in-process; otherwise it hands the file to Qt Multimedia untouched.

---

## Requirements

| Tool | Purpose |
|------|---------|
| Windows 10/11 | OS |
| Visual Studio 2022 Build Tools (C++ workload) | MSVC C++20 compiler |
| CMake ≥ 3.21 + Ninja | Configure & build |
| Qt 6.5+ (`Widgets`, `Multimedia`, `Network`, `Svg`, `Concurrent`, `Qml`) | UI + audio + JS module runtime |
| `yt-dlp` on `PATH` (or `assets/tools/yt-dlp.exe`) | YouTube search & audio cache |
| FFmpeg (`ffmpeg.exe`) | Decoding / yt-dlp muxing / 10-band EQ DSP |
| NSIS 3.x *(optional)* | Building `dist/Moodify-Setup.exe` via `make-setup.ps1` |

> The prebuilt installer already bundles Qt, FFmpeg, `yt-dlp`, and the VC++ runtime — you only need the toolchain above to *build from source*.

## 1. Install the toolchain (once)

```powershell
cd D:\MusicPlayer
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
```

Installs Python, Git, CMake, Ninja, FFmpeg, `yt-dlp`, VS 2022 Build Tools, and Qt 6.8 MSVC 64-bit into `C:\Qt\6.8.x\msvc2022_64`. Logs go to `%TEMP%\musicplayer-setup.log`.

## 2. Build, run, and package

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1
powershell -ExecutionPolicy Bypass -File scripts\run.ps1
```

`build.ps1` wraps the CMake presets. Pass `-Preset debug` (or `relwithdebinfo`)
to build into `build\debug` / `build\relwithdebinfo`; the default `release`
preset keeps the usual `build\` output.

Manual CMake build (from an x64 Native Tools Command Prompt for VS 2022):

```bat
set QTDIR=C:\Qt\6.8.0\msvc2022_64
cmake --preset release
cmake --build --preset release
ctest --preset release
build\Moodify.exe
```

`windeployqt` runs automatically post-build to copy the Qt runtime next to `build\Moodify.exe`. Presets and contribution workflow (tests, formatting, verified third-party binaries) are documented in [`CONTRIBUTING.md`](CONTRIBUTING.md).

To rebuild the installer (`dist/Moodify-Setup.exe`, ~175 MB with bundled FFmpeg/`yt-dlp`) — NSIS is looked up in `$env:MAKENSIS`, `PATH`, then `C:\Users\denze\tools\nsis\makensis.exe`:

```powershell
powershell -ExecutionPolicy Bypass -File .\make-setup.ps1            # build + package
powershell -ExecutionPolicy Bypass -File .\make-setup.ps1 -SkipBuild  # package the existing build only
```

### Diagnostic self-test

To test `yt-dlp` download and `Player` playback outside the UI:

```powershell
build\MusicPlayerSelfTest.exe 5NV6Rdv1a3I 6
```

Downloads/reuses the cached audio for that YouTube video ID, plays for 6 seconds, prints position/state, and exits with `0` (`OK`) or `1` (`FAILED`).

### Unit tests

QtTest suites in [`tests/`](tests/) cover the extracted pure logic — shuffle/repeat/queue index arithmetic, play-history JSON, the SQLite local library, and DPAPI token storage:

```powershell
cmake --build build
ctest --test-dir build --output-on-failure
```

CI builds with warnings-as-errors (`/WX` on MSVC) and runs the suites on every push and pull request; see [`.github/workflows/build.yml`](.github/workflows/build.yml). Design notes (singletons, test seams) live in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## 3. Account & service setup (optional)

Everything works without accounts; connecting them adds library/metadata features. Stored OAuth tokens, the YouTube client secret, and the Lyrica API key are protected at rest with Windows DPAPI (see `SecureTokenStore`) rather than sitting in `QSettings` as plaintext:

- **Spotify**: create an app at <https://developer.spotify.com/dashboard> with Redirect URI `http://127.0.0.1:8888/callback`, paste your Client ID under **Settings → Spotify account**, and sign in via PKCE OAuth to load your profile, playlists, liked songs, and search enrichment.
- **YouTube**: enable **YouTube Data API v3** in Google Cloud Console with a Desktop OAuth client (`http://127.0.0.1:8889/callback`) and connect under **Settings → YouTube account** to load your YouTube liked videos.
- **Lyrica**: point **Settings** at your local Lyrica server (default `http://127.0.0.1:9999`) for synced lyrics; Moodify falls back to built-in providers when it isn’t running.
- **Discord Rich Presence**: Rich Presence is on by default once you paste a Discord Application ID under **Settings → Discord Application ID** (create the app at <https://discord.com/developers>). The activity is published as *Listening* with the track title/artist and artwork; no Join/listen-along sharing is sent.

Diagnostics are written to:

```
%APPDATA%\MusicPlayer\MusicPlayer\MusicPlayer.log
```

The log records repeat/transport events (`Repeat mode:`, `Transport next`, `RepeatOne: restarting`), Discord RPC errors, single-instance forwarding, and artwork failures with HTTP status and URL — send that slice when reporting a bug.

### Developer helpers

When set, environment variables control startup state and automated screenshots:

- `SPOTIFYCLONE_START`: `home`, `search:<text>`, `playlist:<id>`, `album:<title>`, `artist:<name>`, `settings`, `profile`, `liked`, `lyrics`, `queue`, `equalizer`, or `fullscreen`
- `SPOTIFYCLONE_SCREENSHOT=<png>`: saves a window grab and exits
- `SPOTIFYCLONE_CAPTURE_DELAY=<ms>`: wait before capturing
- `SPOTIFYCLONE_VOLUME=<0-100>`: initial volume
- `SPOTIFYCLONE_DUMP=1`: dumps widget geometry to `geometry.txt` in the app-data directory (`SPOTIFYCLONE_DUMP_PATH` overrides the file path)
- `MOODIFY_ALLOW_MULTIPLE_INSTANCES=1`: bypass single-instance forwarding (screenshot automation already bypasses it)

## Troubleshooting

- **A cover stays a gradient:** it usually means the fetch failed once (the new log lines show the HTTP status/URL). Covers now retry automatically; if one URL is permanently broken it will keep falling back to the generated gradient/initials tile by design.
- **Discord presence not updating:** make sure Rich Presence is enabled and a track is *playing* (the activity clears on pause).
- **Nothing happens on a second launch:** that’s single-instance forwarding — the running window is raised instead. Quit Moodify from the tray first if you truly need a fresh process, or set `MOODIFY_ALLOW_MULTIPLE_INSTANCES=1`.
- **Setup says “Error opening file for writing: …\ffmpeg.exe”:** an older installer was extracting over files held open by a running Moodify (its bundled `ffmpeg.exe`/`yt-dlp.exe` helpers count too). Current installers detect this, ask, and close Moodify for you. On an old installer, quit Moodify completely first — including from the system tray — and check Task Manager for leftover `ffmpeg.exe`/`yt-dlp.exe` processes from the Moodify folder.

## Project layout

```
CMakeLists.txt
resources.qrc
make-setup.ps1              installer packaging (stage -> NSIS)
assets/
  icons/                    app icon (.ico / .rc)
  tools/                    optional bundled yt-dlp.exe for packaging
scripts/
  setup.ps1                 installs toolchain & Qt
  build.ps1                 MSVC + CMake + Ninja build + windeployqt
  run.ps1                   builds & launches build\Moodify.exe
setup/
  Moodify.nsi               NSIS installer script -> dist\Moodify-Setup.exe
  kill-moodify-helpers.ps1  stops leftover bundled helpers in $INSTDIR (used by the installer)
dist/
  Moodify-Setup.exe         installer output of make-setup.ps1 (gitignored;
                            published via GitHub Releases, not committed)
tests/                      QtTest unit suites (queue, JSON, LocalLibrary,
                            SecureTokenStore) — run via ctest
tools/
  selftest.cpp              console playback self-test executable
src/
  app/                      main (single-instance + protocol registration), MainWindow, Backend
  data/                     Track, Navigation, SampleData, TrackRegistry, SavedLibrary
  pages/                    HomePage, SearchPage, PlaylistPage, ArtistPage,
                            LyricsPage, FullscreenPlayer, ProfilePage,
                            SettingsPage, EqualizerPage
  panels/                   TitleBar, LibrarySidebar, NowPlayingPanel, PlayerBar
  player/                   Player, PlayerController, PlaybackQueue,
                            PlayHistoryStore, YtDlp
  services/                 SpotifyClient, YouTubeClient, LyricsClient, UpdateChecker,
                            LyricaClient, ArchModuleManager, MetadataClient,
                            AlbumClient, DeezerAlbumClient, MusicBrainzClient,
                            CountryChartClient, CountryChartsManager, JamendoClient, LocalLibrary, SecureTokenStore, ArtworkCache,
                            DiscordRichPresence, ListeningStats
  theme/                    Theme (QSS, palette extraction, SVG icons, covers)
  widgets/                  AvatarWidget, BrowseTile, CardActions, CardFactory,
                            CoverWidget, MediaCardWidget, ModalDialog, QuickPickCard,
                            UpdateDialog,
                            ToggleSwitch, TrackDelegate, TrackMenu,
                            TrackRowWidget, TrackTableModel, TrackTableView,
                            WrapLabel
```

*(Note: `Qt6::Qml` is only linked when `MOODIFY_ARCH_MODULES=ON` (for `QJSEngine` in `ArchModuleManager`, currently never instantiated); the entire UI is pure Qt Widgets with no QML or Qt Quick.)*

## License

This project is licensed under the **GNU General Public License v3.0** — see [`LICENSE`](LICENSE).

Bundled or referenced third-party components keep their own licenses, including Qt (LGPL/GPL), FFmpeg (LGPL/GPL depending on build), `yt-dlp` (Unlicense/MIT-style), and the Microsoft VC++ runtime. Spotify, YouTube, Discord, and all artist/label names and artwork are trademarks/content of their respective owners; Moodify is not affiliated with them. See the [Disclaimer](#-disclaimer) above.

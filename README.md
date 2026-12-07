# Spexi

![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11-blue)
![Language](https://img.shields.io/badge/C%2B%2B20-00599C)
![Framework](https://img.shields.io/badge/Qt-6.8%20Widgets-41CD52)
![License](https://img.shields.io/badge/license-GPL--3.0-blue)

A Windows desktop music player built with **C++20**, **Qt 6 Widgets**, **Qt Multimedia**, and **CMake** — combining a frosted-glass, Spicetify-Bloom-inspired UI with YouTube audio playback (`yt-dlp`), Spotify & YouTube metadata/library integration, multi-provider synced lyrics, Discord Rich Presence with Listen Along, and a 10-band hardware-accelerated DSP equalizer.

![Spexi home screen: library sidebar, quick picks, recently played, and country charts](docs/screenshots/home.png)

## Screenshots

| Search with variant tabs, hero result, and full song lists | Playlist page with blurred header and track table |
|---|---|
| ![Search results for ikaw lamang skusta, showing the hero card, Songs list with durations and variant badges, and artist carousel](docs/screenshots/search.png) | ![Liked Songs playlist page with artwork header, play controls, and track table](docs/screenshots/liked.png) |

## ⚠️ Disclaimer

> **Spexi is a personal learning project. It is not affiliated with, endorsed by, or connected to Spotify, YouTube, Google, Discord, or any artist or label.**

- **YouTube access is via `yt-dlp`, which is not sanctioned by YouTube's Terms of Service.** Spotify's Web API does not stream audio either — it is used here for search, library, and metadata only. Any audio you hear in Spexi is resolved and cached locally on your own machine via `yt-dlp`.
- **Do not distribute or monetize this project**, and do not use it in ways that infringe copyright. All trademarks, artwork, lyrics, and recordings belong to their respective owners. Lyrics are fetched from third-party providers (or your own local Lyrica server) and are shown for personal, private listening only.
- The installer bundles third-party binaries (Qt runtime, FFmpeg, `yt-dlp`, VC++ runtime) under their own licenses; see the License section below.
- Software is provided **“as is”, without warranty of any kind**, express or implied. The authors are not liable for any damages arising from its use. Streaming availability, artwork, and lyrics depend on external services and may change or break at any time.
- If you enjoy the music, please support the artists through official channels.

---

## Features

- **Shell & navigation** — frameless window with custom [`TitleBar`](src/panels/TitleBar.h) (back/forward history, home, global search pill, profile, window controls), collapsible [`LibrarySidebar`](src/panels/LibrarySidebar.h), collapsible [`NowPlayingPanel`](src/panels/NowPlayingPanel.h) (reorderable queue, artist bio, credits), and a compact floating [`PlayerBar`](src/panels/PlayerBar.h) with seek scrubbing, volume, shuffle, and repeat.
- **Single-instance app** — launching Spexi again (shortcut, `spexi://` link, or a Discord **Join** click) forwards to the already-running window and raises it, instead of opening a rival player with competing playback/Discord state. Set `SPEXI_ALLOW_MULTIPLE_INSTANCES=1` to opt out.
- **Home & discovery** — `All / Music / Podcasts` filters, **Quick Picks** (recently played + chart tracks in random order), *Recently played* (local play history merged with Spotify history when connected), and a **Top 50** album-card rail for your country from the free iTunes chart feed.
- **Search that shows everything** — live search across YouTube (`yt-dlp`) and Spotify (when signed in) with `Songs / Artists / Playlists / Albums / Music Videos / Covers / Remixes / Podcasts` tabs. The specialised tabs show full scrollable lists with durations and variant badges (Live, Karaoke, slowed + reverb, …); the `All` view keeps the hero-card layout. Focusing the empty search bar opens a dropdown — flush-mounted to the bar with matched corners, a green accent outline, and a fade-in animation, like one continuous surface — holding your **persistent search history** (kept across restarts, most recent first). The country’s **Top 50** itself lives on the home page as an album rail, from the same free iTunes chart feed ([`CountryChartsManager`](src/services/CountryChartsManager.h), country configurable via `spexi/lastfm/country`, default Philippines).
- **Artist, album & playlist pages** — discography/bio pages, full album tracklist resolution ([`AlbumClient`](src/services/AlbumClient.h), [`DeezerAlbumClient`](src/services/DeezerAlbumClient.h), [`MusicBrainzClient`](src/services/MusicBrainzClient.h)), and playlist/album views backed by `QAbstractTableModel` + custom delegates.
- **Playback, prefetch & autoplay** — [`PlayerController`](src/player/PlayerController.h) manages queue/shuffle/repeat, resolves audio through [`YtDlp`](src/player/YtDlp.h) (disk-cached, with background prefetch of upcoming tracks), and continues with genre-matched tracks via Autoplay when the queue ends.
- **Repeat that’s easy to read** — the loop button cycles **Off → Repeat-One → Repeat-All → Off**, announcing each mode in the player bar (“Looping this song” / “Looping queue” / “Repeat off”). Manual Next always skips, even under Repeat-One. The chosen mode is persisted across restarts.
- **10-band equalizer & DSP** — [`EqualizerDialog`](src/pages/EqualizerDialog.h) offers presets (*Flat, Bass Boost, Pop, Rock, Electronic, Vocal, Jazz, Late Night, Powerful, Custom*), preamp, and a live spectrum, backed by `Player`’s FFmpeg PCM biquad pipeline. With the EQ off, playback uses the native Qt Multimedia path; enabling DSP features transparently switches pipelines (including on seek and restart).
- **Synced & karaoke lyrics** — [`LyricsPage`](src/pages/LyricsPage.h) talks to a local [Lyrica](https://github.com/Wilooper/Lyrica) server, falls back to multi-provider [`LyricsClient`](src/services/LyricsClient.h) and custom `.arch` JS modules ([`ArchModuleManager`](src/services/ArchModuleManager.h)), with click-to-seek and smooth scrolling.
- **Fullscreen player** — full-bleed blurred-artwork backdrop, cover art, transport/volume controls, and synced lyrics (`Esc` exits, `Space` toggles play/pause, `M` mutes, arrow keys seek / adjust volume).
- **Dark liquid-glass UI with dynamic accent** — translucent gradient-glass panels with specular edge highlights over a blurred-artwork backdrop that crossfades (650ms) every time a new song plays. [`Theme`](src/theme/Theme.h) extracts the accent color from the current track’s cover art and re-skins the whole UI live.
- **Artwork that heals itself** — covers are cached, retried after transient failures (with a short cooldown), refetched after cache eviction, and `.webp` artwork URLs are normalised to `.jpg` (no WebP image plugin is deployed).
- **Discord Rich Presence & Listen Along** — shows the current track, and with *Listen Along* enabled friends see Discord’s native **Join** button (party + join secret; activities carrying both buttons and secrets are rejected by Discord, so none are sent). Activity updates are coalesced to at most one per 2 seconds so rapid skipping doesn’t trip rate limits. The app registers the `discord-<application_id>://` protocol handler itself (see setup below), accepts Ask-to-Join requests, and a friend who clicks Join lands in your session in sync.
- **Desktop integration & persistence** — system-tray minimize/menu/notifications, keyboard shortcuts, and persistent settings/state (volume, shuffle, repeat, queue, play history, listening stats) in `QSettings`/local files.
- **Local library database** — the sidebar “Create playlist” button (or + button) opens a frosted create popover with **Playlist**, **Prompted Playlist (Beta)** (describe a vibe, tracks are generated for you), **Blend** (your recent plays mixed with trending chart tracks), and **Folder** (organize playlists into collapsible folders you can rename, delete, and move playlists into). Playlists can also be created, renamed, and deleted from the sidebar; add tracks from any track’s menu (or create-and-add in one step), remove them from the playlist page, and everything persists in a local SQLite database (`spexi.db`, via [`LocalLibrary`](src/services/LocalLibrary.h)) — no account needed. Local playlists show in *Your Library* under the Playlists filter alongside your Spotify/YouTube ones.

## Download

Grab **`dist/Spexi-Setup.exe`** from this repository (stored with Git LFS — a normal clone needs `git lfs pull`, or just download the file from the GitHub web UI). The installer bundles the Qt runtime, FFmpeg (for the DSP equalizer), `yt-dlp` (for YouTube search/playback), and the VC++ runtime, and registers the `spexi://` and `discord-<application_id>://` protocol handlers so Discord Join clicks and `spexi://join/…` links launch Spexi on your machine.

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
    RPC["DiscordRichPresence<br/>party + join secret · 2s coalescing"]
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
| NSIS 3.x *(optional)* | Building `dist/Spexi-Setup.exe` via `make-setup.ps1` |

> The prebuilt installer already bundles Qt, FFmpeg, `yt-dlp`, and the VC++ runtime — you only need the toolchain above to *build from source*.

## 1. Install the toolchain (once)

```powershell
cd D:\Spexi
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
```

Installs Python, Git, CMake, Ninja, FFmpeg, `yt-dlp`, VS 2022 Build Tools, and Qt 6.8 MSVC 64-bit into `C:\Qt\6.8.x\msvc2022_64`. Logs go to `%TEMP%\spexi-setup.log`.

## 2. Build, run, and package

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1
powershell -ExecutionPolicy Bypass -File scripts\run.ps1
```

Manual CMake build (from an x64 Native Tools Command Prompt for VS 2022):

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.8.0/msvc2022_64
cmake --build build
build\Spexi.exe
```

`windeployqt` runs automatically post-build to copy the Qt runtime next to `build\Spexi.exe`.

To rebuild the installer (`dist/Spexi-Setup.exe`, ~175 MB with bundled FFmpeg/`yt-dlp`) — NSIS is looked up in `$env:MAKENSIS`, `PATH`, then `C:\Users\denze\tools\nsis\makensis.exe`:

```powershell
powershell -ExecutionPolicy Bypass -File .\make-setup.ps1            # build + package
powershell -ExecutionPolicy Bypass -File .\make-setup.ps1 -SkipBuild  # package the existing build only
```

### Diagnostic self-test

To test `yt-dlp` download and `Player` playback outside the UI:

```powershell
build\SpexiSelfTest.exe 5NV6Rdv1a3I 6
```

Downloads/reuses the cached audio for that YouTube video ID, plays for 6 seconds, prints position/state, and exits with `0` (`OK`) or `1` (`FAILED`).

## 3. Account & service setup (optional)

Everything works without accounts; connecting them adds library/metadata features:

- **Spotify**: create an app at <https://developer.spotify.com/dashboard> with Redirect URI `http://127.0.0.1:8888/callback`, paste your Client ID under **Settings → Spotify account**, and sign in via PKCE OAuth to load your profile, playlists, liked songs, and search enrichment.
- **YouTube**: enable **YouTube Data API v3** in Google Cloud Console with a Desktop OAuth client (`http://127.0.0.1:8889/callback`) and connect under **Settings → YouTube account** to load your YouTube liked videos.
- **Lyrica**: point **Settings** at your local Lyrica server (default `http://127.0.0.1:9999`) for synced lyrics; Spexi falls back to built-in providers when it isn’t running.
- **Discord Rich Presence**: Rich Presence is on by default once you paste a Discord Application ID under **Settings → Discord Application ID** (create the app at <https://discord.com/developers>). No Dev Portal URL-scheme setup is needed for Join: the app registers the `discord-<application_id>://` handler on Windows at startup (and the installer registers it for the default app ID), which is what lets a friend’s Join click launch Spexi on their machine — they just need Spexi launched/installed there once. Note the app sends **no custom activity buttons**: Discord rejects activities carrying both buttons *and* secrets (error 5005); the native Join button comes from the party + join secret instead.

Diagnostics are written to:

```
%APPDATA%\Spexi\Spexi\Spexi.log
```

The log records repeat/transport events (`Repeat mode:`, `Transport next`, `RepeatOne: restarting`), Discord RPC errors, single-instance forwarding, and artwork failures with HTTP status and URL — send that slice when reporting a bug.

### Developer helpers

When set, environment variables control startup state and automated screenshots:

- `SPOTIFYCLONE_START`: `home`, `search:<text>`, `playlist:<id>`, `album:<title>`, `artist:<name>`, `settings`, `profile`, `liked`, `lyrics`, `queue`, or `fullscreen`
- `SPOTIFYCLONE_SCREENSHOT=<png>`: saves a window grab and exits
- `SPOTIFYCLONE_CAPTURE_DELAY=<ms>`: wait before capturing
- `SPOTIFYCLONE_VOLUME=<0-100>`: initial volume
- `SPOTIFYCLONE_DUMP=1`: dumps widget geometry to `build/geometry.txt`
- `SPEXI_ALLOW_MULTIPLE_INSTANCES=1`: bypass single-instance forwarding (screenshot automation already bypasses it)

## Troubleshooting

- **A cover stays a gradient:** it usually means the fetch failed once (the new log lines show the HTTP status/URL). Covers now retry automatically; if one URL is permanently broken it will keep falling back to the generated gradient/initials tile by design.
- **Discord Join button missing:** make sure Rich Presence is enabled, a track is *playing* (presence clears on pause), and *Listen Along* is on under Settings. On a friend’s machine, Spexi must have been launched/installed at least once so the `discord-<id>://` handler exists.
- **Nothing happens on a second launch:** that’s single-instance forwarding — the running window is raised instead. Quit Spexi from the tray first if you truly need a fresh process, or set `SPEXI_ALLOW_MULTIPLE_INSTANCES=1`.

## Project layout

```
CMakeLists.txt
resources.qrc
make-setup.ps1              installer packaging (stage -> NSIS)
assets/
  icons/                    app icon (.ico / .rc)
  tools/                    optional bundled yt-dlp.exe for packaging
docs/screenshots/           README screenshots
scripts/
  setup.ps1                 installs toolchain & Qt
  build.ps1                 MSVC + CMake + Ninja build + windeployqt
  run.ps1                   builds & launches build\Spexi.exe
setup/
  Spexi.nsi               NSIS installer script -> dist\Spexi-Setup.exe
dist/
  Spexi-Setup.exe         prebuilt installer (Git LFS)
tools/
  selftest.cpp              console playback self-test executable
src/
  app/                      main (single-instance + protocol registration), MainWindow, Backend
  data/                     Track, Navigation, SampleData, TrackRegistry, SavedLibrary
  pages/                    HomePage, SearchPage, PlaylistPage, ArtistPage,
                            LyricsPage, FullscreenPlayer, ProfilePage,
                            SettingsPage, EqualizerDialog
  panels/                   TitleBar, LibrarySidebar, NowPlayingPanel, PlayerBar
  player/                   Player, PlayerController, YtDlp
  services/                 SpotifyClient, YouTubeClient, LyricsClient,
                            LyricaClient, ArchModuleManager, MetadataClient,
                            AlbumClient, DeezerAlbumClient, MusicBrainzClient,
                            CountryChartClient, CountryChartsManager, JamendoClient, LocalLibrary, ArtworkCache,
                            DiscordRichPresence, ListeningStats
  theme/                    Theme (QSS, palette extraction, SVG icons, covers)
  widgets/                  AvatarWidget, BrowseTile, CardActions, CardFactory,
                            CoverWidget, MediaCardWidget, QuickPickCard,
                            ToggleSwitch, TrackDelegate, TrackMenu,
                            TrackRowWidget, TrackTableModel, TrackTableView,
                            WrapLabel
```

*(Note: `Qt6::Qml` is linked solely for `QJSEngine` in `ArchModuleManager`; the entire UI is pure Qt Widgets with no QML or Qt Quick.)*

## License

This project is licensed under the **GNU General Public License v3.0** — see [`LICENSE`](LICENSE).

Spexi is a rebrand of [Moodify](https://github.com/Sica777/Moodify-Music-Streaming-plaform), originally created by Sica777 and contributors. The original project is also GPL-3.0.

Bundled or referenced third-party components keep their own licenses, including Qt (LGPL/GPL), FFmpeg (LGPL/GPL depending on build), `yt-dlp` (Unlicense/MIT-style), and the Microsoft VC++ runtime. Spotify, YouTube, Discord, and all artist/label names and artwork are trademarks/content of their respective owners; Spexi is not affiliated with them. See the [Disclaimer](#-disclaimer) above.

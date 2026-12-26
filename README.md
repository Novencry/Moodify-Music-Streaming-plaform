# Moodify

A Qt 6 / C++20 desktop music player for Windows: YouTube, Spotify, Jamendo
and Deezer catalogs, local files, lyrics, an FFmpeg DSP chain (10-band EQ,
loudnorm, crossfade, pitch/spatial), and a local-first library, no account
required for most features.

**Current release: v3.7.1.** Highlights:

- **Android design parity**: the same visual language as the Android
  app, Poppins typography, expressive shapes, and real frosted-glass
  panels/player bar over the blurred-artwork backdrop, with Android
  motion timings (1000 ms backdrop crossfade, press-scale cards,
  surface play pills) adapted to desktop sizes.
- **Live radio in search**: playable stations from Radio Browser
  (radio-browser.info, no key/account) as their own search section.
- **Search suggestions while typing**: history matches plus remote
  YouTube Music suggestions and recommended songs/artists/albums in
  the search bar dropdown (Android parity); pick a song and it plays.
- **Discord sign-in**: optional Discord account connection in Settings
  (same authorization flow as the Android app); Rich Presence keeps
  working over the desktop Discord pipe either way.
- **Radio & Play Next** from every track/artist/album menu.
- **Downloads & offline mode**: per-playlist downloads, a Downloaded view,
  cache management, and an offline-only playback toggle.
- **Stream-first playback** (hybrid, from the Android app's method):
  songs start from a progressive stream and fall back to the resumable
  download cache automatically; streamed songs can cachefill in the
  background while they play (Settings → Playback).
- **Lyrics parity with Android**: YouLyPlus (TTML/word-timed) and
  YouTube auto-subtitles providers join the race, and the karaoke
  fill sweeps inside each word like the Android renderer.
- **Podcasts**: RSS subscriptions with episode lists, auto-downloads, and
  per-episode resume positions.
- **Release Radar** on Home plus bell notifications for new releases from
  artists you follow.
- **Made for You**: Discover Weekly, Daily Mix, and Daylist-style mixes,
  and taste feedback (Hide / Dislike / "Don't
  play this artist") respected by radio, autoplay, and mixes.
- **Your Year in Music**: a Wrapped-style recap with an exportable
  summary card.
- **Backup & restore** (one verified `.zip` bundle) and **playlist sharing**
  (`moodify://` links and portable playlist files).
- **Music videos** play in the Now Playing/fullscreen surfaces and the
  mini-player (picture-in-picture); playback itself stays audio-first at
  the highest streamed quality. **Local tag editing** for MP3/FLAC files.
- **Accessibility**: font scaling, a high-contrast theme, screen-reader
  announcements, and a customizable keyboard-shortcuts editor.
- **DJ button** in Your Library: plays up to 50 random songs picked from
  your most played and your recommendations, new on every click.
- **Free Spotify-style plumbing, no paid services**: yt-dlp streams
  the best audio your quality setting allows into the local cache
  (the next three queued tracks prefetch silently), and Automatic
  quality adapts the bitrate tier to measured download bandwidth.
  Plays, skips, and likes stay in a local SQLite store and feed three
  on-device recommendation signals: history co-occurrence, text-token
  matching, and FFmpeg-extracted audio features (energy, brightness,
  tempo) for cold-start discovery of never-played songs.
- **Optional cloud AI (Groq free tier, BYOK)**: with your own free
  Groq API key (Settings → Developer), DJ set intros are generated in
  batched requests prefetched per upcoming set, and Discover Weekly
  gets one AI rerank per weekly refresh. Cloud-only (no local model
  endpoint); every feature falls back to its local logic when AI is
  off, unconfigured, or rate-limited.
- **Together listening sessions**: host or join a shared listening
  room by code from the player bar: host-authoritative queue,
  position and play-state sync, guest control and add-track requests
  with approvals, and Discord presence advertises the room so
  friends can join from Listen Along clicks.
- **JS modules (`.arch`)**: Android `.arch` provider packages load
  on PC as-is (Settings → Developer → JS modules: install, reload,
  per-module settings). Playback consults module providers before
  the yt-dlp stream attempt.
- **Lyrics.ovh fallback & universal links**: a plain-text
  lyrics.ovh last-resort when every synced provider misses, and
  “Copy universal link (song.link)” in track menus; a link that
  fans out to the recipient's own streaming service (link-out only).

- **Changelog:** [CHANGELOG.md](CHANGELOG.md) · **Contributing/build:** [CONTRIBUTING.md](CONTRIBUTING.md) · **Architecture:** [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- **Upstream README:** [README.upstream.md](README.upstream.md) (the original project this fork builds on).

**Contents**
- [Screenshots](#screenshots)
- [Architecture & diagrams](#architecture--diagrams)
- [Changelog](#changelog)
- [Code review](#code-review)
- [What's left to do](#whats-left-to-do)

---

## Screenshots

|  |  |
|---|---|
| ![Home](screenshots/01-home.png) | ![Playing on Home](screenshots/02-playing-home.png) |
| *Home: Made for You mixes, library rail, glass player bar* | *Playing: Now Playing panel and frosted player bar* |
| ![Fullscreen player with lyrics](screenshots/03-fullscreen.png) | ![Search suggestions](screenshots/10-search.png) |
| *Fullscreen player with synced lyrics* | *Search: suggestions while typing* |
| ![Settings](screenshots/09-settings.png) | ![Mini-player](screenshots/07-miniplayer.png) |
| *Settings: grouped cards, audio quality* | *Mini-player: picture-in-picture bar* |

More captures (dark variants, player-bar close-ups, playlist views)
live in [`screenshots/`](screenshots/).

## Architecture & diagrams

Desktop layout mirrors the Android app: presentation → services →
playback → storage, with catalogs and stream resolution behind one
provider chain. Full notes (AppContext injection, secrets, testing)
are in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

```mermaid
flowchart TB
    subgraph UI["Presentation: src/pages · src/panels · src/widgets · src/theme"]
        MAIN["MainWindow<br/>Home · Search · Library · Player · Lyrics · Settings"]
    end
    CTX["AppContext<br/>composition root built in main()"]
    subgraph SVC["Services: src/app · src/services · src/data"]
        BC["Backend + PlayerController<br/>orchestration, DJ · mixes · radio"]
        PQ["PlaybackQueue · PlayHistoryStore<br/>queue/shuffle/repeat · history"]
        BC --- PQ
    end
    subgraph RES["Stream resolution: first hit wins"]
        direction LR
        R1["Local / downloaded file"]
        R2["Audio cache<br/>(resumable, prefetch ×3)"]
        R3[".arch JS modules<br/>(QJSEngine)"]
        R4["yt-dlp progressive stream<br/>settings quality tier"]
        R5["yt-dlp download<br/>cache fill"]
        R1 --> R2 --> R3 --> R4 --> R5
    end
    DSP["Player: Qt Multimedia ⇄ FFmpeg DSP<br/>10-band EQ · loudnorm · crossfade · pitch/spatial<br/>own audio thread"]
    CAT["Catalogs, fetched on demand<br/>YouTube · Spotify metadata/import · Jamendo<br/>Deezer · Radio Browser · iTunes · MusicBrainz"]
    LYR["Lyrics race<br/>YouLyPlus · YouTube subtitles · synced providers<br/>→ lyrics.ovh plain-text fallback"]
    EXT["On demand<br/>Discord presence + sign-in · Together rooms<br/>RSS podcasts · AI (Groq BYOK) · diagnostics relay"]
    STO[("On-device storage<br/>SQLite moodify.db · JSON history/library<br/>DPAPI tokens · audio cache · podcasts/")]
    MAIN --> CTX --> BC
    BC -->|"resolve audio"| RES --> DSP
    BC --> CAT
    BC -.-> LYR
    BC -.-> EXT
    BC <--> STO
    DSP -->|"now playing"| MAIN
```

**Playing a song:** the queue hands the track to `PlayerController`,
the resolver chain above returns a stream or cached file (stream
URLs are never persisted; they expire), and the player starts it
immediately, background-filling the cache when enabled. The next
three queued tracks prefetch silently; a failed song is skipped
while playing (stopping after five failures in a row). Plays,
skips and likes land in the local SQLite store and feed the
on-device recommenders and the DJ/mix builders. See the sequence
diagram in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md#diagrams).

---

# Changelog
Newest first, in two groups. Full detail, split into Added, Changed and Fixed, is in [CHANGELOG.md](CHANGELOG.md).

**Our changes (`azu`, not in upstream):**

## 2026-12-25: Minimal theme, a Settings audit and readable lyrics (branch `azu-minimal`)
- **Minimal theme:** black, flat and quiet, modelled on the Spotify desktop page (Settings, Developer mode).
- **Flat menus and dialogs:** in Minimal, the profile, notification and create menus, dialogs, profile page, equalizer and mini player are plain and solid.
- **Now playing panel:** cover, About the artist, Credits and the next song; the queue opens from the player bar.
- **Settings:** every control traced to what it does. Font size, sleep timer, ListenBrainz token check, "Check now", theme and shortcuts fixed; controls that cannot do anything are off.
- **Fixes:** lyrics that faded away late in long songs, lyrics readable on white covers, no boxes behind lyric lines, sharp player bar icons, search filters that wrap, no more em dashes in the app.
- **DJ:** a button in Your Library, no longer a "DJ Mix" entry or page.
- **Lighter:** a song is no longer decoded into memory whole (about 23 MB a minute); the lyrics background is drawn once and reused, and full-size covers share a 16 MB memory budget.
- **Removed:** the Smart playlists row on Home.
- **Checked:** 40/40 app tests, 109/109 bot tests, screenshots at 100% and 150% font size. **Not tested by hand:** sign-ins, bot buttons, sound.

## 2026-12-23: new Home, artist pages, DJ Mix, library order; Discord bot behind Developer mode
- **Home:** tiles of your last playlists and artists, "Jump back in", then "Your top mixes" per artist and genre.
- **Artist pages:** top songs, releases, similar artists and a biography for any artist.
- **Removed:** the DJ button on Home and its spoken session; DJ Mix in the library stays.
- **Settings:** Developer mode comes last, with everything it unlocks below it.
- **Library:** DJ Mix, drag to reorder, pin to top; Podcasts and Downloaded only show when they hold something.
- **Discord bot:** "Play in Discord" plays the song you clicked and carries on in playlist order. The bot now needs Developer mode (Settings, Developer).
- **Fixes:** thin windows, songs YouTube's search does not find, Discover Weekly's artist radio.
- **Checked:** 40/40 app tests, 109/109 bot tests, screenshots of Home. **Not tested by hand:** the bot in a real voice channel.

## 2026-12-14: Discord bot 0.3.0, Discord play follows Moodify
- **Right song, right cover:** the bot searches "Artist - Song audio" and prefers results named after the song, so it no longer plays medleys or live cuts; the player bar shows the bot's cover.
- **Moodify's controls apply:** shuffle, and picking another song while the bot plays; the Now playing panel, lyrics, progress, fullscreen, mini player and backdrop follow the bot's song.
- **Now playing messages:** the bot can post each song it starts in a text channel you pick per server.
- **Logs:** timed steps, and why a play did not start.

## 2026-12-13: Discord bot follows you, installs from Moodify; on 3.7.1; pushed
- **Play in Discord, follow me:** right-click a song or a Your Library playlist. Moodify starts the bot, the bot joins the voice channel you are in (it knows you as the Discord application's owner), follows you between channels while the song continues, takes play/pause/next/previous from the player bar (which shows a Discord icon with Stop), keeps the PC awake, and exits when the play ends, after 15 s without you in voice, after 1 minute paused, or when Moodify closes.
- **Install bot:** the bot ships inside Moodify.exe; Settings installs it to `%LOCALAPPDATA%\Moodify` with a private Node.js 24 (checksum-pinned) and Moodify's own yt-dlp and FFmpeg. Update and Remove bot too. The bot token is stored encrypted, never in plain text.
- **Skip silence at the start of songs:** YouTube downloads start at the first sound (0.15 to 3 s of near-digital silence skipped); quiet intros, own files, podcasts and radio untouched.
- **Fixes:** the bot no longer crashes on a missing yt-dlp or hangs on a stalled download; success pop-ups became player-bar messages; about 60 strings became translatable; English plurals ("27 tracks"); empty states; Tab and Enter work on cards; the "Durati…" header; four new style checks.
- **Merged upstream 3.7.1** and pushed `azu` (GitHub's push protection flagged a fake token in a test; the unpushed history was rewritten once to split it).
- **Checked:** 37/37 app tests, 90/90 bot tests, GitHub's build and bot-test workflows. **Not tested by hand yet** (see `docs/TESTING_AND_STATUS.md`).

## 2026-12-12: code review and hidden UI bug pass
- **Reviewed:** our changes since upstream (services, Discord bot, UI) by three reviewers, plus screenshots of 8 screens.
- **Fixed:** the bot crashing on a missing yt-dlp and hanging on a stalled download; Moodify showing the bot Offline while it played; a wrong pairing code dropping a working pairing; player-bar messages that never cleared; cached songs deleted on any playback error; a broken `.arch` import deleting the installed module; partial backup restores, and backups able to change where data is sent; the squeezed crash-report paragraph in Settings; "&" in server, channel and playlist names. Details in [CHANGELOG.md](CHANGELOG.md).
- **Checked:** build, 36/36 app tests, 40/40 bot tests, Settings screenshots. **Not tested by hand as a user yet.**

## 2026-12-12: upstream 3.5.1 to 3.7.0 merged, reviewed and fixed
- **Merged:** upstream 3.5.1, 3.6.0 and 3.7.0 into `azu`; every fork fix was checked again after each merge (window crash fix, offline downloads, Spotify downloader, Musixmatch, compact layout, window snap, crash-report opt-out).
- **Crash and security fixes on upstream code:** changing the language deleted a stack window (crash); `.arch` unpack spliced paths into a PowerShell command; backup restore let `..\` zip entries escape and could delete the live database; share links could ask for a multi-GB allocation; FLAC covers over 16 MiB corrupted files; Together hosts ignored their own guest settings; Discord "Ask to join" was auto-accepted; 3.6.0's Discord sign-in let crafted `discord-` links pass Qt options and showed callback error text as HTML.
- **Privacy:** diagnostics were filed as public GitHub issues on every launch with the log tail (song titles, searches, room codes). Reports now go only after a crash, can be turned off in Settings, redact drive and network paths, and the disclosure says what they contain.
- **Things that did not work:** radio search (3.6.0) queried a host that answers 404 to every API call and never returned a station; it now uses the API mirrors with failover. Offline downloads lived in the cache that the 800 MiB cycle wipes; they now have their own folder. A skipped song kept downloading; artist radio restarted the current song; songs added from the artist page showed 0:00.
- **Tests:** the intermittent `ai` hang came from the DJ clock looking up the time zone online during tests with no timeout; fixed, and the whole suite now also passes in parallel. 35 suites, none of them use the network.
- **Checked:** build (StyleLint included) and all tests after each step; language switch both ways, second-launch restore, Settings layout and a live radio search in the running app.

## 2026-12-11: direct Spotify downloader for imported playlists
- **Upstream base:** 3.0.9.
- **"Download as mp3":** a new item in the song right-click menu for Spotify (and YouTube) songs. It uses the same path the player already walks when a Spotify song starts, read the Spotify page for title and artist, find the YouTube match, run yt-dlp, but saves to a readable file name (`Artist - Title.mp3`) under `Music/Moodify` instead of the opaque playback cache. With ffmpeg available the file is a real mp3 with cover-art and metadata tags embedded, so Explorer previews and car stereos see the song. Without ffmpeg the file lands in its source container (webm/m4a) at the same name. If the mp3 is already on disk the menu item flips to "Show downloaded mp3" and opens the folder instead of downloading again.
- **"Download playlist as mp3":** on the playlist page's "More" menu, queues every song in the view for download, one after the other. The player status line shows "Downloading … 42% (3/10)" while it runs. "Open download folder" sits next to it and opens the current target in Explorer.
- **Where the files go:** defaults to `Music/Moodify`. Settings → **Storage → Download folder** has a picker to change it (and a Reset button to restore the default). The choice is remembered per profile.
- **Why it's "direct":** this reuses work the app already did, the resolver's scraped title+artist, its YouTube match cache, its rejection list, so a song you already played once downloads without a second Spotify page fetch or a second YouTube search. Spotify sign-in is not needed (the public page is enough, the same way the Heartthrob worker does it).
- **Not changed:** the playback cache. Streaming and prefetch keep using opaque names in AppData/Cache; these direct downloads are a separate, user-visible pile under Music.
- **Checked:** build and all 17 test suites green. Not checked in the running app: no song has been downloaded end-to-end from a running build yet (the rebuilt exe is next to the old one you are still using, at `build\Moodify.running-locked.exe`; close your running instance to pick up the new build).

**Already in upstream (`main`):** the entries below are also in upstream's README; some started on `azu` and were taken in upstream.


## 2026-12-11: Android design parity (PC skin)
- **Same visual language as the Android app, at PC sizes:** Poppins everywhere in the stylesheet (the font was already bundled); expressive shapes (menus 24, dialogs 28, cards/thumbs 16, list thumbs ~10-ratio, list pills stadium-rounded); accent-tinted section titles in Settings with grouped-card rows.
- **Glass that reads as glass:** the floating player bar is now a translucent tint over the blurred-artwork backdrop in both modes (bright specular top stop, stronger rim, shadow kept while playing), panel specular edges are stronger, and the backdrop wash is lighter so artwork color shows through the frost. The mini-player paints the blurred cover under its tint with a specular rim; the player/lyrics backdrops use Android's BLUR_GRADIENT stop ramp (`.55/.48/.42/.38/.35` + black `.05`).
- **Motion:** backdrop crossfade 420 → 1000 ms and page fade 250 ms from transparent (Android's values); cards/tiles/covers gained the Android press-scale (0.96 grid, 0.98 list rows); overlay play buttons are now surface-colored circles like Android's; the fullscreen transport adopts Android's arrangement (slider above transport, surface play pill with the 90 ms corner morph, translucent skip/toggle tiles) at desktop sizes.
- **Lyrics:** distance fade follows Android's ramp toward ~0.10 alpha, distant lines get a soft-focus overdraw blur again, backdrop crossfade 700 ms.
- **Checked:** release build (StyleLint included) and the accessibility/dropdown/toggletab/appcontext/lyrics suites pass; screenshots of Home (idle + playing), the player bar, fullscreen player with lyrics, and the mini-player verified in-app.

## 2026-12-09: 3.2.1: EQ power fix; always-on diagnostics
- **EQ on/off fixed:** turning the equalizer off now actually bypasses it. The DSP mix ignored the power toggle whenever loudnorm kept the pipeline running, so gains kept applying. Regression-tested at the mix-builder level.
- **Diagnostics reporting:** anonymous crash/performance reports (versions, device/OS facts, startup + crash flags, scrubbed log tail, aggregate counts; no listening history or personal files) are collected automatically and sent to the configured endpoint; Settings shows a permanent disclosure row and there is intentionally no on/off toggle. Reports queue locally when no endpoint is configured yet.

## 2026-12-09: 3.2.0: radio, downloads, podcasts, mixes, sharing, accessibility
- **Radio & Play Next:** "Start radio" for tracks, artists, and albums, plus a first-class "Play next" everywhere; local candidates score instantly, then a follow-up search extends the queue.
- **Downloads & offline:** per-playlist Download toggle, Downloaded library view, cache management, and an offline-only mode enforced in the resolver.
- **Podcasts:** RSS subscriptions (paste a feed URL), episode lists, auto-downloads, and per-episode resume positions.
- **Release Radar:** Home feed of new albums from followed artists, fed by existing release notifications and the local catalog.
- **Personalization:** Discover Weekly / Daily Mix / Daylist auto-refreshing mixes, rule-based Smart Playlists, Hide/Dislike/"Don't play this artist" respected by radio, autoplay, mixes, search, and home rows, and a Wrapped-style **Your Year in Music** recap with PNG export.
- **Portability:** checksum-verified backup/restore `.zip` (staged restore applied at next launch), `moodify://` playlist share links and `.moodify-playlist.json` files (export from a playlist's More menu; import from the Create menu).
- **Video:** music-video toggle in the player bar and picture-in-picture in the mini-player.
- **Local tags:** edit title/artist/album/cover on MP3 and FLAC files from the track menu, persisted to library and file.
- **Accessibility:** font scaling, high-contrast theme, screen-reader track announcements, customizable keyboard shortcuts.
- **Optional AI:** local prompt-to-playlist on Home ("something for a rainy drive") and opt-in DJ intro lines.
- **Checked:** build and all 28 test suites green; new suites cover radio seeding, downloads, RSS parsing/resume, mixes/smart rules, backup round-trip, tag round-trips, prompt/DJ, and accessibility. Startup improved by the measured lazy-Player/lazy-Queue deferrals and search-result caching (see `MOODIFY_PROFILE_TIMING`).

## 2026-12-09: narrow windows; streaming quality for cached songs
- **Upstream base:** 3.0.9.
- **Narrow windows:** the window can now be 640 px wide (it was 1080), so it fits a quarter of a portrait screen. Below 1080 px it switches to a compact layout: the library folds to its icon rail, the right panel steps aside, and the title and player bars drop their secondary buttons (theme, friend activity, devices, equalizer, fullscreen, mini-player). Opening Now playing or Queue then fills the content area; picking anything in the library or Home brings the page back. Widening the window restores the full layout as you left it.
- **Long song titles:** the player bar shortens them with "..." (full title in the tooltip) instead of letting them widen the bar.
- **Quick picks:** two columns when four don't fit, instead of cutting off the fourth.
- **Streaming quality:** a raised quality now applies to songs already in the cache. New downloads carry their quality in the file name; a cached copy below the current setting is downloaded again, and the old copy is removed. A copy at or above the setting is reused (no data spent). If the new download fails (for example offline), the old copy still plays. Songs cached by older builds have no quality tag and keep being reused until the 800 MB cache cycle clears them.
- **Housekeeping:** removed the `azu-3.0.9` branch and the leftover worker folders under `.claude/worktrees` (their work is all on this branch).
- **Checked:** build and all 17 test suites green (`ytdlpquality` now also covers which cached copy is picked). In the running app (test profile): dragged the window to about 700 px wide, compact layout fits with nothing cut off, Now playing swaps with the page and Home swaps back, maximizing restores sidebar, right panel and all buttons. Also seen on screen for the first time: the library repair message (on a deliberately damaged test library), the Date added column, the Artists row (real artists only), the artist page, Settings search with and without matches, the crossfade slider's 1 s to 12 s range, and the Home empty state. Not checked: streaming quality by listening or by a real re-download (no media was played).

## 2026-12-09: window snap; no audio stutter while resizing
- **Upstream base:** 3.0.9.
- **Snap to halves and quarters:** drag the window by its title bar to a screen edge or corner and Windows fits it to the left or right half, or to a quarter (top-left, top-right, bottom-left, bottom-right). Dragging to the top maximizes it, and dragging a maximized window away restores it. The window is still frameless: it now carries the Windows sizing frame styles with the frame itself hidden, so this is Windows' own snap.
- **Where it can't fit:** a screen edge that touches another monitor is not an edge for the mouse, so the cursor crosses over instead of snapping (true for every app). A snap target narrower than the window's 1080 x 680 minimum (for example a quarter of a portrait 1440-wide screen) gets the minimum size instead.
- **Music stuttered while resizing:** with normalize, EQ, pitch or spatial on, playback runs through ffmpeg, and the code that fed its audio to the speakers ran on the UI thread. A resize drag keeps that thread busy, so the sound card ran dry. That feeding now runs on its own audio thread. A brief gap also used to restart the whole pipeline; now only a real device error does.
- **Cleanup:** the seven copies of "switch between the normal player and the ffmpeg pipeline" are one function now.
- **New test:** `dspengine` blocks the UI thread for 800 ms and checks the audio kept flowing (it fed 0 ms with the old design and passes with the new one), and that a song plays to its end.
- **Checked:** build and all 17 test suites green. In the running app: real mouse drags snapped to the left half (1280 x 1392), top-left and bottom-left quarters (1280 x 696), a top half on the portrait screen, and maximize (client exactly the work area, nothing clipped). Edge resizing still works. Not checked by ear: playback in the app during a resize drag.

## 2026-12-09: Settings that said one thing and did another
- **Upstream base:** 3.0.9.
- **Normalize volume:** it only works through ffmpeg. Without ffmpeg the setting was saved but did nothing. Now the toggle and the volume level are greyed out, with a tooltip saying ffmpeg is needed. With ffmpeg installed nothing changes.
- **Crossfade:** the slider went down to 0 s, but the player never fades for less than 0.2 s. The range is now 1 to 12 s, and a 0 saved by an older build plays as 1 s. Turning crossfade off is the "no fade" option.
- **Checked and left as is:** streaming quality works for songs downloaded after the change (cached songs keep their quality); language applies after a restart; the 4 toggles Tab skips are the hidden developer-mode rows.
- **New test:** `toggletab` proves Tab reaches every visible Settings-style toggle in order.
- **Checked:** build and all 16 test suites green. Settings page rendered with and without ffmpeg: normalize is on with it, greyed out without it. Not seen: the crossfade slider minimum (below the visible part of the page), the tooltip text.

## 2026-12-09: ported onto 3.0.9; Spotify import fixed (damaged library)
- **Upstream base:** 3.0.9 (branch `azu-3.0.9`).
- **Why "Import from Spotify" stopped working:** the Spotify side was fine. The local library database was damaged: a build launched from a Claude session runs with redirected AppData, so `moodify.db` and its `-wal` journal ended up in two different folders and went out of step. Every playlist read and the import's track insert then failed with "database disk image is malformed".
- **Library self-repair:** on start, a read-only check finds a damaged database. A bad journal is set aside and the last saved state is used; if the main file is damaged too, the library is rebuilt from every readable row. The app tells you once what happened and where the damaged files were kept.
- **Agent launches are isolated:** a build started from a Claude session (or with `MOODIFY_PROFILE` set) uses its own data folder, settings and single-instance pipe, so it can never touch your real library again.
- **Date added:** local playlist songs record when they were added (old databases are migrated; older songs show no date).
- **Wrong Spotify matches:** "Wrong song? Find another match" in the song menu forgets the YouTube match and never picks that video for the song again; saved matches whose length is off are dropped.
- **Search Artists row:** shows real artists, not YouTube channel names ("- Topic", VEVO, labels, lyric channels).
- **Imported artist names:** non-breaking spaces from Spotify's page are normalised.
- **Build script:** parallel builds no longer overwrite each other's temporary batch file.
- **Dropped, 3.0.9 already has it:** audio cache cleanup and "Clear cache" (3.0.9 cycles the cache at 800 MB); search-popup black corners (3.0.9 made the popup a child overlay); safe chart-request teardown. Toast click ids: both fixed it; ours (base64url, tested) is kept.
- **Your library:** restored from the last intact copy (3 playlists, 232 songs, integrity check ok). The damaged file is kept next to it as `moodify.db.damaged-20261209-080815`. The Start menu shortcuts now open the real build output instead of a stale manual copy that no build refreshed.
- **Checked:** build and all 15 test suites green (3 new from upstream, 2 new here). The import ran against a copy of the damaged library: repaired to 3 playlists and 232 songs, then all 40 songs of the test playlist imported. The 3.0.9 build starts cleanly in the isolated profile. **Checked in the running app by you:** playlists back and Spotify import working. Not checked by eye: the repair message, the new menu item, the Artists row, the date column.

## 2026-12-08: same-name albums get their own cover
- **Upstream base:** 3.0.8.
- **Artwork:** the cover key now includes the artist, so two albums with the same name no longer share one cover. Keys saved by older builds (liked songs, playlists, history) are upgraded when they load. Placeholder covers still show only the album's initials.
- **Checked:** build and all 10 test suites green (new `locallibrary` test for same-name albums); app starts. Not checked by eye in the running app with two real same-name albums.

## 2026-12-08: review fixes and to-do items
- **Upstream base:** 3.0.8.
- **Independent review** of the whole branch, with 2 bugs fixed:
  - the theme stuck on the previous song when a cover failed to load;
  - songs that ended the queue were saved as 0 seconds listened.
- **Playback:**
  - a failed song is skipped while playing (stopping after 5 failures in a row); while paused, Play retries instead of faking playback;
  - replacing the queue resets shuffle and history.
- **Spotify matching:** looks at the top 3 YouTube results and rejects ones whose length is off, such as an "Extended Mix".
- **Discord:** no start time of 0, a reconnect after a bad message, and no update while paused.
- **Notifications:** clicks work with ids that contain spaces or `|`.
- **Library:**
  - old databases from before folders existed open again;
  - database commit errors are checked;
  - stale album search results are ignored.
- **UI:**
  - dark theme while nothing is playing, so idle rows are readable;
  - "LOCAL PLAYLIST" label;
  - empty Album and Date added columns hidden;
  - "Add to playlist" leaves out playlists that already have the song;
  - real Copy link links;
  - Tab reaches the Settings toggles and the track list.
- **Uninstaller:** removes only the files it installed.
- **Tests:** new unit tests for notifications, the queue, the library and Spotify matching (10 of 10 suites pass).

## 2026-12-08: moved onto upstream 3.0.8 and first push of `azu`
- **Upstream base:** 3.0.6, then 3.0.8.
- **Port:** all work was ported onto upstream 3.0.6. Each fix was re-checked against the new code, and fixes upstream already had were dropped.
- **Rebase:** onto 3.0.8, keeping upstream's newer update-dialog centering.
- **Workflow:** the build workflow also runs on `azu`, and can be started manually.

## 2026-12-08: visual sweep, style checks, Discord, Spotify matching
- **Upstream base:** the original clone.
- **Visual fixes:**
  - see-through dialogs and menus made solid;
  - square corners on popups, pages and the video box fixed;
  - clipped toggle pills fixed;
  - hardcoded green replaced with the theme accent;
  - unreadable text on pale album covers fixed.
- **Style checks:** `cmake/StyleLint.cmake` added, with 12 rules that fail the build.
- **Discord status fixed:**
  - a connection Discord ignored is retried;
  - text is fitted to Discord's limits;
  - the song is kept across the toggle.
- **Spotify songs matched the Heartthrob way:** via the Spotify page and "artist - title audio", with remembered matches.
- **Song switching:** the screen updates instantly when you change songs.

## 2026-12-07: first review and Spotify import
- **Upstream base:** the original clone, commit `7904d88` from 2026-12-06.
- **Bug fixes:** 42 fixes across security, crashes, playback, the queue, lyrics, pages and data safety.
- **Spotify import:** "Import from Spotify" for playlist links, with covers and a fast import.

---

# Code review

## Current state
- **Base:** upstream tag `v3.0.9` (from `Novencry/Moodify-Music-Streaming-plaform`), merged into `main`; the changelog below records the `azu` branch work it grew from.
- **Our work:** everything in the 3.2.x releases above; the feature roadmap (radio, downloads, podcasts, mixes, sharing, accessibility, prompt/DJ), the completed `AppContext` dependency-injection migration for the whole widget tree, and measured startup/perf deferrals. Architecture notes live in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
- **Build checks:**
  - the full build passes with warnings as errors;
  - the style lint (12 rules) passes;
  - all 33 test suites pass.
- **Checked in the running app:**
  - the app starts on 3.0.6 with our changes;
  - the update dialog and Create popover are solid with rounded corners;
  - "Import from Spotify" is in the Create popover;
  - the imported playlist shows its Spotify cover;
  - songs play with real sound (Windows audio meter peak 0.27).
- **Updates:** the in-app updater checks this repository's GitHub Releases.

## Version history
- **v1-on-7904d88:** the first round of work, on the original clone (before upstream 2.0.0). Its changelog covers every fix in detail, with how each was proven on the original code.
- **v2-on-v3.0.6:** that work ported onto 3.0.6. Each fix was checked against the new code; fixes upstream had already made were dropped.
- These patches are kept locally in `local-versions/` and are not part of this branch.

## How fixes were checked
- **Checked in app:** seen working in the running app (on the old base or on 3.0.6, as noted).
- **Probe:** proven with a small standalone test program.
- **Code only:** reviewed, build green, not run.

---

## Features

### Import from Spotify
- **Where:** Create popover, "Import from Spotify", then paste a playlist link.
- **Links:** playlist links with `?si=` or `/intl-xx/`, and `spotify:playlist:`. Album links get a clear message.
- **Without login:** reads Spotify's public page, at most 100 songs. The success message says so.
- **With login:** the official Spotify API gets every song.
- **Covers:** the playlist gets its Spotify cover. Every song gets its album art in the background.
- **Speed:** saving the songs takes one database write instead of 100 (from 1.4 s to 7 ms).
- **Checked in app** on both versions.

### Spotify songs matched the Heartthrob way
- **How:** the app reads each imported song's Spotify page for the exact title, artist and length, then has yt-dlp search YouTube for "artist - title audio".
- **Remembered matches:** stored in `spotify-matches.json`, so replays skip the search. A match that fails to download is searched again.
- **Everything else:** non-Spotify songs use yt-dlp as before.
- **Checked in app** on the old base, on a song that hadn't been downloaded yet.

### Discord status
- **What you see:** "Listening to Moodify" with the song, artist, cover and progress bar. **Checked by you** on the old base.
- **Fixes on 3.0.6:**
  - a 5 s connection watchdog, retry with backoff, and reconnect;
  - text fitted to Discord's limits (titles of 1 character or over 128 were rejected);
  - the song is kept when the setting is turned off and on.
- **Probe:** checked against your running Discord.

### Build checks (`cmake/StyleLint.cmake`, runs on every build)
Each rule fails the build with a message that names the fix. Each was proven to fail on a deliberate mistake.
- **Comma gradients:** `stop:0,` in a gradient (Qt silently drops it).
- **See-through windows:** `Qt::WA_TranslucentBackground` outside the theme code (use `Theme::roundPopup`).
- **Hand-built toggles:** toggles must use upstream's own toggle widgets.
- **Oversized radius:** a corner radius above half the box height, with padding and border counted.
- **CSS-only properties** Qt ignores (opacity, box-shadow, gap, transition, cursor).
- **Colours with the wrong number of values.**
- **Missing or wrong units** on `font-size` and `font-weight`.
- **Unused selectors** and **unused `[property=]` rules.**
- **Radius too big for a fixed size.**
- **Hardcoded green accent** in C++.

---

## Fixes in the current version

### Security and crashes
- **Startup arguments:** cleaned before Qt reads them. Adapted to 3.0.6's notification launches, which could carry text from chart data. **Code only** on 3.0.6; the original attack was proven on the old base.
- **Crash on exit** while the charts were loading. **Probe** on the old base.
- **Logins:** they survive an offline token refresh; only a real "invalid" answer logs you out. **Code only.**
- **Saved library:** written safely, a corrupt file is kept as a backup, and same-name playlists are kept apart. **Probe** (30 of 30 checks).
- **Memory leak** in Spotify album search. **Code only.**

### Playback and queue
- **Prefetch:** a similar title no longer plays the wrong file. **Code only.**
- **Queue:**
  - drag reorder keeps history and shuffle (a new "move", where upstream replaced the whole queue);
  - removing a song no longer removes its neighbour. Upstream's test expected the bug and was corrected; the test passes.
  - Delete works in the queue; its key handler was dead in 3.0.6. **Code only** on 3.0.6, **checked in app** on the old base.
- **Playback failures:** reported instead of being treated as the end of the song. **Code only.**
- **Jamendo:** works after turning the EQ off, and replays from history. **Code only.**
- **Pause actions:** Previous while paused, seek while paused, and Play after the queue ends all give sound. **Checked in app** on the old base.
- **Your pick:** a failed autoplay search no longer stops it. **Code only.**
- **Cache lookup:** ignores leftover partial files. **Code only.**
- **Mute:** applied to the audio at startup. **Code only.**
- **Song switching:** the title, cover and theme change at once, with the heavy work done after. **Checked in app** on the old base (under 0.3 s).

### Visual
- **Dialogs:** solid instead of see-through, with a dimmed backdrop and click-outside to cancel. Upstream's password field is kept. **Checked in app.**
- **Popups:** menus, dropdowns, the Create popover, the glass menu and search history are opaque and rounded through one owner. There are no see-through windows left. **Checked in app** for the Create popover.
- **Upstream windows converted:** the update dialog and mini-player are now opaque rounded windows. **Checked in app** for the update dialog.
- **Page corners:** no longer leak past the rounded content card.
- **Backdrop:** theme and backdrop follow the track as it settles, with a faster crossfade and darkening for pale covers.
- **Corner radii:** icon buttons, scrollbars and the table header are fixed.
- **Accent colour:** the hero play button, links and the popover badge follow the theme accent instead of a fixed green.
- **Video box:** rounded corners.
- **Player bar:** its height is worked out from its parts (3.0.6's content overflowed its bar).

### Pages and window
- **Artist page:**
  - the Verified badge only shows for verified artists;
  - Singles cards find and play the right release;
  - the cached photo shows on revisit.
- **Home:** Podcasts and empty sections show a message instead of a blank page.
- **Settings search:** hides empty sections and shows "No settings match your search."
- **Lyrics:**
  - the offset sign is correct;
  - unsynced lines can't be clicked to seek;
  - a "Loading lyrics" state.
- **Fullscreen arrow keys:** keep working after clicking a slider.
- **Progress bar:** keyboard and wheel seek.
- **Navigation:** a slow page load no longer moves you away from where you are.
- **Window state:**
  - the window isn't saved as fullscreen;
  - tray restore keeps it maximized;
  - a second launch restores the window properly.
- **Unknown album year:** no longer shows "2025".

---

## Review and fixes on 3.0.8
An independent read-only review (Opus) went through the whole branch commit. It traced the queue index remapping, the track-switch split, the library transactions, the token refresh, the Spotify import validation, the yt-dlp arguments and the startup argument filter, and found them correct. It found 2 real bugs, both fixed:
- **Theme stuck on the previous song.** If a cover failed to download, the theme never updated for that song (a porting regression). The placeholder theme now applies at once, and the real cover upgrades it. **Code only.**
- **Stats recorded 0 seconds.** A song that played to the end of the queue was saved as 0 seconds listened. Songs that end naturally now count as fully played. **Code only.**

Open items from the to-do list, now fixed:
- **Notification clicks.** Ids are encoded, so spaces and `|` survive Windows splitting the launch string. **Unit tests** cover round-trips and bad input.
- **Failed songs.**
  - While playing, a failed song is skipped. After 5 failures in a row it stops, so an offline Repeat-All queue can't cycle forever.
  - While paused, it no longer fakes playback; the next Play retries the load.
  - **Code only.**
- **Queue replace** resets history and shuffle inside the queue itself. It also fixed a hidden out-of-range read with shuffle on. **Unit test.**
- **Discord:**
  - the start time is never 0;
  - an oversized message now drops and reconnects the connection;
  - nothing is published while paused.
  - **Code only.**
- **Album search:** stale results can no longer report "album failed". **Code only.**
- **Library:**
  - liked-song saves and track removal check their database commit;
  - an old database from before folders existed no longer fails to open, because the folder index was created before its column. Found by a new test.
  - **Unit tests** for batch add, artwork fill, playlist covers and the cover column upgrade.
- **Spotify matching:** looks at the top 3 YouTube results and rejects any whose length differs from Spotify's by more than 15 s or 10%, so an "Extended Mix" is no longer picked. **Unit test.**
- **Idle contrast.** With nothing playing, the app stayed in light mode over a dark backdrop, which is upstream's own behaviour. It now uses dark glass until a song plays (subtitle contrast went from 3.0 to 7.1). **Probe.**
- **Labels:**
  - local playlists say "LOCAL PLAYLIST" once;
  - empty Album and Date added columns are hidden.
  - **Checked in app.**
- **Track menu:** "Add to playlist" leaves out playlists that already have the song. **Checked in app.**
- **Copy link:**
  - copies a real `open.spotify.com/track/...` or YouTube link;
  - it's disabled when no real id exists.
  - **Checked in app.**
- **Keyboard:** Tab reaches the Settings toggles and the track list. Space and Enter work, and a focus ring shows for keyboard focus. **Probe.**
- **Uninstaller:** it removes only the files it installed, then the folder only if it's empty. **Not runnable here** (NSIS isn't installed).

## Dropped, because upstream 3.0.6 already fixed them
- **Playback:** the EQ song length, the yt-dlp start-failure report, safe play-history saves, and the non-blocking audio stop.
- **Services:**
  - stale Spotify search results;
  - network timeouts (12 s in upstream);
  - the Discord huge-message freeze;
  - the "Listening" display;
  - Discord defaulting to on;
  - the Discord join-code limit (Listen Along was removed).
- **Theme:** the accent early-out, the gradient comma syntax, and the toggle geometry.
- **Pages:**
  - the lyrics header colours;
  - the EQ divider;
  - the EQ opening wipe;
  - "0 monthly listeners" in the banner;
  - same-name saved playlists;
  - the player bar cover size;
  - Prompted Playlist (removed upstream).

## Not added
- **Musixmatch lyrics from trntdweb.** That method pulls a hidden signing key out of Musixmatch's website code to get past their anti-scraping protection, so it won't be built. Musixmatch's official API with your own key is the option.

---

## Building from source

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

## Where songs and data live (all on your PC)
- **Audio:**
  - YouTube songs are downloaded in full by yt-dlp to `%LOCALAPPDATA%\MusicPlayer\MusicPlayer\cache\audio`, then played from there;
  - Jamendo streams;
  - Spotify only supplies song details;
  - a few upcoming songs are downloaded ahead (prefetch); the cache rotates at 800 MB (cleared and refilled), while tracks you explicitly download from a playlist keep their record in the Downloaded view and re-resolve if their cache file was rotated out.
- **Your data:**
  - playlists, likes, downloads, podcast subscriptions/episodes, taste feedback and smart playlists in SQLite (`moodify.db`);
  - play history and the saved library as JSON files;
  - listening stats in SQLite;
  - settings and tokens in the registry and the upstream secure token store;
  - Spotify matches in `spotify-matches.json`;
  - podcast episode downloads in `podcasts/` under the app-data folder.
- **Diagnostics (always on):** anonymous crash/performance reports, app/OS/Qt versions, device facts, aggregate counts (playlist/like/download counts only), a scrubbed log tail, and a crash flag, are sent automatically so bugs can be fixed from real-world logs. Settings shows a permanent disclosure row; there is intentionally no toggle. Reports queue locally in `diagnostics-outbox/` until an endpoint is configured (`MOODIFY_DIAGNOSTICS_URL` at build time, `MOODIFY_DIAGNOSTICS_ENDPOINT` at run time). No listening history, downloads, or personal files are ever included. Everything else is read-only against Spotify, YouTube, iTunes, Deezer, MusicBrainz, the lyrics sites and Jamendo, plus Discord on your PC.

---

# What's left to do

## Needs you
- **Discord voice bot:** merged into `azu`. Real playback needs your own bot token; follow `docs/TESTING_AND_STATUS.md`.
- **Test by hand:** everything since the 3.7.0 merge is pushed (on upstream 3.7.1) but has only passed automated tests; run `docs/TESTING_AND_STATUS.md` section 4.
- **Upstream report:** the security and correctness findings still in 3.7.1 are reported in [issue #32](https://github.com/Novencry/Moodify-Music-Streaming-plaform/issues/32) (2026-12-13), with the fix commits on `azu`. Private vulnerability reporting is off for the repository, so it is a regular issue without exploit details.

## Your decisions
- **Shared Groq key.** Release builds still compile the shared Groq key in as plain text, so anyone with the installer can use it. Fixing it needs a small proxy server, or bring-your-own-key only.

## Open, not started
- **Progress bar keyboard and wheel seek:** the player-bar slider is a plain `QSlider` (1 s steps); there is no wheel or arrow-key seek yet.
- **Local-network remote control:** design only, in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Not checked in the running app yet (code-reviewed, build and tests green)
- **Playback** (not tested by playing media): stream failure resuming at the same spot, a corrupt cached file being re-fetched, a skipped song not downloading, offline downloads moving into their own folder on first start, prefetch, pause/Previous/seek, mute at startup.
- **3.7.0 player bar:** its drop shadow now renders while playing; CPU cost while playing is not measured.
- **Discord:** real sign-in, the "Ask to join" prompt (needs a second account), reconnect and the watchdog.
- **Together:** guest-control checks against the real relay (its protocol lives in the Android repo).
- **Screens and controls:** lyrics states, fullscreen arrow keys, the mini-player, the uninstaller (needs an NSIS build).
- **"Wrong song? Find another match":** only on songs imported from Spotify.

## Housekeeping (on the dev machine)
- **Start-menu shortcuts:** both open the latest `build\Moodify.exe`. "Moodify" uses your real profile; "Moodify Dev" uses the `test` profile (`%APPDATA%\MusicPlayer\MusicPlayer-test`).
- **Build folder:** only the current `build\Moodify.exe`; the moved-aside copies and the old `MusicPlayer.exe` test copy, and the pre-rename `MusicPlayer.ilk`/`.pdb` were removed on 2026-12-12. The bot worktree is gone; `local-versions/` is hidden through `.git/info/exclude`.

# Changelog

All notable changes to Moodify are documented here. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html) — the version in
`CMakeLists.txt` (`MOODIFY_VERSION`) must stay in sync with the NSIS version
numbers in `setup/Moodify.nsi`.

This file has two parts:

- **Our changes:** work on the `azu` fork that is not in upstream.
- **Upstream releases:** the release notes from upstream (`main`), kept
  word for word. `azu` has every upstream release up to 3.7.0 merged in.

# Our changes (`azu` fork, not in upstream)

## [Unreleased: azu-minimal]

On the `azu-minimal` branch only, on top of everything in the next section.
The Minimal theme needs Developer mode; the rest applies to
every theme.

### Added
- **Minimal theme** (Settings, Developer mode): modelled on the Spotify
  desktop page. A black window with three dark panels, tight corners, covers
  without glow, a white play button, Home beside the search, and green only
  for what is on. Colors do not change with the song. It replaces the theme
  mode while it is on; your theme comes back when it, or Developer mode, is
  turned off.
- **Style check for em dashes**: the build fails on a new one in the app's
  source.

### Changed
- **Now playing panel**: a large cover, the song with its heart, About the
  artist with photo, fans, Follow and a short biography, Credits with a
  Follow button per artist, and the next song. The Now playing / Queue
  switch is gone: the player bar's Queue button and "Open queue" show the
  queue, and the same button or its X leads back.
- **Player bar**: the heart sits beside the song title.
- **Flat menus and dialogs in Minimal**: the profile, notification and create
  menus are plain lists on one solid color, without blur, gradients or icon
  badges. Dialogs, the profile page, the equalizer and the mini player follow,
  and outlined buttons have round ends. On playlist pages Save, Start radio and
  Download are icons with a tooltip, so they are no longer cut off.
- **Settings that cannot do anything are off**: pop-ups while announcements
  are off, silent notifications while pop-ups are off, the lyrics server's
  options while it is off, and Send crash reports in a build with no address
  to send them to (it says so).
- **Romanize lyrics** moved to the Lyrics section of Settings.
- **Less CPU while playing**: the progress bar redraws only when it moves a
  pixel instead of 30 times a second, on every page. The moving lyrics
  background is drawn once and reused, five times a second. In a test window
  Home settles under 1% of one core and the lyrics page at about 7%.
- **DJ is a button**, not a library entry: it plays random songs from your most
  played and your recommendations without opening a playlist. Chart hits you
  have not played are no longer in it.
- **Songs are not decoded into memory whole**: about 23 MB a minute, held for
  the length of the song. Moodify now keeps one second ahead.
- **Less memory for covers**: full-size covers share a 16 MB budget. Older ones
  shrink to card size and load again when shown large, and a cover no longer
  keeps a second card-size copy. 200 covers take about 45 MB.
- **Plainer wording** in Settings, the DJ's lines and messages, without em
  dashes, in every language.

### Removed
- **Smart playlists row on Home** (On Repeat This Week, Rediscover
  Forgotten Favorites, Liked & Rarely Played): "Your top mixes" covers it.

### Fixed
- **Lyrics** faded away as a song went on: in long lyrics, lines after the
  35th never came up to full strength, down to a tenth of it from the 85th.
- **Lyrics background** was too light to read on white and pastel covers. It
  now stays dark enough on any cover and keeps its colors, in fullscreen too.
- **Lyrics** showed a faint box behind each line, mostly while a song was
  loading or paused. Gone on the lyrics page and in fullscreen.
- **Font size** did nothing. It now changes text across the app, rows and
  cards grow with it, and the window stays on Settings. Fullscreen, lyrics
  and the mini player have some sizes of their own that may not follow.
- **Sleep timer** came back at every start. It turns itself off after it ran.
- **ListenBrainz** showed a wrong token as connected. It is now refused, and
  a failed connection says so.
- **Check now** said nothing about a found update while announcements were
  off.
- **Theme**: the setting and the title bar button could disagree, and
  choosing Dynamic ignored the current song.
- **Keyboard shortcuts**: recording one could run it, and two actions could
  share the same keys. Keys now move to the action you gave them to last.
- **Translate lyrics** in Settings and on the Lyrics page show the same
  state, and the cache size is read again when Settings opens.
- **Player bar icons** were blurry. They are drawn on whole pixels and stay
  sharp on scaled displays.
- **Search box in Minimal**: the open search and its list share one outline
  and color.
- **Search filters** were cut off in a narrow window. They wrap onto a
  second line.

## [Unreleased]

Pushed to `azu` on 2026-12-23, on top of upstream 3.7.1; not released.
Items marked "(upstream x.y.z)" fix a problem that came in with that
upstream release.

### Added
- **Home follows your listening**: tiles of the playlists and artists you
  went to last, then "Jump back in", then "Your top mixes" (a mix per top
  artist and per genre you play, with Discover Weekly, Daily Mix and the
  daylist after them). Photos and related songs come from Deezer, genres
  from Apple; both are kept for a week.
- **Tidier library**: Podcasts and Downloaded are no longer pinned, and only
  show once there is something in them (the Podcasts filter always leads
  to Podcasts).
- **Artist pages for every artist**: top songs, popular releases with a
  filter (albums, singles, EPs, compilations), "Fans also like", fan count
  (Deezer) and a biography (Wikipedia). A release opens by its exact Deezer
  id, so it is never another edition. Artists open even when none of their
  songs were seen in search.
- **DJ Mix in the library**: click it to play up to 50 suggested songs (DJ
  themes, Discover Weekly, Daily Mix, chart hits) in random order; every
  click makes a new mix. It plays on Discord during a Discord play.
- **Arrange the library**: drag entries into any order (the sort switches to
  Custom) and right-click to pin or unpin; both survive a restart.
- **Discord plays the song you clicked by its number**: "Play in Discord" on
  a playlist song plays the playlist from that song on, in order unless
  shuffle is on. Fixed: songs past #200, songs that are also in the playlist
  already playing, repeated songs, and clicks while the bot is joining.
- **Thin window**: dragging the library or Now playing divider no longer
  pushes the panels out of the window.
- **Discord play follows Moodify's controls**: shuffle applies to Play in
  Discord (a playlist starts on a random song) and toggling it mid-play
  reshuffles only what is left; picking a song while the bot plays sends it
  to the bot (a song from the same list jumps there, any other starts that
  list) instead of playing it locally too.
- **Discord play shows everywhere**: the Now playing panel, lyrics (synced
  to the bot's position), progress, fullscreen, mini player, backdrop and
  dynamic theme follow the bot's song; the bot reports its position and
  the track length. Seeking is not possible during a Discord play.
- **Now playing messages** (Settings, Discord voice bot): pick a text
  channel per server; when the bot starts a song it posts "Started playing
  **Song by Artist**" there, linked to the video, in whichever server it
  found you. The invite link now also asks for View Channel, Send Messages
  and Embed Links; a bot invited earlier needs those given to it in the
  server (or invite it again).
- **Discord voice bot**: a private, self-hosted bot (`bot/`, Node 22,
  discord.js + @discordjs/voice) that joins a voice channel in your own
  server and plays the song you pick with "Play in Discord" in the track
  menu. It runs only when started (Settings, `scripts\bot.ps1 start` or
  `npm start`); nothing starts it on its own. Opus audio passes straight
  through from yt-dlp with no re-encoding, the heap is capped at 64 MB,
  and it leaves voice after 5 idle minutes. Its control API listens on
  127.0.0.1, needs a pairing token and refuses browser requests; the
  Discord bot token stays in `bot\.env` and never enters Moodify.
- **Bot setup in Settings**: open the Developer Portal, build the invite
  link (Connect and Speak only), save the token to the bot folder,
  install, start, pair automatically, and pick the allowed servers.
- **Bot image**: `bot-deploy.yml` builds a Docker image to GHCR on a
  `bot-v*` tag or a manual run and deploys nothing; `bot-ci.yml` runs
  the bot tests when `bot/` changes.
- **Download as mp3**: Spotify and YouTube songs can be saved as tagged
  mp3 files (title, artist, cover art) named `Artist - Title.mp3`, one
  at a time from the track menu ("Download as mp3", then "Show
  downloaded mp3") or a whole playlist from its More menu ("Download
  playlist as mp3", "Open download folder"). Files go to
  `Music\Moodify` by default (Settings → Storage → Download folder).
  Separate from the offline Download button, whose files live in the
  playback cache.
- **Official track first for Spotify downloads**: the downloader saves
  the same recording Spotify plays. It first searches YouTube Music's
  songs and accepts a hit only when title, artist and length (within 4 s
  or 3%) match, rejecting covers, remixes, live versions and music
  videos. Only then does it fall back to the match playback already
  found, and last to the general YouTube search.
- **Musixmatch lyrics provider**: joins the parallel provider race after
  YouLyPlus and YouTube subtitles, with signed desktop-API requests,
  cached token/secret, and a cool-down when Musixmatch blocks requests or
  cannot hand out a token.
- **Send crash reports** toggle in Settings, with a paragraph that says
  what a report contains.
- **Translations**: the track menu, the newer Settings rows and the
  radio search title are translatable, with Spanish done. Other languages
  show English for these until translated.
- **Install the Discord bot from Moodify**: the bot ships inside
  Moodify.exe (source only, about 130 KB). Settings > Install bot unpacks
  it to `%LOCALAPPDATA%\Moodify\bot`, downloads a private Node.js 24
  (checked against its published SHA-256) and the bot's libraries, and
  points the bot at Moodify's own yt-dlp and ffmpeg. Update bot replaces
  only the bot's files; Remove bot deletes it, its token and its Node.js.
  Nothing is installed system-wide. Not yet run for real.
- **Skip silence at the start of songs** (Settings > Playback, on by
  default): songs downloaded from YouTube start at the first sound,
  skipping 0.15 to 3 s of near-digital silence; quiet intros, long silent
  intros, your own files, podcasts and radio are never touched.
- **Play in Discord, follow me**: right-click a song or a Your Library
  playlist and choose Play in Discord. Moodify starts the bot, the bot joins
  the voice channel you are in (it knows you as the owner of the Discord
  application, or by the user ID in Settings), follows you when you change
  channels while the song continues, and exits when the play ends, after
  15 s without you in voice, after 1 minute paused, or when Moodify closes.
  While it plays, the player bar's play/pause, previous and next control the
  bot, it shows the bot's song and a Discord icon with Stop, local playback
  pauses, and the PC stays awake. The server list in Settings is now
  optional. Not yet tried with real Discord.
- **Discord bot token**: Settings asks for the bot token first and fills
  in the Application ID from it. The token is stored encrypted (Windows
  DPAPI) in `bot\data\bot-token.protected` instead of plain text in
  `bot\.env`, and is passed to the bot when Moodify starts it; a token
  already in `.env` moves over the first time Settings opens. Bots started
  by hand need `DISCORD_BOT_TOKEN` set.

### Changed
- **The Discord bot needs Developer mode** (Settings, Developer; off by
  default). While it is off there is no bot section in Settings, no "Play in
  Discord" in the song and playlist menus, and nothing contacts or starts the
  bot. Turning it off ends a running Discord play. A bot that is already set
  up keeps its token, pairing and channels and is back when Developer mode is
  turned on. "Show music in Discord" (your status) is not affected.
- **Developer mode is the last setting**: everything it unlocks appears
  below it, and Settings scrolls there when you turn it on.
- **Discord bot 0.3.0**: an installed copy shows "Update bot" in Settings.
  The bot searches "Artist - Song audio", logs timed steps, and a play
  that cannot start logs why before the bot exits. Keep yt-dlp current
  (`python -m pip install -U yt-dlp`): old versions get HTTP 403 from
  YouTube, which makes the bot fall back to FFmpeg or skip songs.
- **On upstream 3.7.1** (2026-12-13): merged with no behavior conflicts.
  The Discord bot now points at the yt-dlp and FFmpeg that 3.7.1's
  MoodifyUpdater keeps in `%LOCALAPPDATA%\Moodify\tools` first, then the
  copies beside `Moodify.exe`, then Moodify's own lookup. The bot's own
  files (`%LOCALAPPDATA%\Moodify\bot`, `node`, `scripts`) sit beside that
  `tools` folder; the updater never deletes them.
- **Reported upstream** (2026-12-13): the security and correctness
  findings still present in 3.7.1 are listed, with their fix commits, in
  https://github.com/Novencry/Moodify-Music-Streaming-plaform/issues/32.
- **Crash reports** (upstream 3.2.1 sent diagnostics on every launch as
  public GitHub issues, with the log tail): reports now go only after a
  crash, can be turned off, redact drive and network paths, and Together
  room codes are no longer logged.
- **Offline downloads** live in their own folder that the 800 MiB cache
  cycle never clears; existing ones are moved there on first start.
- **Radio search** (upstream 3.6.0) uses the API mirrors (`all.`, `de1.`,
  `fi1.`, `de2.`) with failover, because `api.radio-browser.info`
  answers 404 to every API call.
- **Lyrics**: lyrics.ovh is only used when no other source has lyrics.
- **Long downloads**: the fixed 5-minute limit is replaced by a stall
  check (no progress for 2 minutes).
- **Updates**: installing an app update stops running mp3 downloads
  first, so setup can replace the bundled yt-dlp.
- **Player bar messages**: one-off messages ("Link copied", "Downloaded
  N songs", bot and DJ messages) show for a few seconds without the
  loading spinner, then the artist line comes back. Before, they stayed
  until the next song started.
- **Backup**: tokens and keys are not exported, and server addresses,
  endpoints and folders are never taken from a backup file (so a restore
  no longer brings back a custom Lyrica or Together server or the
  download folder).
- **Settings layout**: wide controls and long paragraphs sit under their
  row text at full width instead of squeezing it.
- **Modules**: module network calls are http(s) only.
- **Fewer pop-ups for successes**: Spotify and playlist-file imports,
  backups, diagnostics and the Wrapped summary card report success in the
  player bar instead of a dialog. A Spotify import that may be cut off at
  100 songs shows a short dialog with a Connect Spotify button.
- **Style checks** (build fails on new cases): user-visible text must use
  `tr()`; dialogs may not only report a success; `%n ...(s)` plurals need
  English forms in `translations/moodify_en.ts`; translated sentence
  fragments may not be glued together.

### Removed
- **DJ button on Home**, with the spoken DJ session it started. A session
  left open by an earlier version is not resumed. DJ Mix in the library and
  the "DJ announcements" setting stay.

### Fixed
- **Songs YouTube's search does not find** ("Lil Tjay - Sex Sounds"): when
  a search comes back empty, playback and mp3 downloads try again with one
  title word left out, then with the year, and only accept a video whose
  title has every word of the song's title.
- **Discover Weekly** never got artist radio songs (wrong Deezer address).
- **Home** scrolled by itself when its cards were rebuilt.
- **Rare crash** when the window closed while its backdrop was being drawn.
- **Discord bot played the wrong song**: it picked the first YouTube result
  of about the right length, so "Open Hearts" could play a TV medley that
  opens with "Baptized In Fear". It now searches "Artist - Song audio" and
  prefers results named after the song over videos, live cuts and medleys.
- **Player bar during a Discord play** showed the bot's title with the
  cover of the paused local song; it now shows the bot's track, cover
  included.
- The bot log has timestamps and logs each step (play requested, in voice,
  match and first-audio times, why a play did not start); Moodify logs how
  long starting the bot took and any play failure.
- **Language switch crash** (upstream): changing the language deleted a
  main window that lived on the stack; the window is now heap-owned and
  tray, second launch and notification restores follow the current window.
- **Security** (upstream): `.arch` unpack no longer splices paths into a
  PowerShell command; backup restore rejects `..\` entries and malformed
  zips and keeps the old database until the new one is in place; share
  links, FLAC covers over 16 MiB and podcast/artwork URLs are bounded.
- **Together and Discord** (upstream): the host enforces its
  guest-control and add-track settings; Discord "Ask to join" asks the
  host first.
- **Discord sign-in** (upstream 3.6.0): any `discord-` launch argument is
  treated as a callback, so a crafted link cannot pass extra options to
  Qt; callbacks with the wrong state, scheme or path are ignored instead
  of cancelling a sign-in in progress; error text from Discord is shown
  as plain text and length-capped; the link handler is removed on
  disconnect; saved tokens refresh at startup.
- **Radio stations** (upstream 3.6.0): stream and icon addresses must be
  real http(s) URLs; station ids are checked before the listen click is
  reported.
- **Search suggestions** (upstream 3.6.0): clearing or submitting the
  search cancels the pending request, so the old list cannot pop back up.
- **Press feedback** (upstream 3.7.0): cards, tiles and covers no longer
  stay shrunk when a press is interrupted (widget hidden, window
  deactivated mid-press).
- **Font** (upstream 3.7.0): a bundled Poppins font that fails to load is
  logged instead of silently falling back to Segoe UI.
- **Playback** (upstream): a skipped song no longer keeps downloading;
  artist radio appends instead of restarting the song; a stream that
  fails mid-song resumes at the same spot; a corrupt cached file is
  re-fetched; quitting after the last song counts it as fully played;
  songs added from the artist page get their real duration.
- **Cache**: a cached song is deleted only when the file itself cannot
  be decoded, not on device or network errors.
- **Library** (upstream): podcast, smart-playlist and delete writes check
  their database commit.
- **Backup restore**: a restore that rolls back keeps every staged file,
  so the retry on the next launch is complete.
- **Modules**: re-importing a broken `.arch` keeps the installed module
  of that name.
- **Discord bot**: a missing or broken yt-dlp no longer crashes the bot,
  and a download that never starts gives up after 25 s instead of
  keeping the bot in the channel. Moodify waits up to 90 s for Join and
  Play, and a slow answer no longer shows the bot as Offline. A wrong
  pairing code keeps the previous pairing; unpairing no longer flips the
  status back to Online.
- **Settings**: server, channel and playlist names with "&" show
  correctly.
- **Discord bot setup**: saving bot settings can no longer replace an
  unreadable `bot\.env` with the template (which erased the token), and
  the file is owner-only; a failed pairing keeps its reason on screen; the
  track menu offers Play in Discord whenever paired instead of a stale
  "Bot offline"; start/stop errors are whole translatable sentences.
- **Discord bot**: a second start on a taken port exits with one clear
  line instead of a stack trace; overlapping song starts no longer play
  over each other or leave processes behind; wrong pairing codes are rate
  limited (HTTP 429 for a minute) instead of withdrawing the code; a
  warning is logged when the API listens beyond this PC.
- **Now playing panel**: no empty "Next in queue" row, About and Credits
  cards while nothing plays; Credits no longer claims the artist wrote and
  produced every song, and follows the light theme.
- **Song lists**: the Duration header is no longer cut to "Durati…".
- **Empty pages**: Liked Songs, Downloaded, your playlists and Podcasts
  say what to do instead of showing an empty box.
- **Cards**: releasing the mouse outside a card no longer opens it; cards
  and tiles are reachable with Tab, open with Enter or Space, and have
  screen-reader names.
- **Downloads**: a batch where every song fails no longer recurses once
  per song; "Clear cache" says it keeps your downloads.
- **Together**: a guest who just joined can use controls when the room
  needs no approval.
- **Crash reports**: path redaction no longer stops at the first space.
- **Spanish**: plural forms for the five counted messages.
- **Translations**: about 60 menu items, tooltips, buttons and dialogs
  (playlist menus, library sidebar, imports, lyrics, tray) were never
  translatable; plurals read "1 track(s)" in English (now "1 track",
  "27 tracks"); the podcast episode count, Together participant labels and
  update size note were built from fragments.
- **Playlist file import**: failing to create the playlist now says so
  instead of doing nothing.
- **Downloader**: a cancelled download can no longer restart alongside a
  new one when the same song is queued again; cancelling no longer
  replaces the batch summary with "Downloaded 0 songs".
- **Already-downloaded detection**: without ffmpeg (files saved as
  .webm/.m4a) and for titles with [brackets], saved songs are now
  recognized; with ffmpeg, a .webm left by a failed conversion no longer
  counts as done.
- **File names**: a `%` in a song title or download folder is kept
  literally instead of being expanded by yt-dlp, and Windows-reserved
  names (CON, NUL, ...) get a trailing underscore.
- **Official-track artist check**: compares whole words, so a channel
  named "Ava" no longer counts as "Ava Max".
- **Playlist status count**: "Downloading N songs" counts only Spotify
  and YouTube songs.
- **DJ tests**: the DJ clock no longer looks up the time zone online
  during tests (the source of the hanging `ai` test), and the lookup now
  gives up after 5 s.

# Upstream releases (from `main`)

## [3.7.1] - 2026-12-12

### Added
- **Single-file native updater (`MoodifyUpdater.exe`)**: one standalone
  Win32 EXE (no Qt, no PowerShell, no sidecar scripts) with the
  Moodify+Qt payload compressed inside it. Spotify-style: confirm an
  update in-app → Moodify closes itself → updater swaps the files →
  Moodify reopens automatically. It also does fresh installs and
  uninstalls, installs a companion copy of itself in the install folder
  (`--check-update` notices new releases and hands off to the new
  updater), and creates the same shortcuts/registry entries as the
  NSIS installer. The running app is closed natively (WM_CLOSE, then
  `TerminateProcess` fallback, scoped to the install folder by full
  image path) — the old PowerShell helper-killer is no longer needed
  for updates.
- **Helpers are no longer shipped or replaced**: the updater payload
  excludes loose `ffmpeg.exe`/`yt-dlp.exe`, so updates never collide
  with a locked helper and existing copies (install folder, PATH, or
  the updater-managed `%LOCALAPPDATA%\Moodify\tools\`) are left alone.
  Only when no usable copy exists does the updater download the pinned,
  hash-verified builds from `tools.lock.json` into that tools folder;
  both resolvers (`Player::ffmpegExecutable`, `YtDlp::executable`)
  prefer it, with the legacy install-folder copies kept as fallbacks.
- **Packaging**: `make-setup.ps1 -Updater` stages helper-free (same
  missing-DLL verification as the NSIS path) and runs
  `MoodifyPayloadPacker` to produce `dist\MoodifyUpdater.exe`; the
  release workflow publishes it alongside the legacy
  `Moodify-Setup.exe` (older installs only look for that asset, and it
  stays the fallback). The in-app updater prefers `MoodifyUpdater.exe`
  and falls back to `Moodify-Setup.exe`.
- **Checked**: Release build green (warnings as errors); new
  `bundledtools` suite passes; `tools\updater\test-updater.ps1` passes
  all scenarios end to end (graceful WM_CLOSE close + swap + reopen,
  forced close of a WM_CLOSE-ignoring process, corrupt payload rejected
  before the install is touched, uninstall keeps user files);
  `make-setup.ps1 -Updater` packs the real payload and the packed
  updater installs/starts correctly; default NSIS packaging unchanged.

## [3.7.0] - 2026-12-12

### Changed
- **Android design parity (PC skin)**: the desktop app adopts the
  Android app's visual language at PC sizes — Poppins typography
  (bundled font, used by the stylesheet too), M3-expressive shapes
  (menus 24, dialogs 28, cards/thumbnails 16, stadium list pills),
  and accent-tinted Settings section titles over grouped-card rows.
- **Glass that reads as glass**: the floating player bar is a
  translucent tint over the blurred-artwork backdrop in both modes
  (bright specular top stop, stronger rim, shadow kept while
  playing); panel specular edges are stronger and the backdrop wash
  is lighter so artwork color shows through the frost; the
  mini-player paints the blurred cover under its tint with a
  specular rim; player/lyrics backdrops use Android's
  BLUR_GRADIENT stop ramp (`.55/.48/.42/.38/.35` + black `.05`).
- **Motion**: backdrop crossfade 420 → 1000 ms and page fade 250 ms
  from transparent (Android's values); cards/tiles/covers gained
  Android press-scale feedback (0.96 grid, 0.98 list rows); overlay
  play buttons are surface-colored circles like Android's; the
  fullscreen transport adopts Android's arrangement (slider above
  transport, surface play pill with the 90 ms corner morph,
  translucent skip/toggle tiles) at desktop sizes.
- **Lyrics**: distance fade follows Android's ramp toward ~0.10
  alpha, distant lines get a soft-focus overdraw blur, backdrop
  crossfade 700 ms.

## [3.6.0] - 2026-12-11

### Added
- **Live radio in search (Radio Browser)**: search results gain a
  radio section from radio-browser.info (keyless) — station name
  search returning directly playable stream URLs, with listen clicks
  registered back so station rankings stay honest (API roadmap
  Phase 1, see `docs/API_ROADMAP.md`).
- **Search suggestions while typing**: the global search bar dropdown
  now stays up as you type (Android parity) — matching history first,
  then remote YouTube Music suggestions and recommended
  songs/artists/albums, fetched debounced and generation-guarded so
  a slow response can never overwrite a fresher query's rows. Picking
  a recommended song plays it with the other recommendations as its
  queue; the Country Top 50 chart itself now lives on the home page.
- **Discord sign-in**: Settings → Discord Rich Presence gains a
  Discord account Connect/Disconnect using the same authorization
  URL and `discord-<applicationId>:/authorize/callback` redirect as
  the Android app (Windows protocol-handler callback, PKCE). Tokens
  are DPAPI-stored and auto-refreshed, and the account shows in
  Settings; presence itself still goes over the desktop Discord IPC
  pipe and works without signing in.
- **Lyrics.ovh fallback provider**: plain-text last-resort lyrics
  from lyrics.ovh for tracks every synced provider missed — fallback
  only, never a race winner.
- **Copy universal link**: track menus gain “Copy universal link
  (song.link)”, a link that fans out to the recipient's own streaming
  service (link-out only; the Odesli API is not called).

## [3.5.1] - 2026-12-10

### Fixed
- **Installer shipped without `Qt6Qml.dll`**: `make-setup.ps1` excluded
  the whole Qt Qml chain unconditionally, but `MOODIFY_ARCH_MODULES`
  (on by default since 3.5.0) links `Qt6::Qml` for `QJSEngine`, so the
  installed app failed to launch on machines without a Qt install with
  "The code execution cannot proceed because Qt6Qml.dll was not
  found". Staging now keys off the exe's PE import table (the Qml
  chain is staged iff `Moodify.exe` imports `Qt6Qml.dll`) and fails
  packaging whenever a DLL the app imports is missing from the stage,
  so this class of packaging bug cannot ship silently again.
- **PodcastClient mismatched iterators**: the subscription check in
  `onFeedFinished` took `cbegin()`/`cend()` from two separate
  by-value `podcastSubscriptions()` temporaries — the same UB pattern
  behind the taste-feedback startup crash fixed in 3.4.5, missed by
  that audit. It now binds one snapshot, like the rest of the file.
  (A reported Debug-build startup crash in `HomePage::
  tastePreferences` was this already-fixed 3.4.5 bug in a stale
  pre-fix binary; current builds are unaffected.)

## [3.5.0] - 2026-12-10

### Added
- **Stream-first playback (Android method)**: playback now resolves a
  progressive stream URL (`yt-dlp -g`) and starts playing immediately,
  falling back to the resumable download cache on any failure — and to
  a forced download if a stream dies mid-play. Downloads gained
  `--continue` (interrupted transfers resume from their `.part` file),
  and streamed songs can fill the cache in the background while they
  play (Settings → Playback: "Stream songs first", on by default).
  Expiring stream URLs are never persisted into the playback session.
- **Lyrics parity with Android**: **YouLyPlus** provider (TTML across
  five mirrors, then word-timed LRC — same service as the Android
  `youlyplus` module) and a **YouTube auto-subtitles** provider
  (yt-dlp caption track converted to LRC, rolling-cue deduped) join
  the parallel provider race. The karaoke word fill now sweeps as a
  clipped left-to-right fill inside each word, matching the Android
  accompanist renderer instead of blending per-word alpha.
- **`.arch` JS modules wired on** (Android parity): the build now
  enables `MOODIFY_ARCH_MODULES` by default whenever Qt Qml is
  available (auto-disabled with a warning otherwise), `Backend`
  owns the manager, and Settings → Developer gains a JS-modules
  section (installed list, import `.js`/`.arch`, reload). Android
  `.arch` packages load as-is (ZIP unpack, Android manifest shape,
  SHA-256 verification, manifest settings defaults, `fetch()` shim,
  Promise settling, signature/result adaptation) — with one engine
  limitation: Qt's QJSEngine parser rejects `async` shorthand syntax,
  so modules must use promise chains on PC (shown as a load error
  otherwise, never a crash). Playback consults arch providers before
  the yt-dlp stream attempt.

## [3.4.9] - 2026-12-10

### Added
- **Together listening sessions**: host or join a shared listening room
  by code (PlayerBar Together button) — host-authoritative queue,
  position and play-state sync, guest control and add-track requests
  with approvals, over the same relay protocol as the Android app.
  Discord presence advertises the room while active, so friends can
  join straight from Listen Along clicks.

### Fixed
- **Diagnostics-reported shutdown warnings** (from the 3.4.3–3.4.8
  automated reports): the DSP engine now destroys itself on its own
  audio thread instead of being deleted from the GUI thread
  (`QObject::killTimer: Timers cannot be stopped from another
  thread` on every quit); the SQLite library/stats connections close
  on `aboutToQuit` instead of during `~QCoreApplication` teardown
  (`QSqlDatabase requires a QCoreApplication` on every quit); and a
  second launch now probes for a running instance *before*
  constructing anything, so a forwarding launch no longer builds the
  whole app (database, audio thread, thread pools) just to exit
  (`QWaitCondition: Destroyed while threads are still waiting` plus a
  flooded shared log). Crash reports flagged "crashed last session"
  now also carry the most recent `crash-stack.log` stack, so the
  filed issue shows what actually died.

### Changed
- **Packaging hardening**: CMake now requires `windeployqt` (a build
  without the Qt runtime fails configure loudly instead of silently
  shipping an unrunnable exe/installer); `make-setup.ps1` refreshes
  `PATH` before tool discovery, validates staged binaries are real PE
  executables (an unpulled Git-LFS `yt-dlp.exe` pointer is no longer
  packaged as a ~130-byte stub), errors early when the build dir is
  unconfigured, and locates `vc_redist.x64.exe` in the installed
  MSVC toolchain.

## [3.4.8] - 2026-12-09

### Changed
- **Diagnostics endpoint configured**: the relay worker from 3.4.7 is
  deployed and its URL + shared secret are baked into release builds
  via Actions secrets. Installs of 3.4.8+ now deliver their queued
  anonymous diagnostics reports to GitHub issues (label
  `diagnostics`) on launch; reports filed before deployment flush
  from the local outbox on the first 3.4.8+ launch.

## [3.4.7] - 2026-12-09

### Added
- **Diagnostics via GitHub (relay-ready)**: reports can now be sent
  to a configurable endpoint with a baked shared-secret Bearer header
  (`MOODIFY_DIAGNOSTICS_URL` / `MOODIFY_DIAGNOSTICS_TOKEN`, supplied
  by the release workflow from Actions secrets). Ships with
  `worker/diagnostics.js` — a free-tier Cloudflare Worker shim that
  validates reports and files them as labelled GitHub issues using a
  server-side token. Until the endpoint secrets are configured,
  reports queue locally exactly as before.

## [3.4.6] - 2026-12-09

### Fixed
- **Settings audit fixes**: the sleep timer chosen in Settings is now
  restored at startup (previously the combo showed the saved value
  but the countdown never armed until re-picked; it now arms on the
  next playback start); the always-on diagnostics disclosure row is
  visible without enabling Developer mode (it was accidentally
  developer-only); clearing the Lyrica server URL restores the
  default `http://127.0.0.1:9999` instead of permanently breaking
  Lyrica; and turning DJ announcements off in Settings now stops an
  active DJ session (it didn't emit `settingsChanged`).

## [3.4.5] - 2026-12-09

### Fixed
- **Startup/playback crashes whenever any Hide or Ban-artist taste
  feedback existed** (the app could stop starting entirely after
  hiding/banning a track or artist): `HomePage::tastePreferences()`,
  `PlaylistPage::filteredTracks()`, `SearchPage`'s pool filter, and
  both `PlayerController` preference builders constructed a `QSet`
  from `.begin()`/`.end()` taken on **two separate temporary
  `QStringList`s** — iterators from different containers never compare
  equal, so construction iterated past the first list's end into heap
  garbage (AVs in `QString` copy / `QObject::deleteLater` at varying
  offsets). All five sites now use the new
  `LocalLibrary::tasteFeedbackKeySet()`, which builds the set from one
  named list. Traced with a new permanent crash diagnostic: a vectored
  exception handler that symbolizes the faulting stack into
  `<app-data>/crash-stack.log` (WER/LocalDumps produced no dumps on
  affected machines).

## [3.4.4] - 2026-12-09

### Added
- **API-sourced DJ sets**: sessions now also pull sets from external
  music APIs alongside the local ones. **Related radio** comes from
  the keyless Deezer artist-radio + iTunes genre search
  (`RecommendationClient`) seeded by your top artists/genres, and
  **AI picks** are curated by the Groq model from your taste context
  (favorite artists, on-repeat/liked songs, genres, current chart
  toppers) and validated/resolved against the iTunes Search API —
  hallucinated picks that don't resolve are dropped. Both arrive
  asynchronously via generation-guarded requests and append to the
  live session queue (taste filters and session dedupe apply, as
  with every other set).

## [3.4.3] - 2026-12-09

### Added
- **Date-aware DJ greetings in your IP timezone**: greetings now vary
  by time and date ("Good evening, Ana — happy Friday", "slow Saturday
  morning", Sunday-night resets) using the current time at your
  IP-geolocated timezone (UTC offset fetched from ipapi.co and cached;
  system time is the fallback) instead of the machine's configured
  zone, and address you by your profile first name when one is set.
  The Daylist vibe bucket follows the same clock.

### Changed
- **DJ set sources**: new **Country hits** set from the top of your
  current country's chart and a **Rising hits** set from the chart's
  climbing lower half; **Old favorites** (renamed throwbacks, relaxed
  to 2+ plays untouched 30+ days) join On repeat, New discoveries,
  Liked rewind, and the daypart vibe. Artist deep dives now mine only
  your library/history — sessions no longer deep-dive the same
  demo-catalog artist (e.g. Nova Lane) by default.

## [3.4.2] - 2026-12-09

### Fixed
- **DJ speech was silent in installed builds**: `make-setup.ps1` staged
  the Qt plugin folders but omitted `texttospeech`, so the installer
  shipped `Qt6TextToSpeech.dll` without its SAPI/WinRT engine plugins
  and `QTextToSpeech` found no engines ("No text-to-speech plug-ins
  were found" in the log; DJ lines showed as text only). The staging
  list now includes `texttospeech`, and packaging fails closed if the
  plugins are missing while the TTS runtime is deployed. (3.4.1's
  installer has the same packaging bug; its Groq baking is unaffected.)
- **Proper DJ voice**: when Cloud AI is configured (personal key, or
  the shared key baked into release builds since 3.4.1), DJ lines are
  now spoken by Groq's neural speech API (Orpheus
  `canopylabs/orpheus-v1-english`, voice "autumn", WAV via
  `/openai/v1/audio/speech`) instead of the robotic OS voice, with
  OS voices as automatic fallback on any failure. Also fixed in the
  DJ: volume ducking no longer restores mid-line when intros follow
  quickly, shuffle is paused during sessions (it defeated set-boundary
  intros), and the DJ button state stays truthful on start failures
  and hard resets.

### Added
- **Bisaya (Cebuano) interface language** (`ceb`, all Settings/dialog
  strings translated; remaining strings fall back to English).
- **Live language + font-size switching**: changing the interface
  language or font size in Settings now applies immediately with no
  restart and no playback interruption — the translator swaps live
  and the main window recreates itself around the surviving playback
  session; font sizes rescale across the whole widget tree.
- **Podcasts redesign**: episode list now uses the same compact track
  table as playlist pages (feed cover thumbnails, title/show, episode
  publish date, duration, playing-row highlight), and subscriptions
  show their feed artwork.

### Removed
- **Friend Activity button** (title bar) and **Connect to a device
  button** (player bar, previously a placeholder menu with fake
  devices) and their wiring.

## [3.4.1] - 2026-12-09

### Changed
- **Release builds ship with Groq enabled**: the release workflow bakes
  a shared free-tier Groq API key into the installer (CMake
  `MOODIFY_GROQ_API_KEY`), so DJ set intros and the Discover Weekly
  rerank work out of the box with no key entry. The toggle defaults
  on in baked-key builds until the user turns it off, and a personal
  key from Settings always overrides the shared one. Note the baked
  key is extractable from the binary and its quota is shared across
  installs; rotate the `GROQ_API_KEY` Actions secret if Groq limits
  it. Dev/CI builds remain keyless (BYOK only).

## [3.4.0] - 2026-12-09

### Added
- **Spotify-style DJ session**: pressing DJ on Home starts a session of
  short thematic sets (On repeat, Throwbacks, artist deep dives, New
  discoveries, Liked rewind, time-of-day vibe), each opened by a spoken
  intro grounded in your real stats. Pressing DJ again hard-resets:
  the rest of the set is cut, a skip is logged against its theme, and
  the next set starts immediately (themes skipped three times drop
  out). Optional Groq free-tier lines are prefetched per upcoming set;
  local templates are the instant fallback. The active session is
  persisted across restarts.
- **Adaptive streaming (Automatic quality)**: the bitrate tier now
  follows measured download bandwidth (EMA over yt-dlp's reported
  speeds) instead of always taking the top tier, so weak connections
  step down before they stall and strong ones step back up. The next
  three queued tracks continue to prefetch silently into the cache.
- **Local audio features**: energy, spectral centroid, tempo, and
  zero-crossing rate are extracted on-device with FFmpeg for local
  files and stored per track. Discover Weekly and Daylist now also
  score candidates by audio-profile similarity (the cold-start signal
  for never-played songs), history co-occurrence (tracks played next
  to your anchors), and artist/genre/album/title text tokens — all
  free and local, no paid services.

### Removed
- **Prompt player**: the Home prompt row and top-bar button, the
  prompt-player setting, the `PromptPlaylist` service, and the
  AiClient prompt-plan operation are gone. The DJ session replaces it.

### Fixed
- **DJ narration is audible now**: builds previously shipped with the
  speech code compiled out (the Qt TextToSpeech module wasn't installed
  in CI or requested by presets, so `speakLine()` was a no-op stub and
  DJ lines only appeared as text). CMake now auto-detects the module
  (non-fatal fallback to text-only), presets enable it, CI/setup
  install `qtspeech`, and the speaker queues a line until the engine
  reports Ready instead of dropping it.

## [3.3.0] - 2026-12-09

### Added
- **Cloud AI (Groq free tier, BYOK)**: new `AiClient` talks to Groq's
  OpenAI-compatible HTTPS API (no local-model endpoint) with the user's
  own free API key (Settings → Developer → Cloud AI; key stored via
  SecureTokenStore/DPAPI, model id configurable). The prompt player
  sends the vibe text for a keyword/artist plan merged into the local
  builder, DJ announcements prefetch one batched set of lines per
  queue, and Discover Weekly gets one validated rerank per weekly
  snapshot. All paths fall back to the existing local logic on
  failure/429/timeout.

## [3.2.3] - 2026-12-09

### Fixed
- **Release packaging robustness**: tool downloads retry with backoff
  on transient errors (gyan.dev intermittently returns 503 under
  load), and the release workflow caches the pinned, verified
  yt-dlp/FFmpeg binaries between runs (hashes are still re-verified
  against the pins before packaging).

## [3.2.2] - 2026-12-09

### Fixed
- **Podcasts page layout**: subscriptions and episodes now sit in cards
  on a scrollable column (text was washed out on the backdrop), the
  subscription list sizes to its content, episode lists cap at the
  newest 200 with a playing marker, and row spacing is readable.
- **Removed the player-bar/mini-player video toggle buttons**: nothing
  in the UI switches playback into music-video mode anymore — the
  audio stream (highest available quality per Settings) is always what
  plays. Music-video tracks still show video in the Now Playing /
  fullscreen surfaces via the existing auto-video path.
- **Prompt player actually plays**: personalized queues preferred
  demo-catalog genre matches (which fail to resolve) over your own
  library/history tracks; own tracks now outrank catalog-only ones in
  prompt/mix scoring, and Discover Weekly additionally pulls real
  recommendations from Deezer radio and iTunes search seeded by your
  top artists/genres.
- **First-playback cache race**: the 800 MB cache cycle could delete
  the just-downloaded file before the player opened it on a fresh
  (single-file) cache; the just-played file now survives the cycle.
- **Cover art disappearing**: covers reverted to placeholder gradients
  after cache eviction; widgets now keep the last loaded artwork, and
  artwork decoding runs on a dedicated pool so slow networks/search
  bursts don't starve visible covers.
- **Lyrics backdrop crash**: the lyrics backdrop worker created a
  `QPixmap` off the GUI thread (a known QtCore crash vector matching
  the reported crash offset); backdrop generation is now QImage-only
  on workers, and local crash dumps are enabled for the installed app.
- **Home page reorganized**: Made for You leads, with dedicated
  **Prompt player** and **DJ** toggle buttons in the top bar; the
  share-link/profile-edit prompts now use the themed in-app dialogs
  instead of plain system dialogs.

## [3.2.1] - 2026-12-09

### Fixed
- **EQ on/off button now works**: the DSP mix ignored the equalizer
  power toggle whenever loudnorm kept the pipeline running, so gains
  kept applying while "off". The mix builder now gates EQ and the
  preamp on the toggle (regression-tested).

### Added
- **Always-on diagnostics**: anonymous crash/performance reports so
  bugs can be fixed from real-world logs. There is intentionally no
  on/off setting (Settings carries a permanent disclosure row): app/OS
  versions, device facts, aggregate counts, a scrubbed log tail, and a
  previous-session crash flag — never listening history or personal
  files. Reports queue locally until an endpoint is configured
  (`MOODIFY_DIAGNOSTICS_URL` at build time or
  `MOODIFY_DIAGNOSTICS_ENDPOINT` at run time).

## [3.2.0] - 2026-12-09

### Added
- **Radio & Play Next**: "Start radio" (track, artist, and album/global
  seeds) and a first-class "Play next" queue action in every track menu.
  Radio queues blend your library, history, and stats instantly, then
  extend from a follow-up search.
- **Downloads & offline mode**: per-playlist Download toggle, a
  **Downloaded** library view, cache/download management in Settings,
  and an offline-only mode that only plays local/downloaded tracks.
- **Podcast subscriptions**: follow RSS shows by URL, browse episodes,
  auto-download new episodes, and per-episode resume positions.
- **Release Radar**: a Home feed of new albums from artists you've
  saved/followed, fed by existing release notifications.
- **Made for You**: auto-refreshing Discover Weekly, Daily Mix, and
  Daylist-style mixes, plus rule-based Smart Playlists (e.g. "played
  30s+ last week", "rediscover forgotten favorites").
- **Taste feedback**: Hide, Dislike, and "Don't play this artist" in
  track menus — respected by radio, autoplay, mixes, search, and home.
- **Your Year in Music**: a Wrapped-style recap (minutes, top artists,
  tracks, genres) from Profile, with an exportable summary-card PNG.
- **Backup & restore**: one-click local `.zip` bundle (library,
  playlists, likes, taste rules, settings, history) with checksum
  verification, staged restore applied at next launch.
- **Playlist sharing**: copy a `moodify://playlist/…` link or export a
  portable playlist file; import either from the Create menu.
- **Video toggle & picture-in-picture**: watch music videos from the
  player bar, and keep video playing in the mini-player.
- **Local tag editing**: edit title/artist/album/cover on imported MP3
  and FLAC files from the track menu; changes persist to the library.
- **Accessibility**: UI font scaling, a high-contrast theme,
  screen-reader announcements for track changes, and a customizable
  keyboard-shortcuts editor in Settings.
- **Prompt player & DJ announcements (optional)**: describe a vibe on
  Home to build a queue locally; DJ intro lines per track (spoken when
  built with `MOODIFY_TTS`), both opt-in in Settings.

### Performance
- Startup is faster (Player/media init and the Queue page now build
  lazily after the first frame; env-gated `MOODIFY_PROFILE_TIMING`
  logs the phases), repeat searches reuse cached provider results,
  and lyrics/fullscreen backdrops no longer repaint while paused.

## [3.1.0] - 2026-12-09

### Added
- **Compact layout for narrow windows**: the window now works down to
  640 px wide. Below 1080 px the library folds to its icon rail, the
  right panel swaps in for the page while open, and the title/player
  bars drop secondary buttons; widening the window restores the full
  layout exactly as left.
- **Window snap**: dragging the frameless window by its title bar to a
  screen edge or corner snaps to halves and quarters (and the top
  edge maximizes, clamped to the monitor work area), using Windows'
  own snap with the sizing frame hidden.
- **Import from Spotify**: paste a playlist link from the Create menu
  to import it as a local playlist — via the Web API when connected,
  otherwise via Spotify's public embed page (capped at 100 tracks),
  with artwork resolved afterwards. Invalid links and private or
  deleted playlists get a clear message.
- **Streaming quality applies to cached songs**: downloads are tagged
  with their quality tier; a cached copy below the current setting is
  fetched again at the chosen quality (the old copy still plays if
  that fails).

### Changed
- **The DSP pipeline runs on its own audio thread**: with normalize,
  EQ, pitch or spatial audio on, playback no longer stutters while
  the window is being resized, and a brief output underrun no longer
  restarts the whole pipeline (only a real device error does).
- **Settings**: the normalize toggle is greyed out (with an
  explanation) when ffmpeg is unavailable, since it only runs in the
  ffmpeg pipeline. The crossfade range is now 1–12 s (a saved 0 s
  behaves as the 1 s the slider shows).
- The largest translation units were split up and the app/tests now
  share one `moodify_core` library; CI gained Qt caching, a coverage
  job and a formatting/static-analysis job, and bundled yt-dlp/FFmpeg
  downloads are pinned and SHA-256-verified.

### Fixed
- **Damaged local library database**: a malformed `moodify.db`
  (e.g. its journal split from the main file) is checked on open,
  set aside and rebuilt from readable rows instead of failing every
  playlist read and insert; the user is told once where the damaged
  files were kept. Local playlist tracks now store `added_at`
  (migrated) and show a Date added column.
- **Search Artists row** shows real artists, not YouTube channel
  names; non-breaking spaces in imported artist names are normalised.
- **"Wrong song? Find another match"** forgets the rejected YouTube
  match permanently (cached matches with off lengths are dropped),
  so it is never picked again.

## [3.0.9] - 2026-12-07

### Fixed
- **Notifications are clickable everywhere**: bell-popover rows
  already navigated on click, but Windows toast clicks silently
  did nothing for chart notifications — their ids can contain
  spaces, which split the toast launch argument so
  activation-by-id never matched. Toast launch ids are now
  percent-encoded (and decoded on both the fresh-launch and
  single-instance forwarded paths), so clicking a toast opens
  its item in the running app. Also hardened the popover row
  release handler, which called the base class after its callback
  had already destroyed the popup.
- **Crash while searching**: superseding or cancelling a provider
  search (Spotify/Deezer/Jamendo/yt-dlp) aborted the reply/process
  and scheduled its deletion without disconnecting the finished
  handlers that capture the raw pointer — when the aborted
  operation later finished, those handlers called `deleteLater()`
  (and read the object) after the deferred deletion had already
  destroyed it, faulting inside `QObject::deleteLater()`. All
  search cancellations/supersessions now disconnect first and own
  the deletion exactly once (yt-dlp search also gained a
  settled-once guard across its error/finished pair).
- **Typing froze (and the app could crash) while searching**: the
  whole search path ran on the GUI thread — every provider's JSON
  was parsed inline, results were merged with an O(n²) scan, and
  each provider finish tore down and rebuilt the entire results
  widget tree, pre-scaling artwork and re-running regexes during
  paint. Keystrokes queued behind those rebuilds felt lost.
- **Stale results after clearing the search**: clearing the query
  left in-flight provider searches running; their finishes compared
  the cleared stored query against the cleared current query (""
  == "") and could resurrect the just-deleted results. Clearing now
  cancels every provider search and stops all search timers, and
  every result handler drops finishes that arrive on an empty query.
- **Cover art re-scaled on every repaint** (including every
  hover-animation frame) and artwork smooth-scales ran on the GUI
  thread in the middle of paint passes.
- **Couldn't type while the search-history dropdown was open**: the
  popup window (`Qt::Popup` without `WA_ShowWithoutActivating`)
  grabbed keyboard focus on show, so keystrokes went to the popup
  instead of the search bar (and the bar's FocusOut then hid the
  dropdown, leaving it unfocused entirely). The popup now shows
  without activating (like `QCompleter`'s), the bar reclaims focus
  after show, focus inside the dropdown no longer counts as leaving
  the bar, and any key that still lands on the popup/list is
  forwarded to the search bar.
- **Dark/light theme toggle stuttered**: applying the stylesheet
  itself is ~30 ms, but the repaint burst after it could regenerate
  whole caches mid-frame — the icon, placeholder-cover, avatar and
  font pixmap caches used clear-all eviction, and every icon pixmap
  miss re-parsed its SVG. All four caches now trim gradually, and
  parsed SVG renderers are cached per icon/ink.

### Changed
- **Search bar caret stays visible while the history dropdown is
  open**: the dropdown is now an overlay panel inside the main
  window instead of a separate top-level popup window. A separate
  popup window stole OS activation on show (despite
  `WA_ShowWithoutActivating`), which hid the bar's blinking text
  caret and sent keystrokes to the popup. As a child overlay with
  every widget `NoFocus`, it can never take focus: the caret
  stays visible in the bar and typing lands there directly while
  the dropdown is open (outside clicks close the panel via an
  application-level filter, replacing the popup auto-hide).
- **Search is multi-threaded**: yt-dlp/Spotify/Deezer/Jamendo JSON
  parsing runs on the thread pool (sized to all cores) behind
  per-search generations, so superseded work is dropped instead of
  emitted; the SearchPage merge, "Originals only" dedup and
  artist/album card data are prepared on the pool (hash-set dedup)
  with only widget construction left on the GUI thread, and the
  carousel/secondary sections build one event-loop turn after the
  primary songs content so typing stays responsive between batches.
  Artwork's common 48px/160px scales are pre-generated on the decode
  worker. Each provider gained a `cancelSearch()` and yt-dlp search
  gained a pure, thread-safe `parseSearchJson()` (covered by the new
  `searchparse` test suite, including concurrent-parse tests).
- **Fullscreen keeps the display awake**: while the fullscreen
  player is open, Windows display sleep/idle timeout is inhibited
  (`ES_DISPLAY_REQUIRED`); the inhibition is released when
  fullscreen closes.
- **Cover art is cached persistently, by popularity**: decoded
  covers are now also written to a disk cache
  (`CacheLocation/artwork`, one file per cover+URL, pruned
  oldest-first past 256 MiB), so frequently seen artwork loads
  locally on later launches instead of being refetched every
  start. In memory, eviction now drops the least-accessed cover
  rather than the oldest-inserted one, keeping often-seen art
  resident.
- **Download cache now cycles at 800 MB**: the audio/video download
  cache has an 800 MiB hard cap. Reaching the cap — or playing every
  song currently in the cache — clears the whole cache (the track
  playing right now is locked by the player and simply becomes the
  first entry of the new cycle) and caching starts over from empty,
  instead of the cache growing without bound or trimming single
  files. Prefetching next tracks does not count as playing them.
- **Interlude waiting animation in lyrics**: during instrumental
  gaps in synced lyrics (intros, breaks between lines once the
  vocals end, and outros of at least 3 s) the four-block wave loader
  from Uiverse (`WaveLoaderWidget`, by JkHuger) now plays in place
  in the lyric flow and scrolls to center — in both the Lyrics page
  and the Fullscreen player's embedded lyrics. Songs without lyrics
  still show the plain "Lyrics not available" placeholder, and
  ordinary short pauses between lines show no loader.

## [3.0.8] - 2026-12-07

### Fixed
- **Crash + stutter while searching**: superseding a yt-dlp search
  destroyed its `QProcess` while still running (`kill()` +
  `deleteLater()`), warning "Destroyed while process is still
  running" and tearing down process handles under the watcher — an
  access-violation crash under rapid typing, plus orphaned yt-dlp
  processes eating CPU. Processes are now retired on their
  `finished` signal (search supersede and `stopAllProcesses()`).
- **Periodic hitches during playback/lyrics**: the lyrics cache
  (up to 256 texts), metadata cache (up to 1000 entries) and the
  playback-session save (every ~2 s while playing) all serialized
  and wrote JSON synchronously on the GUI thread. They now snapshot
  and write on the thread pool.
- **Search-result stutter**: artwork scaled-cache cleared fully at
  800 entries (every visible card recomputed its scaled pixmap in
  the same paint pass); it now trims gradually. Results rebuild
  debounce widened 50 ms → 120 ms to coalesce provider finishes.

## [3.0.7] - 2026-12-07

### Fixed
- **Update dialog off-center / clipped at screen edge**: the
  "Ready to install" card used the same parent-rect centering bug
  as ModalDialog (local widget coordinates passed to `move()`), so
  it landed at the screen's top-left, half off-screen. It now
  centers on the parent window's screen geometry and clamps inside
  the visible screen area.

## [3.0.6] - 2026-12-07

### Fixed
- **ModalDialogs off-center**: dialogs (credential prompts, reset
  confirmations, cache clear, restart prompt) centered using the
  parent widget's local rect as if it were screen coordinates, so
  they landed offset toward the top-left whenever the parent sat
  inside the main window. They now center on the parent window's
  screen geometry, in the same frosted-glass style as the rest of
  the app.

## [3.0.5] - 2026-12-07

### Changed
- **Language-change restart prompt matches the theme**: changing the
  interface language now shows the same frosted confirm dialog as
  the credential resets and the update flow (ghost Cancel + accent
  primary), with a working **Restart now** action that relaunches
  Moodify in the new language (playback session is saved first via
  the normal quit path) instead of a plain "restart manually" note.

## [3.0.4] - 2026-12-07

### Changed
- **Credential prompts match the theme**: pasting the Spotify Client
  ID or Google Client ID/secret in Settings now uses the frosted
  `ModalDialog` (fade-in, glass card) instead of the plain system
  `QInputDialog`; the Google secret prompt is masked (password
  echo). The Reset buttons for both credential pairs (added in
  3.0.3) sit in the same rows.

## [3.0.3] - 2026-12-07

### Added
- **Reset buttons for Spotify/YouTube credentials** (Settings →
  Account): clears the stored Client ID/secret and tokens (with a
  confirmation dialog) — the manual recovery path for a wrong or
  rotated credential pair, complementing the automatic
  invalid-format clearing in 3.0.1/3.0.2. Disabled when nothing is
  stored. (An `SPOTIFY_CLIENT_ID` / `YOUTUBE_CLIENT_ID*` environment
  variable, when set, still applies at next launch.)

## [3.0.2] - 2026-12-07

### Fixed
- **YouTube "401 invalid_client / OAuth client not found" loop**:
  same trap as the Spotify ID — a wrong Client ID (or ID/secret
  fields swapped) saved earlier could never authorize and never be
  cleared. YouTube credentials are now format-validated before the
  browser opens (ID must end `.apps.googleusercontent.com`; a
  `GOCSPX-…` value in the ID field or an ID-shaped secret means the
  pair was swapped); an invalid stored pair is cleared with a
  plain-language explanation so the next Connect re-prompts.

## [3.0.1] - 2026-12-07

### Fixed
- **Spotify "client_id: Invalid" loop**: a non-Spotify value saved as
  the Spotify Client ID (e.g. a Google OAuth secret pasted by
  mistake) could never authorize and could never be cleared —
  Connect only prompted when the stored ID was empty, so every
  attempt reopened Spotify's bare error page. Client IDs are now
  format-validated (32 hex chars) before the browser opens; an
  invalid stored ID is cleared with a plain-language explanation so
  the next Connect re-prompts.

## [3.0.0] - 2026-12-07

Major feature release: internationalization, parallel lyrics
racing, local-file library support, a floating mini-player,
playback-session restore, and ListenBrainz scrobbling.

### Added
- **Playback session restore**: closing Moodify now saves the queue,
  current track and exact position (`playback-session.json`,
  debounced during playback and flushed on quit); reopening restores
  them paused at the same spot — pressing play resumes there.
  Stale local-cache paths are dropped at restore so tracks re-resolve
  through yt-dlp instead of wedging. The floating mini-player is now
  parentless, so minimize-to-tray no longer hides it with the main
  window.
- **UI languages (Settings → Display → Language)**: full Filipino and
  Spanish translations for Settings and dialogs, with Indonesian,
  Japanese and Korean shells (source-text fallback) — all numbers/
  dates now follow the system locale. New `translations/*.ts` +
  `qt_add_translations`; Qt's own translations ship again.
- **Lyrics translation & romanization**: Lyrica's translate/romanize
  modes are finally wired (Settings → Developer → Lyrics, plus a
  Translate pill on the lyrics page header). The Lyrica cache key now
  includes the language mode so toggling can't replay the originals.
- **Deezer search**: keyless `/search/track` results appear in Search
  (merged into Songs, plus their own carousel) — a fallback catalog
  when Spotify isn't connected. Tracks resolve through yt-dlp like
  Spotify ones (no 30 s previews).
- **Local music import**: Settings → Playback → "Import folder…"
  recursively scans a folder into the "Local Files" playlist
  ("Artist - Title" filenames become artist/title).
- **Playlist import/export**: sidebar create menu gains "Import
  playlist (.m3u)"; local playlist context menu gains "Export as
  .m3u" (with #EXTINF artist/title/duration metadata).
- **Mini-player**: floating always-on-top pill (PlayerBar pip button)
  with cover, transport and restore-to-main-window, draggable,
  fade/slide entrance in the same motion language.
- **Sleep timer** (Settings → Playback, 15–90 min), **download cache
  manager** (size + clear, Settings → Playback), and **diagnostics
  export** (Developer section: version + log tail to a text file).
- **ListenBrainz scrobbling** (Developer section; token stored via
  DPAPI like other secrets). Qualified plays (>= 30 s or completed)
  submit from PlayerController at every finalize point.
- **Spotify write mirror**: scopes now include `user-library-modify`
  + playlist-modify; the heart button mirrors to Spotify Liked Songs
  for Spotify-sourced tracks (existing users grant on next Connect).
- **Persistent lyrics/metadata caches** on disk (`lyrics-cache.json`,
  `metadata-cache.json`) — provider work survives restarts, with
  one-entry-at-a-time eviction instead of clear-all.
- **Parallel lyrics race**: all enabled lyrics providers now run
  concurrently instead of a sequential waterfall — the first synced
  hit wins immediately and cancels the rest, plain hits are held as
  fallback until every provider settles (same precise-matching gates
  as before; covered by new fake-network tests in `tst_lyrics`).
- `.arch` JS lyrics modules are now actually instantiated in Backend
  when built with `MOODIFY_ARCH_MODULES=ON` (previously never wired).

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

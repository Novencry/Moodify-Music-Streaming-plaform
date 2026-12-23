# Testing and status: review fixes and Discord voice bot

Last updated: 2026-12-13.

This covers:

- **Upstream merges and fixes on `azu`**: upstream 3.5.1 to 3.7.1 are
  merged, and the problems found in each are fixed.
- **Discord voice bot**: install from Moodify, play in your voice channel,
  follow you, Moodify as the remote.
- **Silence at the start of songs.**

`azu` is pushed (2026-12-13). Everything here has passed automated tests
only; the sections below are the checks by hand.

---

## 1. Open a test copy of Moodify

Open **Moodify Dev** from the Start menu. It runs the latest build
(`build\Moodify.exe`) on the test profile, so your real library and
settings are not touched. Your normal Moodify can stay open.

The same thing from a terminal:

```powershell
$env:MOODIFY_PROFILE = 'test'; & 'C:\Azu\Codebase\Website\Moodify\build\Moodify.exe'
```

The test profile's data lives in `%APPDATA%\MusicPlayer\MusicPlayer-test`.
Delete that folder when you are done if you want it gone.

---

## 2. Review fixes: what to check

| Fix | How to test | Pass |
|---|---|---|
| Language switch no longer crashes | Settings, search `language`, pick Español, then English again | The window rebuilds in the new language each time; the app stays open |
| Restore after a language switch | After switching, start Moodify again (same command) | The running window comes to the front; no second window |
| Crash reports opt-out | Settings, search `crash` | A "Send crash reports" toggle, and an accurate "Crash report contents" paragraph |
| Downloads kept | Download a song, then play many others past 800 MiB of cache | The download still plays with Offline mode on |
| Discord "Ask to join" | While hosting a Together room, have a friend click Ask to join | Moodify asks you to Accept or Decline; no answer within 25 s means decline |
| Together guest control | Host a room with "guests can control" off; a guest presses pause | Your playback does not pause |
| Artist-page duration | Add a song from an artist page to a local playlist, play it once | The playlist shows its real length, not 0:00 |
| Radio search (3.6.0) | Search for `lofi`, scroll to the radio section | Live stations appear; tapping one plays it |
| Discord sign-in (3.6.0) | Settings, Discord account, Connect | The browser opens Discord; after approving, Settings shows "Connected as ..." |
| Search suggestions (3.6.0) | Type in the search bar, then clear it | Suggestions appear while typing and do not pop back after clearing |
| Redesign (3.7.0) | Click and hold a card, then alt-tab away | The card returns to full size |
| Spanish | Settings, Language, Español | Settings rows and the track menu are in Spanish, including the Discord bot section |

Checked in the running app already: language switch (both ways), the
second-launch restore, and the Settings layout below. The rest is covered
by automated tests or code review only.

---

## 3. Settings layout fix

1. Settings, turn on **Developer mode** (the Discord bot is hidden without
   it, also in the song and playlist menus), then search `discord`.
   - **Pass:** under "Discord voice bot", the **Bot folder** and **Set up
     the bot** rows read across the full width, with their fields and
     buttons underneath.
   - **Pass:** Bot folder already shows a path ending in
     `Moodify\bot`.
2. Search `crash`.
   - **Pass:** "Crash report contents" is a normal paragraph.
3. Clear the search and scroll through all of Settings.
   - **Pass:** every other row still has its control on the right.

To capture a filtered Settings screen without clicking (for checks like
this one):

```powershell
$env:MOODIFY_PROFILE = 'test'; $env:SPOTIFYCLONE_START = 'settings:discord'; $env:SPOTIFYCLONE_SCREENSHOT = "$env:TEMP\settings.png"; & 'C:\Azu\Codebase\Website\Moodify\build\Moodify.exe'
```

---

## 4. Discord voice bot, start to finish (about 15 minutes)

How it works now: right-click a song or a Your Library playlist, **Play in
Discord**. Moodify starts the bot, the bot joins the voice channel **you**
are in, follows you between channels, takes pause/skip/previous from
Moodify's player bar, and exits when the play is over or Moodify closes.
Design: [DISCORD_BOT_INSTALL_PLAN.md](DISCORD_BOT_INSTALL_PLAN.md).

**You need:** a Discord server where you can add bots. Node.js is not
needed: **Install bot** downloads a private copy.

**Your build vs. an installed copy.** Your build runs from the repo, so it
uses the repo's `bot` folder (a checkout next to the exe wins). To test the
install-from-Moodify path, do step 1, then set **Bot folder** to
`%LOCALAPPDATA%\Moodify\bot` and save the token again (step 3).

1. **Install the bot.** Settings, Discord voice bot, **Install bot**.
   - **Pass:** the row shows "Getting Node.js... N%", "Installing the bot's
     libraries...", then "Installed (version 0.1.0)".
   - **Pass:** `%LOCALAPPDATA%\Moodify` has `bot`, `scripts` and `node`;
     nothing was installed system-wide (no new entry in Apps).
2. **Create the bot in Discord.** Click **1. Open Developer Portal**.
   - New Application, any name. Bot tab: turn **Public Bot** off,
     **Reset Token**, copy the token (shown once).
3. **Save the token.** Paste it, click **2. Save bot token**.
   - **Pass:** the Application ID fills in by itself; the status says the
     token is saved, encrypted.
   - **Pass:** `bot\.env` has no `DISCORD_BOT_TOKEN` line, and
     `bot\data\bot-token.protected` exists and is not readable text.
   - Your existing token (repo `bot\.env`) moves over the first time you
     open this Settings page.
4. **Invite it.** Click **3. Invite to a server**: Discord asks only for
   **Connect** and **Speak**. Pick your server. No server list to tick.
5. **Play a song.** Join a voice channel yourself. Right-click a song,
   **Play in Discord**.
   - **Pass:** player bar says "Starting the Discord bot...", then
     "Joining your voice channel..."; the bot joins your channel and you
     hear the song in Discord; local playback is paused.
   - **Pass:** a Discord icon appears next to the queue button; hovering
     shows the channel; the bar shows the bot's song.
   - **Pass:** play/pause, previous and next in the player bar control the
     bot.
6. **Play a playlist.** Right-click a playlist in Your Library, **Play in
   Discord**. **Pass:** it plays in Moodify's order; Next skips.
7. **Follow you.** While a song plays, move to another voice channel (also
   in another server the bot is in). **Pass:** the bot follows and the song
   continues from where it was.
8. **It ends by itself.** **Pass:** after the last song the bot leaves and
   `node.exe` exits; the Discord icon disappears and the bar says "Discord
   play ended".

### Edge cases

| Test | How | Pass |
|---|---|---|
| Not in voice | Leave voice, then Play in Discord | "Join a voice channel in a server the bot is in."; no `node.exe` left running |
| You leave voice mid-song | Disconnect yourself | Bot pauses; rejoin within 15 s and it resumes in your channel; after 15 s it leaves and exits |
| Long pause | Pause from the player bar for over 1 minute | Bot leaves and exits |
| Moodify closes | Close Moodify while the bot plays | Bot leaves within a few seconds; no `node.exe` left |
| Moodify crashes | End `Moodify.exe` in Task Manager while it plays | Same as above (the bot watches Moodify's process) |
| Stop | Discord icon, **Stop playing in Discord** | Bot leaves and exits |
| Someone else's ID | Settings, **Who the bot follows**, paste a friend's user ID | The bot joins their channel instead |
| Port in use | Start the bot twice (`scripts\bot.ps1 start` in two windows) | The second says the port is in use, no stack trace |
| Manual start | `scripts\bot.ps1 start` without Moodify | Refuses: DISCORD_BOT_TOKEN is not set (Moodify passes it) |
| Update | After a Moodify release with a newer bot | **Update bot** appears; updating keeps the token and settings |
| Remove | **Remove bot**, confirm | `%LOCALAPPDATA%\Moodify\bot`, `scripts`, `node` are gone |
| Resource use | While playing, check Task Manager | Low CPU on `node.exe`; one `yt-dlp.exe`, ffmpeg only for songs without Opus |

### Silence at the start of songs

| Test | How | Pass |
|---|---|---|
| Gap removed | Play a YouTube or Spotify song twice (the second play is from the cache), press Next between songs | The next song starts without the short gap |
| Quiet intros kept | A song with a quiet, audible intro | The intro still plays from the start |
| Own files untouched | Play one of your own music files | Starts at 0:00 as before |
| Setting | Settings, Playback, **Skip silence at the start of songs** off | Songs start at 0:00 again |

The first play of a song streams and is not trimmed; trimming applies once
the song is in the cache or downloaded.

### Cleaning up

- Close the test Moodify (the bot exits with it). **Remove bot** deletes the
  installed copy, its token and its Node.js.
- To remove the test bot completely, delete the application in the
  Developer Portal. That also invalidates the token.

---

## 5. Status

### Done and checked

- Upstream 3.5.1, 3.6.0 and 3.7.0 merged into `azu`; all earlier fork
  work (Spotify downloader, Musixmatch, compact layout, window snap,
  3.0.9-era fixes) still in place after each merge.
- Fixes for the review findings in each release: language-switch crash,
  `.arch` injection, backup-restore path bug, diagnostics privacy,
  Together guest checks, Discord "Ask to join", Discord sign-in link and
  callback handling, radio URL checks, suggestion popups, lyrics.ovh
  order, 3.7.0 press-scale reset and font warning.
- Radio search, broken in upstream 3.6.0 (its host answers 404), now
  loads live stations in the running app.
- The intermittent `ai` test hang is fixed; 35 test suites pass in
  parallel and none use the network.
- In the running app: language switch both ways, second-launch restore,
  the bot setup screen, the Settings layout, live radio search.
- Bot: 38 bot tests pass, `npm audit` clean, the token stays in
  `bot\.env` (git-ignored), the API listens on 127.0.0.1 only.
- Translations: every Settings, track-menu and search string is in all
  six catalogs; Spanish is fully translated.

### Not verified yet (needs you or a missing tool)

- **Real Discord**: the whole of section 4 (install from Moodify, the
  Node.js download, play for you, follow you, the end rules, the player-bar
  remote), Discord sign-in for Rich Presence, and the "Ask to join" prompt
  (needs a second account).
- **Silence trim on real songs**: rules are unit-tested; no song has been
  played to hear it.
- **Docker image build**: Docker is not installed on this PC.
- **The two bot workflows on GitHub**: valid YAML only; they run for real
  on the first push that touches `bot/` and the first `bot-v*` tag.
- **Media playback paths**: stream failure resume, corrupt cache re-fetch,
  skip not downloading the old song, offline downloads moving into their
  own folder. By rule, tests never play media.
- **3.7.0 player bar**: its shadow now renders while playing; CPU cost
  while playing is not measured.
- **Together guest checks against the relay**: its protocol lives in the
  Android repo.

### Left to do

| Item | Why | Who |
|---|---|---|
| Run section 4 with your bot | The only way to prove real playback | You, about 20 min |
| Follow the upstream report | [Issue #32](https://github.com/Novencry/Moodify-Music-Streaming-plaform/issues/32): findings still in 3.7.1, with fix commits on `azu` | Upstream |
| Shared Groq key | Release builds contain it in plain text; needs a proxy or bring-your-own-key | Your decision (not tested) |
| Later bot ideas | S11 to S14 in DISCORD_BOT_INSTALL_PLAN.md | Later |
| Progress bar keyboard and wheel seek | Not implemented yet | Small |

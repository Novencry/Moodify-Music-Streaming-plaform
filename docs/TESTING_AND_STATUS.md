# Testing and status: review fixes and Discord voice bot

Last updated: 2026-12-12.

This covers two pieces of work:

- **Upstream merges and fixes on `azu`**: upstream 3.5.1, 3.6.0 and 3.7.0
  are merged, and the problems found in each are fixed.
- **Discord voice bot** on branch `claude/magical-boyd-6d51e0`, rebased on
  top of `azu`. It is not merged into `azu` yet.

Nothing is pushed.

---

## 1. Open a test copy of Moodify

Run the bot branch's build with its own profile, so your real library and
settings are not touched. Your normal Moodify can stay open.

```powershell
$env:MOODIFY_PROFILE = 'test'; & 'C:\Azu\Codebase\Website\Moodify\.claude\worktrees\magical-boyd-6d51e0\build\Moodify.exe'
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

1. Settings, search `discord`.
   - **Pass:** under "Discord voice bot", the **Bot folder** and **Set up
     the bot** rows read across the full width, with their fields and
     buttons underneath.
   - **Pass:** Bot folder already shows a path ending in
     `magical-boyd-6d51e0\bot`.
2. Search `crash`.
   - **Pass:** "Crash report contents" is a normal paragraph.
3. Clear the search and scroll through all of Settings.
   - **Pass:** every other row still has its control on the right.

To capture a filtered Settings screen without clicking (for checks like
this one):

```powershell
$env:MOODIFY_PROFILE = 'test'; $env:SPOTIFYCLONE_START = 'settings:discord'; $env:SPOTIFYCLONE_SCREENSHOT = "$env:TEMP\settings.png"; & 'C:\Azu\Codebase\Website\Moodify\.claude\worktrees\magical-boyd-6d51e0\build\Moodify.exe'
```

---

## 4. Discord voice bot, start to finish (about 15 minutes)

**You need:** Node.js 22 or newer (`node -v`), and a Discord server where
you can add bots.

1. **Create the bot.** In Settings, Discord voice bot, click **1. Open
   Developer Portal**.
   - New Application, any name.
   - General Information: copy the **Application ID** into Moodify's
     Application ID field.
   - Bot tab: **Reset Token**, copy the token (Discord shows it once).
2. **Invite it.** Click **2. Invite to a server**. The browser opens
   Discord's invite page asking only for **Connect** and **Speak**. Pick
   your server.
3. **Save the token.** Paste it into the Bot token field, click **3. Save
   token to bot folder**.
   - **Pass:** the field clears and `bot\.env` exists with the token.
   - **Pass:** `git status` in the worktree does not list `bot\.env`.
4. **Install and start.** Click **Install bot**, wait, then **Start bot**.
   - **Pass:** the bot shows as online and Moodify pairs by itself (both
     run on this PC). "Pair with the bot" shows paired.
5. **Allow a server.** Under **Servers**, tick your server.
6. **Play.** Join a voice channel yourself. In Moodify, right-click a
   song, **Play in Discord**, pick the server and channel.
   - **Pass:** the bot joins and you hear the song in Discord.
   - **Pass:** Pause, Resume, Skip and **Leave voice channel** work.

### Edge cases

| Test | How | Pass |
|---|---|---|
| Offline | **Stop bot**, then right-click a song | "Play in Discord: Bot offline", greyed out |
| Server not allowed | Untick your server, try Play in Discord | "No voice channels in allowed servers" |
| Idle leave | Leave the bot in voice with nothing playing | It leaves after about 5 minutes; the program keeps running |
| Kicked | Disconnect the bot from voice in Discord | It stops claiming to play |
| No token | Rename `bot\.env`, run `scripts\bot.ps1 start` | Refuses to start with a clear message |
| Never on its own | Reboot, or close Moodify | The bot does not start until you start it |
| Resource use | While playing, check Task Manager | Low CPU on `node.exe`; one `yt-dlp.exe` and no ffmpeg for most songs |
| Deploy | Push a tag `bot-v0.0.1` | GitHub Actions builds an image to GHCR; nothing runs it |

### Cleaning up

- **Stop bot** (or `scripts\bot.ps1 stop` in the worktree), close the test
  Moodify.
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

- **Real Discord**: bot voice playback and its CPU while playing, kick
  and move detection, the "Bot offline" menu state, Discord sign-in, and
  the "Ask to join" prompt (needs a second account).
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
| Run section 4 with your bot | The only way to prove real playback | You, about 15 min |
| Merge this branch into `azu` | After section 4 passes | Small |
| Push `azu` | Nothing from 2026-12-11 onward is pushed | Your call |
| Report the security findings upstream | Upstream 3.7.0 still has the language crash, `.arch` injection, zip-slip, public diagnostics and the broken radio host | Your call |
| Shared Groq key | Release builds contain it in plain text; needs a proxy or bring-your-own-key | Your decision |
| Leading silence on YouTube audio | Trim 0.4 to 0.9 s at the start of songs or not | Your decision |
| Other languages | Filipino, Cebuano, Indonesian, Japanese, Korean fall back to English for these strings | Needs a translator |
| Progress bar keyboard and wheel seek | Not implemented yet | Small |

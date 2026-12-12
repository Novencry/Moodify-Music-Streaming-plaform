# Testing and status: review fixes and Discord voice bot

Last updated: 2026-12-12.

This covers two pieces of work:

- **Review fixes** on upstream 3.5.1: commits `f972dbb` (merge) and
  `1ae7afc` (fixes), both on `azu`.
- **Discord voice bot**: commits `4e79714` (design), `1af4a93` (bot and
  Moodify setup) and `06cc375` (Settings layout fix), on branch
  `claude/magical-boyd-6d51e0`. It is not merged into `azu` yet.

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

- Upstream 3.5.1 merged into `azu`; only `CHANGELOG.md` conflicted (both
  sides kept).
- Review fixes: build green, 33/33 tests on `azu`; earlier `azu` work
  (Spotify downloader, Musixmatch, compact layout, 3.0.9-era fixes)
  intact.
- Bot branch: build green, 34/34 Moodify tests, 38/38 bot tests,
  `npm audit` clean.
- In the running app: language switch both ways, second-launch restore,
  the bot setup screen, and the Settings layout fix.
- The bot token is written only to `bot\.env` (git-ignored); the bot's API
  listens on 127.0.0.1 by default and refuses browser requests.

### Done since the first version of this doc

- The whole track menu is translatable (it had no `tr()` at all, upstream
  items included), with Spanish translations; read back from the compiled
  catalog.
- `bot-ci.yml` runs the bot's tests and audit when `bot/` changes.
- `bot-deploy.yml` no longer uses `actions/checkout`, which cannot fetch
  this SHA-256 repository; it would have failed on its first run.

### Not verified yet (needs you or a missing tool)

- **Real Discord**: joining voice, playback, CPU while playing, kick and
  move detection, the "Bot offline" menu state. All need your bot token,
  which only you should enter.
- **Docker image build**: Docker is not installed on this PC.
- **The two bot workflows on GitHub**: checked as valid YAML only; they run
  for real on the first push that touches `bot/` and the first `bot-v*`
  tag.
- **Media playback paths**: stream failure resume, corrupt cache re-fetch,
  skip not downloading the old song. By rule, tests never play media.
- **Downloads move**: existing downloads moving into the offline folder on
  first start, on your real library.
- **Together guest checks against the relay**: the relay protocol lives in
  the Android repo, so whether it sends the guest's id is unconfirmed.
- **Discord "Ask to join" prompt**: needs a second Discord account.

### Left to do

| Item | Why | Size |
|---|---|---|
| Run section 4 with your bot | The only way to prove real playback | You, about 15 min |
| Merge `claude/magical-boyd-6d51e0` into `azu` | After section 4 passes | Small |
| Push `azu` | Your call; nothing is pushed yet | Small |
| Translate the bot's Settings section | Its strings use `tr()` but are not in the catalogs yet, so it shows English even in Spanish | Small |
| Filipino, Cebuano, Indonesian, Japanese, Korean for the track menu | The menu is now translatable; those catalogs have its entries but no translations yet, so they fall back to English | Needs a translator |
| Decide on the shared Groq key | Release builds still contain it in plain text; fixing it needs a proxy server or BYOK only | Your decision |
| Leading silence on YouTube audio | Open decision from earlier: trim 0.4 to 0.9 s at the start of songs or not | Your decision |
| Upstream `ai` test hangs in parallel runs | Upstream problem; passes when run alone | Report upstream |
| Report the security findings upstream | The fixes here are only on `azu`; upstream 3.5.1 still has the language crash, `.arch` injection, zip-slip and diagnostics issues | Your call |
| Housekeeping in `build\` | `Moodify.running-old.exe`, `Moodify.running-locked.exe` and `MusicPlayer.exe` are leftovers | Delete when no Moodify runs from them |

# Discord bot: install-on-demand plan

Status: **planned, mostly not built, nothing tested with real Discord.**
Written 2026-12-13. Built so far: S2, S6, phases A and B of the lifecycle,
and phase C (install on demand); none of it run against real Discord.
Companion to [DISCORD_BOT.md](DISCORD_BOT.md), which describes the bot
itself.

## Problem

The bot only works from a repo checkout. Someone who downloads
`Moodify-Setup.exe` gets the Settings section but no bot: Moodify looks for
a `bot` folder next to `Moodify.exe` (or one or two levels up), the
installer ships none, and setup stops at "Choose the bot folder first".
Even with the folder, they would need Node.js 22+, `npm ci`, and an
up-to-date yt-dlp on PATH.

## Goal

From a plain install, a user goes from "I want Moodify in my Discord
voice channel" to music playing with no terminal, no manual downloads and
nothing installed system-wide. Nothing bot-related exists on the PC until
they ask for it.

## Decisions

| # | Decision | Why |
|---|---|---|
| D1 | The bot ships **embedded in `Moodify.exe`** as a Qt resource, dormant until **Install bot** is pressed. | Nothing extra in the install folder; the bot version always matches the app it talks to; no release pipeline or download trust to build. |
| D2 | The bundle holds **only** `bot/src/`, `package.json`, `package-lock.json` and `scripts/bot.ps1`. No `.env.example`, tests, Dockerfile, `.dockerignore`, workflows or docs. | Smallest bundle. Moodify writes `.env` from scratch with the keys it needs. The repo keeps the rest for manual and Docker use. |
| D3 | Install target: **`%LOCALAPPDATA%\Moodify\bot`**, never the install folder. | Upgrades and the uninstaller cannot touch the user's token or pairing data. |
| D4 | Moodify downloads a **private Node.js** (official Windows zip, x64 or ARM64) into `%LOCALAPPDATA%\Moodify\node`, verified against a **SHA-256 pinned in Moodify**. Used only by the bot, even if Node is already installed. | No admin, no system change, same version on every PC. Not winget or the MSI: those need UAC and change Node for other programs. |
| D5 | Libraries come from `npm ci` using the private Node, pinned by `package-lock.json` integrity hashes. | Only the official registry; npm refuses anything that does not match. |
| D6 | The bot uses Moodify's **bundled `yt-dlp.exe` and `ffmpeg.exe`** (`YTDLP_PATH` and `FFMPEG_PATH` in `.env`). | Moodify already keeps its yt-dlp updated; a stale PATH copy is the top cause of "nothing plays". |
| D7 | Settings row buttons: **Install bot**, **Update bot** (shown when the embedded version is newer), **Remove bot** (stops it, deletes `%LOCALAPPDATA%\Moodify\bot` and the private Node after a confirmation). Uninstalling Moodify leaves the bot folder. | Reinstalls keep the setup; Remove bot is the deliberate wipe. |
| D8 | A repo checkout `bot/` next to the exe (dev builds) still wins over the installed copy. | The dev workflow keeps working. |

## Install flow (what the user sees)

One **Set up Discord bot** panel, steps run in this order:

1. **Install bot** pressed. Progress shows in the row: "Getting Node.js
   (30 MB)", "Installing libraries", "Ready".
2. While that downloads, the panel already shows step 2 (see S1): open the
   Developer Portal, create an application, turn **Public Bot** off, copy
   the bot token.
3. **Paste token.** Moodify derives the application ID from the token
   (S2), stores the token encrypted (S6), and shows the invite link.
4. **Invite** opens Discord in the browser with Connect and Speak, plus
   View Channel, Send Messages and Embed Links for now-playing messages.
   Pick your server; that is all. No server list to fill in.
5. Done: "Join a voice channel, then right-click a song or a playlist and
   choose Play in Discord." The bot starts, pairs (already automatic on
   the same PC), finds you as the app's owner, joins you, plays, follows
   you between channels, and exits when it is over or Moodify closes.

## Owner decisions (2026-12-13)

| Item | Decision |
|---|---|
| S1 | Yes. |
| S2 | Yes. **Built.** |
| S3 | **Replaced:** no allowed-server list. You invite the bot, and it finds you by your Discord ID in whatever server you are in. |
| S4 | Yes: the bot joins the voice channel **you** are in, and **follows you** when you move, continuing the song. |
| S5 | **Changed:** the bot does not start with Moodify. It starts only when you choose Play in Discord on a song or a playlist in Your Library. |
| S6 | Yes. **Built** (token file in the bot folder, see S6). |
| S7 | **Dropped.** No watchdog: the bot must not crash in the first place (see "Not crashing"). |
| S8 | **Yes:** a Discord icon in the player bar while the bot plays (see S8). |
| S9 | **Yes:** Moodify is the controller. Play, pause, skip, previous and the queue in Moodify carry over to the voice channel. |
| S10 | **Replaced by the lifecycle:** the bot runs only while what you picked is playing, and also stops when Moodify closes (or crashes). While it plays, the PC stays awake. |
| Identity | **No Discord sign-in in Moodify.** The bot asks Discord who owns its application (you, since you created it) and follows that account. A Discord user ID can be pasted in Settings to override it (for example a team-owned app). |
| S11 to S14 | Later. Kept in this plan. |

### The bot's lifecycle

The bot exists only for one "play": a song, or a playlist from Your
Library, controlled from Moodify. Nothing runs before or after.

```mermaid
stateDiagram-v2
    [*] --> Off
    Off --> Starting: Play in Discord (song or library playlist)
    Starting --> FindingYou: bot ready (knows you: app owner or saved ID)
    Starting --> Off: start failed (reason in player bar)
    FindingYou --> Joining: you are in a voice channel
    FindingYou --> Off: you are not in voice ("Join a voice channel first")
    FindingYou --> Off: bot not in that server (message + invite link)
    Joining --> Playing: joined your channel
    Joining --> Off: cannot join (Discord's reason)
    Playing --> Playing: next song / skip / previous from Moodify
    Playing --> Paused: pause in Moodify
    Paused --> Playing: resume in Moodify
    Playing --> Playing: Play in Discord again (replaces what plays)
    Playing --> Following: you move to another voice channel
    Following --> Playing: joined your new channel, song continues
    Following --> WaitingForYou: your new server does not have the bot
    Playing --> WaitingForYou: you leave voice entirely
    WaitingForYou --> Following: you join a voice channel within 15 s
    WaitingForYou --> Leaving: 15 s without you
    Playing --> Leaving: last song of what you picked ends
    Playing --> Leaving: Stop in Moodify
    Paused --> Leaving: paused 1 minute
    Playing --> Leaving: Moodify closes or crashes
    Paused --> Leaving: Moodify closes or crashes
    Leaving --> Off: bot leaves the channel, process exits
```

Rules behind the chart:

- **Who "you" are.** At startup the bot calls Discord's Get Current
  Application endpoint (`GET /applications/@me`), which returns the
  application's owner, or its team and the team's owner. That account is
  the one it follows. Settings has an optional "Your Discord user ID" field
  (Discord: User Settings, Advanced, Developer Mode, then right-click your
  name, Copy User ID) that overrides it. Moodify needs no Discord sign-in
  for this.
- **Finding you (S3, S4).** The bot looks for that account in the voice
  channels of every server it has been invited to and joins yours. No
  allowed-server list: only your paired Moodify can command the bot. Setup
  tells you to turn **Public Bot** off in the Developer Portal so nobody
  else can invite it.
- **Following you (S4).** When you move to another voice channel, the bot
  moves with you and the song continues where it was (the audio player
  keeps running; only the voice connection moves). Moving to a channel in
  another server works the same way if the bot is in that server.
- **Moodify is the controller (S9).** A song plays that song; a playlist
  plays in Moodify's order. Play, pause, resume, skip, previous and queue
  changes in Moodify go to the bot. Picking Play in Discord again replaces
  what is playing.
- **When it ends (S10).** The bot leaves and its process exits after the
  last song, on Stop in Moodify, after 1 minute paused, 15 s after you
  leave voice without joining another channel, and when Moodify closes.
  Moodify stops the bot when it quits; if Moodify crashes, the bot notices
  (it watches Moodify's process id, which Moodify passes when it starts
  the bot, every few seconds) and exits too.
- **Awake (S10).** While the bot is playing, Moodify keeps Windows from
  sleeping (the screen may still turn off).

Dead ends found in the chart, with the decided behavior:

| Case | Behavior |
|---|---|
| You are not in a voice channel | "Join a voice channel first", bot exits. |
| You are in a server the bot was not invited to | "The bot is not in this server" with the invite link, bot exits. |
| The bot cannot join (no permission, channel full) | Discord's reason in the player bar, bot exits. |
| You move into a server without the bot | Bot pauses and waits up to 15 s for you to come back to a server it is in, then exits. |
| You leave voice entirely | Same 15 s wait, so briefly dropping out (network, switching devices) does not end the play. |
| The application is team-owned | The team owner is followed; paste your ID in Settings if that is not you. |
| Moodify crashes | Bot exits within a few seconds (process watch). |

Limits decided by the owner (2026-12-13): **15 s** wait for you, **1 minute**
pause limit.

### Not crashing (replaces S7)

Crashes are prevented in the bot instead of restarted from outside:

- Every process it starts has an error handler (done 2026-12-12).
- A download that never starts gives up after 25 s (done).
- A taken port exits with one clear line (done 2026-12-13).
- Overlapping song starts no longer leak processes (done 2026-12-13).
- To do: a last-resort handler for any unexpected error that logs it,
  leaves the voice channel cleanly and exits, so a bug ends one play
  instead of leaving a silent bot in the channel; a test for every error
  path that reaches it.

### S8: player-bar Discord icon (decided)

While the bot is playing, Moodify's player bar shows a small Discord icon
next to the volume and queue buttons. Hovering shows "Playing in
#channel (Server)"; clicking opens a menu with Stop and the channel name.
The icon is hidden whenever the bot is not running, so it doubles as the
sign that the player bar is currently controlling Discord.

## Seamless improvements

Ranked by value for the effort. S1 to S5 belong in the first build; S6 and
later can follow.

| # | Improvement | What changes for the user | Notes |
|---|---|---|---|
| S1 | **Overlap downloads with the portal steps.** Node and `npm ci` run in the background while the user is in the Developer Portal. | The 1 to 2 minutes of downloading disappear behind the steps they do anyway. | Progress stays visible; failure shows a Retry in the same row. |
| S2 | **Derive the application ID from the token** (built). The first segment of a bot token is the bot's user ID in base64, which equals the application ID for bot apps. | One field to paste instead of two. | Keep a manual ID field under "Advanced" in case the derivation fails. |
| S3 | ~~Auto-allow the server it was invited to~~ **Replaced** (no server list; see lifecycle). After the invite, poll the bot's server list; if exactly one new server appears, add it to the allowed list. | No "Load servers, tick a box, Save" step. | With several servers, fall back to the checklist. |
| S4 | **Play in my voice channel** (decided: joins and follows you). | One click, no server/channel menu. | The bot finds its application owner via `GET /applications/@me` (or a pasted user ID) in the voice states it already caches, joins that channel, and moves with the owner. The channel menu stays for picking another channel. No Discord sign-in in Moodify. |
| S5 | **Start on demand** (decided): choosing Play in Discord on a song or a Your Library playlist starts the bot if it is not running, waits for it, then plays. No Start button needed; no start with Moodify. | Never press Start. Nothing runs until you use it. | Moodify owns the process (QProcess) instead of `bot.ps1` and a PID file, which also enables S7. Stop the bot after the idle leave (5 minutes) to free memory. New: a Play in Discord item on playlist right-click menus. |
| S6 | **Keep the token out of plain text** (built). The token is stored DPAPI-encrypted in `bot/data/bot-token.protected` and passed to the bot as `DISCORD_BOT_TOKEN` when Moodify starts it; `.env` no longer holds it. | Nothing to see; other Windows accounts and copies of the file cannot read the token. | In the bot folder, not the Moodify profile, so the real and test profiles start the same bot. A token found in `.env` moves into the file the first time Settings opens. A bot started by hand (`scripts\bot.ps1`, `npm start`, Docker) needs `DISCORD_BOT_TOKEN` set by the user. |
| S7 | ~~Watchdog~~ **Dropped** (see Not crashing). If the bot exits unexpectedly while Moodify runs, restart it (with backoff) and show a short player-bar notice. | Music comes back by itself after a crash or network hiccup. | Cap restarts (e.g. 3 in 5 minutes), then show the error in Settings. |
| S8 | **Bot status in the player bar** (decided; see S8 section). A small Discord icon: connected (playing in #channel), idle, offline. Click opens the Discord controls. | Always know whether the room hears you, without opening Settings. | Reuses the existing status poll. |
| S9 | **Follow mode** (decided as part of the lifecycle). While enabled, the Discord room mirrors Moodify: next, previous, pause and the whole queue go to the bot. | Use Moodify normally and the room follows; no right-click per song. | Bot already has a queue (max 100) and pause/resume/skip routes. Needs a "replace queue" route. |
| S10 | **Keep the PC awake while the bot plays** (decided; the bot also stops when what you picked ends). | The room's music does not stop when Windows goes to sleep. | `SetThreadExecutionState(ES_SYSTEM_REQUIRED)` from Moodify while the bot reports playing. Display may still sleep. |
| S11 | **Ship `node_modules` prebuilt in the bundle** (compressed, est. 5 to 8 MB) instead of `npm ci`. | Setup works when npm is blocked or down; one less download. | Grows the exe; library updates need an app release (already true). Decide after measuring the compressed size. |
| S12 | **Single-file `moodify-bot.exe`** (Node single executable application) built in CI and embedded instead of source plus private Node. | No Node download at all; setup is paste-token-and-go. | Est. +60 to 90 MB to the exe; antivirus false positives are more common for packed Node; check `@discordjs/voice` has no native parts first. Long-term option, replaces D4, D5 and S11. |
| S13 | **One-click diagnostics.** "Copy bot log" and "Test bot" (joins your channel, plays a 3-second tone, leaves). | Fast answers to "is it the bot, Discord or YouTube?". | Tone generated by ffmpeg, so no YouTube involved. |
| S14 | **Uninstaller asks** whether to also remove the Discord bot and its token. | No forgotten token on the PC after uninstalling. | Default: keep (reinstall keeps setup). |

## Status of each item

| Item | Status |
|---|---|
| S2 | Built 2026-12-13: `DiscordBotSetup::applicationIdFromToken`; Settings asks for the token first (step 2) and fills the Application ID before Invite (step 3). Unit-tested; not tried with a real token. |
| S6 | Built 2026-12-13: `storeBotToken`, `moveEnvTokenToStore`, `botProcessEnvironment`; Start and Restart pass the token. Unit-tested (token moves out of `.env`, file is not clear text); not tried with a real bot start. |
| Phase A (bot) | Built 2026-12-13, unit-tested only (90 bot tests): owner lookup (`owner.js`) with `OWNER_USER_ID` override; optional server allowlist; `/me/*` routes (`me.js`); follow the owner in and across servers keeping the player; 15 s wait, 1-minute pause limit, end after the last track, everyone gone; exit when done (`BOT_EXIT_WHEN_DONE`, also after a failed start) and when Moodify's process is gone (`MOODIFY_PID`, `watch.js`); last-resort handler (`lastresort.js`). |
| Phase B (Moodify) | Built 2026-12-13, unit-tested only: `DiscordRemote` (start on demand with `MOODIFY_PID` and `BOT_EXIT_WHEN_DONE`, auto-pair, poll `/me/state`, keep the PC awake while playing); Play in Discord on songs and Your Library playlists; player bar play/pause/previous/next go to the bot during a Discord play, show its song, and a Discord icon with Stop; local playback pauses; "Who the bot follows" field in Settings. |
| Phase C (install on demand, D1 to D8) | Built 2026-12-13, unit-tested only: bot bundle embedded in the exe (`qt_add_resources`, version from `bot/package.json`); `BotInstaller` unpacks to `%LOCALAPPDATA%\\Moodify\\bot`, downloads Node.js v24.24.0 (SHA-256 pinned, x64 and ARM64) to `%LOCALAPPDATA%\\Moodify\\node`, unzips with Windows `tar`, runs `npm ci` with it, points the bot at Moodify's yt-dlp and ffmpeg; Install / Update / Remove bot in Settings; `bot.ps1` uses the private Node (`MOODIFY_NODE`). The Node download and `npm ci` have never run. |
| S1 | Partly: install runs in the background while you do the portal steps; not one guided panel yet. |
| S3, S7 | Replaced / dropped. |
| S8 | Decided, planned. |
| S11 to S14 | Later. |

## Implementation outline

| Area | Work |
|---|---|
| Build | CMake step that zips the D2 file list into a resource and stamps the bot version (from `bot/package.json`) into the exe. StyleLint-style check that the bundle has no files outside the list. |
| `BotInstaller` service (new) | `install()`, `update()`, `remove()`, `installedVersion()`, `isInstalled()`. Downloads Node with a pinned URL and SHA-256 per architecture, unpacks with the existing safe ZIP extraction, runs `npm ci --omit=dev` with the private Node, writes `.env` (never overwriting an existing one), reports progress through signals. |
| Settings | Replace the Bot folder field with the install row (Install, Update, Remove, progress). Keep the folder field under "Advanced" for repo and Docker users. |
| Bot side | S4 route, S9 queue route, S13 test tone. Unchanged otherwise. |
| Tests | Unpack to a temp folder; update keeps `.env` and `data/`; remove deletes everything; a first install never overwrites `.env`; hash mismatch refuses the Node zip; S2 token-to-ID derivation; S4 route picks the caller's channel. |
| Docs | Update `DISCORD_BOT.md` and `TESTING_AND_STATUS.md` section 4 for the new flow. |

## Disadvantages (accepted)

- **Internet for setup:** about 30 MB of Node plus about 26 MB of
  libraries (unless S11 or S12). Offline setup is impossible; an outage at
  nodejs.org or npm blocks it.
- **Disk:** about 100 to 120 MB per Windows user.
- **The Discord developer steps cannot be automated:** each user creates
  their own application and copies the token. S1 to S3 shrink it to "create
  app, copy token, click invite".
- **Maintenance on us:** Node security updates and bot fixes (Discord voice
  changes, YouTube breakage) reach users only through Moodify releases.
- **The PC is the server:** music stops when it sleeps or shuts down (S10
  helps with sleep).
- **Token readable by programs running as you** while the bot runs (it is an
  environment variable of the bot process). At rest it is encrypted (S6).
- **YouTube's terms** do not allow streaming its audio into Discord; a
  private bot in your own server is low profile but not exempt.

## Open questions

1. S11 vs `npm ci`: decide after measuring the compressed `node_modules`.
2. When to move to S12: if non-technical users adopt the feature.

## Before building

- Commit the open bot fixes (pairing rate limit, overlapping starts, port
  error, `.env` safety) that this plan builds on.
- Test the current bot end to end once (section 4 of
  `TESTING_AND_STATUS.md`) so the install work starts from a bot known to
  play.

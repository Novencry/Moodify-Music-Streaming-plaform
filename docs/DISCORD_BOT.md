# Discord voice bot

Status: option A is built (2026-12-12). The bot is in `bot/`, the app client
is `src/services/DiscordBotClient.*`. See "Running it" at the end.

Goal: from the Moodify desktop app, pick a server and voice channel, then have
a bot join that channel and play the track the user selected in Moodify.

What exists today: `DiscordRichPresence` (local RPC "now playing" status) and
"Listen Along" joins into Together rooms, where each listener's own Moodify
plays the audio. No bot joins voice anywhere in the repo.

## 1. Options (simplest first)

### A. Self-hosted Node bot (discord.js + @discordjs/voice)

A small separate program the user runs on their PC or a cheap server.

- Pros: the most used and best documented voice stack for Discord bots; voice
  encryption, Opus encoding and reconnects are handled by the library; one
  process, a few hundred lines; easy to run as a background service.
- Cons: a second runtime (Node) to install and update; native voice deps
  (Opus, sodium/encryption libs) occasionally break on Discord voice protocol
  changes and need `npm update`; the user must create a bot application in the
  Discord Developer Portal and invite it to their server.

### B. Python bot (discord.py with voice extras)

Same shape as A in Python.

- Pros: also mature; Python is already a natural fit next to yt-dlp (which is
  itself Python), so the bot could import yt-dlp as a library instead of
  shelling out.
- Cons: voice support has historically lagged the Node stack after Discord
  voice protocol changes; needs PyNaCl/Opus and ffmpeg on PATH; same
  Developer Portal setup as A. Otherwise equal to A.

### C. Moodify itself joins voice (rejected)

Impractical:

- `src/services/DiscordRichPresence.cpp` talks to the local Discord client
  over its IPC pipe. That channel can only set presence; it cannot join voice
  or send audio.
- Joining voice as a bot needs a bot token, a gateway WebSocket session, the
  voice gateway handshake, UDP transport with Discord's current voice
  encryption modes, and Opus framing. That is a full Discord voice client
  written in C++/Qt with no maintained library to lean on, and it would break
  every time Discord changes the voice protocol.
- It would force the bot token into the Moodify binary (see section 4), which
  is not acceptable.
- The bot would only be online while the desktop app is open.

## 2. How the app talks to the bot

The bot exposes a small JSON-over-HTTP API, bound to 127.0.0.1 by default
and optionally to the LAN. This is the
same shape as "Local-network remote control" in `docs/ARCHITECTURE.md`
(JSON over HTTP, per-install pairing token, no cloud backend, no account),
just with the roles reversed: Moodify is the client, the bot is the server.

Pairing:

1. The bot prints a single-use 6-digit code that expires after 5 minutes and
   mirrors it to `bot/data/pairing-code`, so Moodify on the same PC pairs by
   itself. A pairing try with no live code prints a fresh one (at most once
   a minute).
2. Otherwise the user enters the bot address and the code in Settings.
3. `POST /pair {code}` returns a random 32-byte pairing token. The code is
   then spent. Moodify stores the token with `SecureTokenStore`.
4. Every later request sends `Authorization: Bearer <token>`. The bot stores
   only a hash of the token and can revoke it.

If the user exposes the bot beyond localhost, it must sit behind TLS (a
reverse proxy) since the token is a bearer secret.

Commands (all JSON, all require the pairing token):

| Command | Request | Notes |
|---|---|---|
| status | `GET /status` | Cheap reachability check (also says whether the owner account is known) |
| list targets | `GET /guilds` | Servers the bot is in, flagged allowed or not, with voice channels of allowed ones |
| channels | `GET /channels?guildId=` | Voice channels of one allowed server |
| join | `POST /join {guildId, channelId}` | Bot connects to that voice channel |
| play | `POST /play {guildId, track}` | Replaces current track and clears the queue; `track` shape below |
| queue | `POST /queue {guildId, track}` | Adds to the bot's queue |
| pause / resume | `POST /pause {guildId}`, `POST /resume {guildId}` | |
| skip | `POST /skip {guildId}` | Next item in the bot's queue, if any |
| leave | `POST /leave {guildId}` | Disconnect and clear the queue |
| now playing | `GET /nowplaying?guildId=` | Status (`not_in_voice` after a kick or move), title, artist, channel, queue length |
| unpair | `POST /unpair` | Revokes the calling token |

`track` carries only metadata, never audio:

```json
{ "youtubeId": "dQw4w9WgXcQ", "title": "...", "artist": "...", "durationSec": 213 }
```

The app sends `youtubeId` when it has one (YouTube-source tracks use
`Track::id`; Spotify tracks send the id from `SpotifyTrackResolver` when it is
already resolved). Otherwise it sends title, artist and duration and the bot
searches.

The bot validates every field at the boundary: guild and channel must be ones
the bot is in, `youtubeId` must match `^[A-Za-z0-9_-]{11}$`, strings are
length-capped. It never passes raw input to a shell. Requests carrying an
`Origin` header (browsers) are refused, so a web page cannot drive a
localhost bot. After 5 wrong pairing codes in a minute, further attempts get
HTTP 429 until the minute has passed; the code itself stays valid.

## 3. Audio source

The bot resolves and fetches audio itself:

- With a `youtubeId`: yt-dlp gets the id as one argument after `--`.
- Without one: yt-dlp searches "artist title" and the bot picks a hit with
  the same rule as `YtDlp::pickSearchMatch` in `src/player/YtDlp.cpp` (first
  candidate within max(15 s, 10 percent) of the expected duration, else the
  first one with unknown duration). `bot/src/match.js` is a port with tests.

Built for the lowest CPU and memory:

- Opus passthrough: yt-dlp asks for `bestaudio[acodec=opus]` (YouTube's
  webm/opus) and its stdout goes straight into
  `createAudioResource(stream, { inputType: WebmOpus, inlineVolume: false })`.
  The audio is demuxed, never decoded or re-encoded, so one yt-dlp process is
  the whole pipeline. ffmpeg (`-c:a libopus`) runs only for the rare video
  with no opus format. No volume transform, no prefetch.
- Encryption uses Node's built-in aes-256-gcm: no sodium, tweetnacl or JS
  opus packages are installed (`npm ls` shows them as unmet optional deps).
- Gateway: intents Guilds and GuildVoiceStates only; every cache is off
  except guilds, channels, voice states and members currently in voice, with
  a sweeper for members who left voice.
- Idle: one timeout armed only while the channel has no people or nothing is
  playing, driven by voiceStateUpdate and player events. No polling timers.
  After 5 quiet minutes the bot leaves voice and stays up idle.
- Runs with `node --max-old-space-size=64`; the API is plain `node:http`.

Measured on this PC (Windows, Node 24, 10 s sample, API serving, client
built but not logged in to Discord): 0.0 percent CPU, RSS 74.7 MB against
48.3 MB for bare Node, heap used 19.4 MB. Not verified: idle while logged
in to Discord, and CPU during playback (both need a real Discord session).

The bot never streams the Moodify app's audio output. Capturing and
re-broadcasting the desktop mix would carry system sounds, double the latency,
and turn the user's PC into a relay.

Policy risks, plainly:

- YouTube Terms of Service forbid downloading or streaming content outside
  YouTube's own players, except where YouTube offers a download feature.
  A bot that pulls audio with yt-dlp and plays it to others breaks those
  terms, regardless of how small it is.
- Discord's Developer Policy requires bots to respect third-party terms and
  rights. A music bot built on YouTube audio does not.
- This is why large public music bots shut down: Groovy and Rythm stopped in
  2021 after cease-and-desist letters from Google, and Discord began
  unverifying and blocking YouTube-playing bots that reached the verification
  threshold (bots in 100 or more servers must be verified).
- Practical consequence: keep this a private, self-hosted bot for the user's
  own server(s), never a public bot listed anywhere, and accept that YouTube
  can break yt-dlp at any time. The risk stays with the person who runs it.

## 4. Secrets

- The Discord bot token lives only on the bot host (an `.env` file or the OS
  secret store, read at start), never in Moodify source, the Moodify binary,
  CMake cache variables, CI secrets used for app builds, or logs.
- Moodify holds only the pairing token, stored with `SecureTokenStore`
  (DPAPI), like the other secrets listed in `docs/ARCHITECTURE.md`.
- Do not repeat the Groq pattern: upstream bakes a shared Groq key into
  release builds (`MOODIFY_GROQ_API_KEY` in `CMakeLists.txt`, passed from
  `.github/workflows/release.yml`, read in `src/services/AiClient.cpp`), and
  anything compiled into a shipped binary can be extracted. A leaked bot token
  lets anyone take over the bot in every server it is in.
- The bot redacts the `Authorization` header and the bot token from its logs.

## 5. App-side UI

- `src/widgets/TrackMenu.cpp`: a "Play in Discord" action next to "Add to
  queue" and "Play next". Shown only when a bot is paired. If the bot is not
  yet in a voice channel, it opens a small picker (server, then voice channel
  from `GET /guilds`) and remembers the last choice.
- Settings: a "Discord voice bot" section with the setup steps (see
  "Running it"), the bot address, pairing, a status line (paired, online or
  "Bot offline") and the server picker. Status is checked when Settings
  opens and when the track menu opens; nothing polls.
- Pause, Resume, Skip and Leave sit in the same "Play in Discord" submenu.
  Results show in the status bar. The local player is not touched; the bot
  is a separate output, not a second playback state. (A player-bar
  indicator is not built.)

## 6. Effort and recommendation

| Option | Bot | App side (pairing, menu, settings, client) | Total |
|---|---|---|---|
| A. Node bot | 2-3 days | 2-3 days | about 1 week |
| B. Python bot | 2-3 days, plus voice-library risk | 2-3 days | about 1 week |
| C. Moodify joins voice | weeks, ongoing breakage | included | not recommended |

Plus about half a day for the bot's setup readme (Developer Portal app,
invite link with Connect and Speak permissions only).

Recommendation: build option A, a private self-hosted Node bot paired to
Moodify over a localhost HTTP API, because it has the most reliable voice
stack and keeps the bot token entirely out of the app.

## Running it

The bot is dormant unless you start it. There is no service, autostart,
scheduled task or startup entry.

In Moodify, turn on Settings > Developer mode; Settings > Discord voice
bot then walks through it:

1. Bot folder: found next to the build (the repo's `bot/`), or browse to it.
2. "Open Developer Portal", create an application and a bot. Paste the
   Application ID and press "Invite to a server": Moodify opens the invite
   link (scope `bot`; permissions Connect and Speak, plus View Channel,
   Send Messages and Embed Links for now-playing messages).
3. Paste the bot token and press "Save token": it is written to `bot/.env`
   only (gitignored), never to QSettings, logs or the binary.
   Optional: "Now playing messages" lists each allowed server's text
   channels; the channel picked for the server you are in gets a
   "Started playing **Song by Artist**" message each time a track starts
   (sent with each play as `announceChannels`, kept in Moodify's settings).
4. "Install bot" runs `npm ci` when Node.js 22+ is installed, otherwise it
   links to nodejs.org. "Start bot" runs `scripts\bot.ps1 start`; Moodify then
   pairs automatically by reading the single-use code from `bot/data`.
5. Optional: "Load servers" lists the servers the bot is in; ticking some
   and "Save and restart bot" writes `ALLOWED_GUILD_IDS` to limit the bot to
   them. With none ticked the bot may play in every server it was invited to.

Then join a voice channel and right-click a song or a Your Library playlist >
Play in Discord: the bot starts, joins your channel, follows you between
channels, takes pause/skip/previous from Moodify's player bar, and exits when
the play ends or Moodify closes ("me" routes `/me/play`, `/me/pause`,
`/me/resume`, `/me/skip`, `/me/previous`, `/me/stop`, `GET /me/state`; see
[DISCORD_BOT_INSTALL_PLAN.md](DISCORD_BOT_INSTALL_PLAN.md)). "Play in a Discord
channel" still picks a specific channel. When the
bot does not answer, the item reads "Bot offline" and is disabled.

From a terminal instead: `scripts\bot.ps1 start|stop|restart|status`, or
`npm start` in `bot/` (Ctrl+C to stop). Without `DISCORD_BOT_TOKEN` the bot
exits at once with a clear message; an invalid or revoked token also exits,
with no retry loop.

Deploy: `.github/workflows/bot-deploy.yml` runs only on a `bot-v*` tag push
or a manual run. It tests the bot and publishes a Docker image (multi-stage,
`node:22-alpine`, non-root, yt-dlp pinned and SHA-256 checked, ffmpeg for the
fallback) to `ghcr.io/<owner>/moodify-discord-bot`. It does not run the
image anywhere; on any host with Docker:

```
docker run -d --name moodify-bot --env-file bot.env -p 127.0.0.1:7837:7837 \
  -v moodify-bot-data:/app/data ghcr.io/<owner>/moodify-discord-bot:latest
docker logs moodify-bot   # shows the pairing code
```

The token comes from `--env-file` at run time and is never in the image.
Publish the port beyond 127.0.0.1 only behind a TLS reverse proxy.

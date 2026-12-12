# Discord voice bot (design only, not built)

Status: proposal, 2026-12-12. Nothing here exists yet. Pick an option before
any code is written.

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

Recommended: the bot exposes a small HTTP API with a WebSocket for state
pushes, bound to localhost by default and optionally to the LAN. This is the
same shape as "Local-network remote control" in `docs/ARCHITECTURE.md`
(JSON over HTTP, per-install pairing token, no cloud backend, no account),
just with the roles reversed: Moodify is the client, the bot is the server.

Pairing:

1. On first start the bot prints a one-time 6-digit pairing code.
2. In Moodify Settings the user enters the bot address and the code.
3. `POST /pair {code}` returns a random 32-byte pairing token. The code is
   then spent. Moodify stores the token with `SecureTokenStore`.
4. Every later request sends `Authorization: Bearer <token>`. The bot stores
   only a hash of the token and can revoke it.

If the user exposes the bot beyond localhost, it must sit behind TLS (a
reverse proxy) since the token is a bearer secret.

Commands (all JSON, all require the pairing token):

| Command | Request | Notes |
|---|---|---|
| list targets | `GET /guilds` | Servers the bot is in, with their voice channels, so the app can show a picker |
| join | `POST /join {guildId, channelId}` | Bot connects to that voice channel |
| play | `POST /play {guildId, track}` | Replaces current track; `track` shape below |
| pause / resume | `POST /pause {guildId}`, `POST /resume {guildId}` | |
| skip | `POST /skip {guildId}` | Next item in the bot's queue, if any |
| leave | `POST /leave {guildId}` | Disconnect and clear the queue |
| now playing | `GET /state?guildId=` and `WS /events` | Title, artist, position, paused, channel |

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
length-capped. It never passes raw input to a shell.

## 3. Audio source

The bot resolves and fetches audio itself:

- With a `youtubeId`: run yt-dlp on that id, best audio, and pipe through
  ffmpeg to Opus/PCM into the voice connection.
- Without one: yt-dlp search on "artist title", then pick a candidate with the
  same rule as `YtDlp::pickSearchMatch` in `src/player/YtDlp.cpp` (first
  candidate within max(15 s, 10 percent) of the expected duration, else the
  first one with unknown duration). Port that rule and its tests rather than
  inventing a new one, so app and bot pick the same video.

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
- Settings: a "Discord bot" section with the bot address, a pairing code
  field with a Pair button, a status line (paired / unreachable / not in a
  voice channel), Unpair (forgets the token), and a link to the bot's setup
  readme. Disabled by default.
- Player bar: when the bot is playing, show a small "Playing in <channel>"
  indicator fed by `WS /events`, with Pause, Skip and Leave. The local player
  is not touched; this is a separate output, not a second playback state.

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

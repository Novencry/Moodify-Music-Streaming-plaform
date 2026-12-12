# API roadmap — Moodify (Desktop + Android)

Status: planning document (2026-12-11); **Phase 1 implemented 2026-12-11**
(Radio Browser search section, Lyrics.ovh provider, song.link copy action —
build + 33/33 tests green; Open Guitar Chords deferred, see below).
Analysed against the actual code in
`D:\Moodify` (Qt 6/C++ desktop) and `D:\MoodifyAndroid` (Kotlin/Compose),
not just the READMEs. Every API below was checked for (a) whether it is
already integrated, (b) current auth/cost reality — several entries in
public API lists are retired or gated — and (c) fit with Moodify's
local-first, no-account-by-default design.

**Scoring key:** Value = user-visible gain · Effort S (<1 wk) / M (1–3 wk) /
L (3 wk+) · CORS is irrelevant here: both clients are native (Qt/OkHttp),
there is no browser origin. It only matters for a future web remote.

## Already integrated — do not re-add, deepen instead

| API | Desktop | Android | Evidence |
|---|---|---|---|
| Spotify | ✅ OAuth + public-page import/matching | ✅ | `src/services/SpotifyClient*`, `SpotifyTrackResolver` |
| YouTube / YouTube Music | ✅ OAuth + yt-dlp | ✅ InnerTube | `YouTubeClient`, `YtDlp` |
| Deezer | ✅ public: albums, charts, radio | ✅ catalog | `DeezerAlbumClient`, `RecommendationClient`, `DeezerApi.kt` |
| Jamendo | ✅ `api.jamendo.com/v3` | ✅ (needs free `JAMENDO_CLIENT_ID`) | `JamendoClient`, `CatalogApis.kt` |
| iTunes Search | ✅ search/lookup/charts | ✅ 30 s previews | `AlbumClient`, `MetadataClient` |
| MusicBrainz + Cover Art Archive | ✅ | ✅ recording search | `MusicBrainzClient` |
| ListenBrainz | ⚠️ scrobble-out only | ✅ scrobble | `ScrobbleClient.h` |
| Last.fm | ❌ deliberate (API now paid, see `ScrobbleClient.h`) | ✅ Last.fm/Libre.fm module | `lastfm/` module |
| Lyrics (LRCLIB, Kugou, BetterLyrics, SimpMusic, Paxsenix, Binimum, YouLyPlus, LrcRed, Unison, YT subs…) | ✅ 10+ providers raced | ✅ lyric modules | `LyricsClient_providers_a/b.cpp`, `lyrics/` |
| AI (BYOK Groq) | ✅ DJ intros, prompt playlists | ✅ same pattern | `AiClient` — the template for every BYOK item below |

**Deepen (no new API): ListenBrainz read side.** Desktop only *submits*
listens. The same free token also unlocks stats and LB Radio (JSPF
recommendation playlists — ShadeTube's `LbRadio.cpp` is a working
reference). That gives PersonalMixes/DJ a cloud taste graph for
cold-start discovery at near-zero marginal cost, before reaching for
TasteDive. Effort S. Do **not** re-add Last.fm on desktop; the paid-API
decision in `ScrobbleClient.h` was deliberate.

## Phase 1 — Quick wins (no key, days)

### 1. Radio Browser — `api.radio-browser.info` · no auth
**Why it's good:** Moodify has podcasts (RSS) but no live radio. Radio
Browser offers thousands of stations by genre/country/language with
direct stream URLs — they feed the existing `Player` with *no*
catalogue-matching problem (unlike songs, stations play as-is), no
account, no key, and ShadeTube already proves the etiquette (server
list, vote/click counters, dead-station failover) in its
`InternetRadio.cpp`. Android gains most: live radio in Android Auto/car
use. **Effort S.** Risk: stream reliability varies — needs health
check + skip-on-failure (already have skip-on-failure playback logic).

### 2. song.link universal share (link-out, no API call)
**Why it's good:** Today sharing produces a Spotify/YouTube link only
when an ID exists. Copying `https://song.link/<track-url>` gives every
recipient a page that fans out to their own service — free, works
today. **Caveat (verified Dec 2026):** the Odesli public API was
retired 2026-07-31; programmatic `/links` now needs an allowlisted key
(410 Gone otherwise). So: link-out now, apply for the allowlist in
parallel, never make the core share path depend on it. **Effort XS.**

### 3. Lyrics.ovh — `lyrics.ovh` · no auth
**Why it's good:** one `GET /v1/{artist}/{title}` slot at the *end* of
the existing provider race. LRCLIB/synced providers miss long-tail
indie tracks; plain lyrics there beat a blank lyrics view. Honest
scope: marginal — Moodify already races 10+ providers — but it costs
about an hour. **Effort XS.**

### 4. Open Guitar Chords — static JSON · no auth
**Why it's good:** turns the karaoke lyrics view from passive reading
into playing along. Ships as bundled/cached JSON, so it works in the
existing offline/download mode, has no rate limit or key, and is a
delightful differentiator no mainstream player offers. **Effort S**
(data) + S (chords tab UI). Verify upstream dataset licence/host at
implementation time and vendor the JSON if hosting is shaky.

## Phase 2 — Signature features (free key / BYOK / application)

### 5. Genius (official) — `api.genius.com` · free client access token
**Why it's good:** Moodify's biggest metadata gap. "About this song"
(meaning, annotations, samples/covers/remixes) enriches Now Playing,
artist pages, and DJ intros (real context instead of stats-only
templates or Groq invention). ShadeTube proves the concept.
**Real limit:** the official API returns metadata/annotations, *not*
full lyrics text — pitch it as song facts, never as a lyrics provider.
**Key handling:** ship BYOK (Settings → Developer, DPAPI store — the
Groq/Lyrica pattern already in `SecureTokenStore`) rather than an
embedded token in a GPL repo. **Effort M.**

### 6. Musixmatch (official) — BYOK · freemium
**Why it's good:** already an open decision in `README.md`
("Musixmatch lyrics — official API with your own key?"). Licensed,
synced mainstream lyrics where LRCLIB has gaps slot straight into the
`LyricsClient` race. BYOK keeps cost off the project and matches the
Groq precedent. **Caveat (verified):** free keys return ~30 % lyric
previews; full/synced needs a paid commercial licence — label the
provider honestly and never let a preview pose as full lyrics.
**Effort S–M.** Android: same BYOK flow via its existing token settings.

### 7. Bandsintown — `rest.bandsintown.com` · `app_id` (apply)
**Why it's good:** Moodify has Release Radar + bell notifications for
*releases* but nothing for *live*. "Concerts near you" (Home shelf +
artist page + notification when a followed artist announces nearby)
is the highest-retention feature a mobile player can add, and it
completes the followed-artist story. **Why Bandsintown over Songkick:**
Songkick closed new API applications (existing keys being disabled in
2025 reports); Bandsintown still documents the artist-events endpoint
(`GET /artists/{artist}/events?app_id=…`) with ticket/RSVP deep links —
but broader access is now partnership-gated, so **apply early** and
build behind a `ConcertProvider` interface so Songkick/Spotify can
slot in. Name-matching errors are the main risk: cache 24 h, dedupe
by date+venue. **Effort M.**

### 8. TheAudioDB — free test key for dev, paid key for published apps
**Why it's good:** artist pages are currently Spotify/YouTube data
only. TheAudioDB adds biography (multi-language), fanart/banner hero
imagery, formed year, genre/style/mood and socials — exactly the
"About the artist" enrichment both clients lack, in one
`search.php?s=` call. **Caveats:** community data is uneven (needs
attribution + fallback), ~30 req/min on the free key (cache hard),
and production publishing needs a paid subscription — accept the key
as build config (`JAMENDO_CLIENT_ID`-style) rather than embedding the
test key. **Effort S.**

### 9. TasteDive — `tastedive.com/api/similar` · free key (300/hr)
**Why it's good:** recommendations are on-device history signals only,
so a never-played artist has no "similar" graph. TasteDive seeds
Radio/DJ deep-dives and artist-page chips instantly, one GET per
artist (cache forever). **Effort XS–S.** Do the ListenBrainz-read
item above first (free with existing token); add TasteDive only if
LB Radio's token friction hurts.

## Phase 3 — Catalogue expansion (experiments, behind a toggle)

### 10. hearthis.at — read API, no login
**Why it's good:** long-form DJ mixes/sets are the one format
YouTube-matching handles badly. hearthis.at offers tracks, sets,
profiles, genres and search readable without login; streams come via
its cast endpoint. Fits the Android `CatalogApis` source pattern and
a desktop `*Client` easily. **Risk:** verify per-item streamability
(some content is blocked off-platform); long mixes need queue/history
semantics. **Effort M.** Mixcloud is the alternative but OAuth-gated —
skip unless hearthis fails.

### 11. JioSaavn — unofficial API, self-hosted instance
**Why it's good:** Hindi/regional Indian music is a huge structured
catalogue (search, albums, playlists, lyrics, suggestions) that
Deezer/iTunes barely cover. **Risks are real:** unofficial wrappers,
some content needs an Indian-region host, takedown/reliability risk.
Ship only as an off-by-default toggle with a user-configured instance
URL, direct streams treated like Jamendo tracks. Gaana is the same
bet with less mature wrappers — pick one, not both. **Effort M.**

### 12. Discogs — personal token / OAuth
**Why it's good:** MusicBrainz matches *recordings*; Discogs matches
the exact *release/pressing* — label, catalogue #, country, year,
credits, hi-res cover. Ideal "Look up release" action inside the
desktop's existing local tag editor for ripped/downloaded files.
**Risks:** token handling (BYOK personal token), rate limits, cover/
database licensing terms. Local-files only — not a streaming
catalogue duplicate. **Effort M.**

### 13. Freesound — `freesound.org/apiv2` · free token
**Why it's good (niche):** a CC0-filtered samples/effects shelf for
the DJ/producer slice of users; previews stream inline. Default the
filter to CC0 (no attribution burden), show licence per sound, and
remember API use is non-commercial without a UPF agreement.
**Effort S–M, value low for general listeners** — Lab, not core.

## Phase 4 — Creator Lab (BYOK, paid, opt-in per action)

### 14. StemConsole — split stems with AI · apiKey/credits
**Why it's good:** vocals/drums/bass/(guitar/piano) separation of a
local or downloaded track = karaoke, instrumental and acapella/DJ-edit
creation (2- and 4-stem are free; 6-stem is per-credit — verified at
stemconsole.ai/developers). Perfect adjacency to the DJ session.
**Why Lab-only:** audio must *leave the device* to a paid cloud API —
that cuts against Moodify's local-first promise, so it must be an
explicit per-action opt-in, local files first, with the key BYOK.
**Effort L.**

### 15. Sunor (Suno) / Daydream / AI Mastering — defer all three
Generation/mastering changes the product from *player* to *studio*,
costs per use, and raises output-licensing questions. If one
experiment is ever run, Sunor fits the existing prompt-playlist idea
best ("make a song for this vibe"); Daydream duplicates it, and
AI Mastering only makes sense once there's a mastered-export feature.
**Effort L each — not recommended now.**

## Explicitly not recommended

| API | Why not |
|---|---|
| 7digital, Napster | Legacy/commercial store catalogues; redundant with Deezer/Spotify already integrated, paid or moribund. |
| KKBOX, Audiomack | OAuth-heavy regional/mixtape catalogues; JioSaavn (no-auth) and hearthis (no-login) cover those bets cheaper. |
| Bandcamp | No general public catalogue API for third-party playback (artist/label own-content only). Link-out from MusicBrainz relations instead. |
| Songsterr | Tab licensing (Hal Leonard) + limits; Open Guitar Chords (open data) is safer. |
| Static Radio | Nine stations; Radio Browser supersets it. |
| Phishin, Genrenator | Single-band archive / toy generator — delight without users. |
| PlayScan | Paid OMR niche; revisit only if a sheet-music feature is ever designed. |
| Verome | Unofficial YouTube aggregator duplicating the existing YouTube clients. |
| Songkick (as primary) | Closed to new applications; use only if a key is granted, behind the same provider interface as Bandsintown. |

## Implementation checklist (applies to every item above)

1. New client = plain class in `src/services/` (desktop) / provider
   object in `catalog/` (Android), wired through `AppContext`/`Backend`
   — no new singletons, per `docs/ARCHITECTURE.md`.
2. Keys: BYOK via `SecureTokenStore`, or build-config (`CMake` option /
   `local.properties` like `JAMENDO_CLIENT_ID`). Never commit a key.
3. Cache + TTL + backoff; generation-guard stale results (the pattern
   already used in Android catalogs and desktop album search).
4. Graceful degrade: every feature above must be invisible when
   unconfigured/offline (the Groq pattern).
5. Fixture-based tests in `tests/` (desktop) / `CatalogParsersTest`
   style (Android); update `PRIVACY.md` and the README privacy section
   with any new host the app talks to.
6. Attribution strings where the provider requires them (Genius,
   TheAudioDB, Freesound, Discogs).

## Suggested order

Phase 1 (Radio Browser → song.link → Chords → Lyrics.ovh) →
ListenBrainz read-side → Musixmatch BYOK (decision already pending) →
Genius facts → Bandsintown (apply during Phase 1) → TheAudioDB →
TasteDive if needed → hearthis experiment → Discogs for local files →
JioSaavn toggle → StemConsole Lab.

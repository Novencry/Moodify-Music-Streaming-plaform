# Architecture notes

## Diagrams

System shape (the same diagram is embedded in the
[README](../README.md#architecture--diagrams)):

```mermaid
flowchart TB
    subgraph UI["Presentation — src/pages · src/panels · src/widgets · src/theme"]
        MAIN["MainWindow<br/>Home · Search · Library · Player · Lyrics · Settings"]
    end
    CTX["AppContext<br/>composition root built in main()"]
    subgraph SVC["Services — src/app · src/services · src/data"]
        BC["Backend + PlayerController<br/>orchestration, DJ · mixes · radio"]
        PQ["PlaybackQueue · PlayHistoryStore<br/>queue/shuffle/repeat · history"]
        BC --- PQ
    end
    subgraph RES["Stream resolution — first hit wins"]
        direction LR
        R1["Local / downloaded file"]
        R2["Audio cache<br/>(resumable, prefetch ×3)"]
        R3[".arch JS modules<br/>(QJSEngine)"]
        R4["yt-dlp progressive stream<br/>settings quality tier"]
        R5["yt-dlp download<br/>cache fill"]
        R1 --> R2 --> R3 --> R4 --> R5
    end
    DSP["Player — Qt Multimedia ⇄ FFmpeg DSP<br/>10-band EQ · loudnorm · crossfade · pitch/spatial<br/>own audio thread"]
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

What happens when you play a song:

```mermaid
sequenceDiagram
    autonumber
    actor User
    participant UI as Pages/widgets (AppContext)
    participant PC as PlayerController
    participant RES as Stream resolver
    participant DSP as Player (Qt Multimedia / FFmpeg)
    participant DB as SQLite + JSON stores

    User->>UI: Pick a track (Home · Search · Library · DJ · radio)
    UI->>PC: Play queue
    PC->>RES: Resolve audio for current track
    RES->>DB: Local/downloaded or cached file?
    alt Cache miss
        RES->>.arch modules: provider stream?
        alt No module stream
            RES->>RES: yt-dlp -g progressive stream (quality tier)
            Note over RES: Stream URL is never persisted (it expires)
        end
    end
    RES-->>PC: Stream URL / local file
    PC->>DSP: Play (DSP chain when EQ/loudnorm/pitch/spatial on)
    DSP-->>UI: Position/metadata — player bar, mini-player,<br/>fullscreen, SMTC media keys
    PC->>DB: Record play/skip/like (feeds recommenders, DJ, mixes)
    PC->>RES: Prefetch next three queued tracks silently
    Note over PC,DSP: Stream dies mid-play → forced download;<br/>song fails while playing → skip (stop after 5 in a row)
```

Privacy boundary: library, history, settings, tokens and caches
live on the PC (SQLite + JSON + DPAPI + files). Network is touched
only for features in use — catalogs, lyrics, artwork, podcasts,
Discord/Together, the optional Groq AI key, update checks, and the
always-on anonymous diagnostics reports (aggregate counts and a
scrubbed log tail only; see the README's data section).

## Layout

| Directory | Contents |
|---|---|
| `src/app/` | `main()` (single-instance, developer env vars), `MainWindow`, `Backend` |
| `src/data/` | `Track` model + variant classification, `Navigation` signals, `SavedLibrary`, `SampleData`, `TrackRegistry` |
| `src/player/` | `PlayerController` (playback orchestration), `PlaybackQueue` (queue/shuffle/repeat index logic), `PlayHistoryStore` (play-history JSON), `Player` (Qt Multimedia ⇄ FFmpeg DSP), `YtDlp` |
| `src/services/` | Network/API clients, `LocalLibrary` (SQLite), `SecureTokenStore` (DPAPI secrets), artwork cache, stats |
| `src/theme/`, `src/widgets/`, `src/panels/`, `src/pages/` | Presentation only; no persistence or transport decisions |

Dependency direction is one-way: pages/panels/widgets → `PlayerController` /
`Backend` services → `Player` / `YtDlp` / clients. The extracted pure units
(`PlaybackQueue`, `PlayHistoryStore`, `SecureTokenStore`) sit at the bottom:
no singletons, no I/O beyond their single responsibility, no widget types.

## Singletons — current inventory

The app-lifetime services are still owned by `X::instance()` singletons
(`Backend`, `PlayerController`, `Navigation`, `LocalLibrary`, `UserProfile`,
`ArtworkCache`, `TrackRegistry`, `SavedLibrary`, `SampleData`), but
`main()` — the composition root — bundles them into an `AppContext` and
passes that down, so the widget tree no longer reaches for the singletons
itself (see "AppContext" below). Singleton access remains inside the
services themselves (`src/player/`, `src/services/`, `src/data/`), in the
static `Theme` helpers, and in `main()` where the bundle is built.

The seam pattern used so far:

1. **Extract pure logic into plain classes** and have the singleton delegate
   (`PlayerController` → `PlaybackQueue` / `PlayHistoryStore`). Tests then
   exercise the logic directly — see `tests/`.
2. **Make storage explicit where cheap**: `LocalLibrary(const QString &path)`
   runs against a temporary database with its own named connection, so tests
   never touch the user's real library. The singleton is now just the
   default-path convenience constructor.
3. **New code**: put logic in a plain class/function first; reach for a new
   singleton only for genuine app-lifetime wiring (like `Backend`), and keep
   the logic reachable without it.

### AppContext (injection seam)

`src/app/AppContext.h` bundles the app-lifetime services (`Backend`,
`PlayerController`, `Navigation`, `ArtworkCache`, `TrackRegistry`,
`SampleData`, `SavedLibrary`, `LocalLibrary`, `UserProfile`). `main()`
builds it from the singletons and passes it to `MainWindow`, which stores
it and passes it to every page, panel, and widget it creates; those in
turn pass it to the widgets they create. The whole widget tree
(`src/pages/`, `src/panels/`, `src/widgets/`, including the `TrackMenus`
and `CardActions` helpers) takes `AppContext &` in its constructor (or as
the first parameter) and contains no `::instance()` calls — new widgets
must do the same. Because the bundle holds references to the same
singleton objects, production behavior is unchanged; tests can instead
construct widgets against isolated instances (e.g. a `LocalLibrary` on a
temporary database path, a `UserProfile` on a temporary profile path).
The bundle holds concrete types, not interfaces, so full mocking would
still need test doubles behind those classes.

## Local-network remote control (scaffold, not implemented)

There is deliberately no LAN remote/casting server yet; the Windows SMTC
session (`MediaControls`) already covers OS-level media keys and the
Windows media overlay. If a local-network remote is added later, the
intended shape is:

- A `QNetworkAccessManager`-free `QTcpServer` (or `QFtp` avoided) bound to
  the LAN interface only when the user enables it in Settings, advertising
  `_moodify-remote._tcp` via `QqwMdns`/`QDnsServiceDiscovery` where available.
- A tiny JSON-over-HTTP API (`POST /play`, `/pause`, `/next`, `/seek`,
  `/volume`, `GET /state`) guarded by a per-install pairing token stored
  via `SecureTokenStore`; every handler marshals onto the GUI thread and
  delegates to the same `PlayerController` slots the UI uses — no parallel
  playback state.
- No cloud backend and no account: pairing is a show-entered code in
  Settings, and disabling the setting closes the listener.

Until that is built, treat any third-party "remote" claims as out of scope.

## Secrets at rest

OAuth refresh/access tokens, the YouTube client secret, and the Lyrica API
key live in `QSettings` only as DPAPI blobs (`SecureTokenStore`, Windows
`CryptProtectData`, bound to the user account). Legacy plaintext values are
migrated on first read. Client IDs and URLs are not secrets and stay plain.

## Testing

`tests/` holds QtTest suites for the extracted units (queue/shuffle/repeat,
play-history JSON, `LocalLibrary`, `SecureTokenStore`). Run:

```powershell
cmake --preset release
cmake --build --preset release
ctest --preset release
```

CI (`.github/workflows/build.yml`) builds with warnings-as-errors (`/WX`)
and runs the suites on every push/PR; a separate job records line coverage
(OpenCppCoverage → Cobertura) and the quality job checks formatting and
`cppcheck` on changed C++ files. `release.yml` packages the installer on
version tags and publishes it as a GitHub Release asset (binaries are not
committed to git).

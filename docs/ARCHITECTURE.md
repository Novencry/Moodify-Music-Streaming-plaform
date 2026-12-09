# Architecture notes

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

Eight app-lifetime singletons remain, all reachable as `X::instance()`:

- `Backend` — owns the service objects (clients, `Player`, `YtDlp`, network manager)
- `PlayerController` — owns playback state and delegates to `PlaybackQueue`
- `Navigation` — signal-only page routing
- `LocalLibrary` — SQLite user library (also constructible with an explicit path)
- `ArtworkCache`, `TrackRegistry`, `SavedLibrary`, `SampleData`

They exist because widgets are created deep in the tree and need the shared
instances without constructor plumbing everywhere. The cost is testability:
anything that calls `::instance()` in a constructor cannot be unit tested
without the whole app. The seam pattern used so far:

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

Migrating the remaining widgets to constructor injection is possible but is a
large, risky sweep; incremental extraction (1)–(2) gets the testability win
without it.

### AppContext (injection seam)

`src/app/AppContext.h` bundles the app-lifetime services that have migrated
(`Backend`, `PlayerController`, `Navigation`, `ArtworkCache`,
`TrackRegistry`, `SampleData`, `SavedLibrary`). `main()` builds it from the
singletons and passes it to `MainWindow`, which stores it and passes it to
migrated widgets. `HomePage` is the first slice: it takes `AppContext &` and
no longer calls `PlayerController::instance()`, `TrackRegistry::instance()`
or `ArtworkCache::instance()` itself. New widgets should take the bundle the
same way; unmigrated code can keep using its singleton until its slice is
converted.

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

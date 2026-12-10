# LRCLIB Lyrics — example `.arch` module

A working lyrics provider module in the Android `.arch` format that
also loads on PC (ArchModuleManager). It demonstrates the portable
dialect: CommonJS exports, `fetch()` host API, `(song, context)`
signatures, and promise chains instead of `async`/`await` syntax
(Qt's QJSEngine parser rejects async syntax; Android's QuickJS
accepts both styles — see `src/services/ArchModuleManager.cpp`).

## Build the package

```sh
python3 tools/package_arch.py tools/arch-example lrclib.arch
```

This inserts the SHA-256 of `provider.js` into the packaged manifest
and writes a deflated ZIP with `manifest.json` + `provider.js` at the
root, exactly as the Android spec (`MODULES.md`) requires.

## Install

- **Android:** Settings → Modules → Add → Import file → select `lrclib.arch`, review, enable.
- **PC:** Settings → Developer mode → JS modules (.arch) → Import module… → select `lrclib.arch`.

The module declares only the `getLyrics` capability: it asks
`lrclib.net/api/get` for synced lyrics and falls back to `/api/search`.
Returning `null` means "no lyrics here" (the host tries the next
provider); transport failures throw, per spec.

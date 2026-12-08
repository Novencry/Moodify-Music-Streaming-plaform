# Moodify: `azu` branch

This branch is upstream Moodify **v3.0.8** plus a full review, bug fixes, new features and build-time style checks. The fixes were re-checked one by one against 3.0.6; the small 3.0.7 and 3.0.8 changes were merged in on top.
- **Upstream README:** [README.upstream.md](README.upstream.md).
- **Upstream code:** branch `main`, which this branch never pushes to.
- **Compare with upstream:** `git diff v3.0.8 azu`.

**Contents**
- [Code review](#code-review)
- [What's left to do](#whats-left-to-do)

---

# Code review

## Current state
- **Base:** upstream tag `v3.0.8` (from `Sica777/Moodify-Music-Streaming-plaform`). The fixes were ported and re-checked on 3.0.6, then rebased onto 3.0.8.
- **Our work:** this branch (`azu`), one commit on top of `v3.0.8`.
- **Build checks:**
  - the full build passes;
  - the style lint (12 rules) passes;
  - all 10 upstream unit tests pass.
- **Checked in the running app:**
  - the app starts on 3.0.6 with our changes;
  - the update dialog and Create popover are solid with rounded corners;
  - "Import from Spotify" is in the Create popover;
  - the imported playlist shows its Spotify cover;
  - songs play with real sound (Windows audio meter peak 0.27).
- **Heads up:** don't accept the in-app update; it would replace this build with stock upstream.

## Version history
- **v1-on-7904d88:** the first round of work, on the original clone (before upstream 2.0.0). Its changelog covers every fix in detail, with how each was proven on the original code.
- **v2-on-v3.0.6:** that work ported onto 3.0.6. Each fix was checked against the new code; fixes upstream had already made were dropped.
- These patches are kept locally in `local-versions/` and are not part of this branch.

## How fixes were checked
- **Checked in app:** seen working in the running app (on the old base or on 3.0.6, as noted).
- **Probe:** proven with a small standalone test program.
- **Code only:** reviewed, build green, not run.

---

## Features

### Import from Spotify
- **Where:** Create popover, "Import from Spotify", then paste a playlist link.
- **Links:** playlist links with `?si=` or `/intl-xx/`, and `spotify:playlist:`. Album links get a clear message.
- **Without login:** reads Spotify's public page, at most 100 songs. The success message says so.
- **With login:** the official Spotify API gets every song.
- **Covers:** the playlist gets its Spotify cover. Every song gets its album art in the background.
- **Speed:** saving the songs takes one database write instead of 100 (from 1.4 s to 7 ms).
- **Checked in app** on both versions.

### Spotify songs matched the Heartthrob way
- **How:** the app reads each imported song's Spotify page for the exact title, artist and length, then has yt-dlp search YouTube for "artist - title audio".
- **Remembered matches:** stored in `spotify-matches.json`, so replays skip the search. A match that fails to download is searched again.
- **Everything else:** non-Spotify songs use yt-dlp as before.
- **Checked in app** on the old base, on a song that hadn't been downloaded yet.

### Discord status
- **What you see:** "Listening to Moodify" with the song, artist, cover and progress bar. **Checked by you** on the old base.
- **Fixes on 3.0.6:**
  - a 5 s connection watchdog, retry with backoff, and reconnect;
  - text fitted to Discord's limits (titles of 1 character or over 128 were rejected);
  - the song is kept when the setting is turned off and on.
- **Probe:** checked against your running Discord.

### Build checks (`cmake/StyleLint.cmake`, runs on every build)
Each rule fails the build with a message that names the fix. Each was proven to fail on a deliberate mistake.
- **Comma gradients:** `stop:0,` in a gradient (Qt silently drops it).
- **See-through windows:** `Qt::WA_TranslucentBackground` outside the theme code (use `Theme::roundPopup`).
- **Hand-built toggles:** toggles must use upstream's own toggle widgets.
- **Oversized radius:** a corner radius above half the box height, with padding and border counted.
- **CSS-only properties** Qt ignores (opacity, box-shadow, gap, transition, cursor).
- **Colours with the wrong number of values.**
- **Missing or wrong units** on `font-size` and `font-weight`.
- **Unused selectors** and **unused `[property=]` rules.**
- **Radius too big for a fixed size.**
- **Hardcoded green accent** in C++.

---

## Fixes in the current version

### Security and crashes
- **Startup arguments:** cleaned before Qt reads them. Adapted to 3.0.6's notification launches, which could carry text from chart data. **Code only** on 3.0.6; the original attack was proven on the old base.
- **Crash on exit** while the charts were loading. **Probe** on the old base.
- **Logins:** they survive an offline token refresh; only a real "invalid" answer logs you out. **Code only.**
- **Saved library:** written safely, a corrupt file is kept as a backup, and same-name playlists are kept apart. **Probe** (30 of 30 checks).
- **Memory leak** in Spotify album search. **Code only.**

### Playback and queue
- **Prefetch:** a similar title no longer plays the wrong file. **Code only.**
- **Queue:**
  - drag reorder keeps history and shuffle (a new "move", where upstream replaced the whole queue);
  - removing a song no longer removes its neighbour. Upstream's test expected the bug and was corrected; the test passes.
  - Delete works in the queue; its key handler was dead in 3.0.6. **Code only** on 3.0.6, **checked in app** on the old base.
- **Playback failures:** reported instead of being treated as the end of the song. **Code only.**
- **Jamendo:** works after turning the EQ off, and replays from history. **Code only.**
- **Pause actions:** Previous while paused, seek while paused, and Play after the queue ends all give sound. **Checked in app** on the old base.
- **Your pick:** a failed autoplay search no longer stops it. **Code only.**
- **Cache lookup:** ignores leftover partial files. **Code only.**
- **Mute:** applied to the audio at startup. **Code only.**
- **Song switching:** the title, cover and theme change at once, with the heavy work done after. **Checked in app** on the old base (under 0.3 s).

### Visual
- **Dialogs:** solid instead of see-through, with a dimmed backdrop and click-outside to cancel. Upstream's password field is kept. **Checked in app.**
- **Popups:** menus, dropdowns, the Create popover, the glass menu and search history are opaque and rounded through one owner. There are no see-through windows left. **Checked in app** for the Create popover.
- **Upstream windows converted:** the update dialog and mini-player are now opaque rounded windows. **Checked in app** for the update dialog.
- **Page corners:** no longer leak past the rounded content card.
- **Backdrop:** theme and backdrop follow the track as it settles, with a faster crossfade and darkening for pale covers.
- **Corner radii:** icon buttons, scrollbars and the table header are fixed.
- **Accent colour:** the hero play button, links and the popover badge follow the theme accent instead of a fixed green.
- **Video box:** rounded corners.
- **Player bar:** its height is worked out from its parts (3.0.6's content overflowed its bar).

### Pages and window
- **Artist page:**
  - the Verified badge only shows for verified artists;
  - Singles cards find and play the right release;
  - the cached photo shows on revisit.
- **Home:** Podcasts and empty sections show a message instead of a blank page.
- **Settings search:** hides empty sections and shows "No settings match your search."
- **Lyrics:**
  - the offset sign is correct;
  - unsynced lines can't be clicked to seek;
  - a "Loading lyrics" state.
- **Fullscreen arrow keys:** keep working after clicking a slider.
- **Progress bar:** keyboard and wheel seek.
- **Navigation:** a slow page load no longer moves you away from where you are.
- **Window state:**
  - the window isn't saved as fullscreen;
  - tray restore keeps it maximized;
  - a second launch restores the window properly.
- **Unknown album year:** no longer shows "2025".

---

## Dropped, because upstream 3.0.6 already fixed them
- **Playback:** the EQ song length, the yt-dlp start-failure report, safe play-history saves, and the non-blocking audio stop.
- **Services:**
  - stale Spotify search results;
  - network timeouts (12 s in upstream);
  - the Discord huge-message freeze;
  - the "Listening" display;
  - Discord defaulting to on;
  - the Discord join-code limit (Listen Along was removed).
- **Theme:** the accent early-out, the gradient comma syntax, and the toggle geometry.
- **Pages:**
  - the lyrics header colours;
  - the EQ divider;
  - the EQ opening wipe;
  - "0 monthly listeners" in the banner;
  - same-name saved playlists;
  - the player bar cover size;
  - Prompted Playlist (removed upstream).

## Not added
- **Musixmatch lyrics from trntdweb.** That method pulls a hidden signing key out of Musixmatch's website code to get past their anti-scraping protection, so it won't be built. Musixmatch's official API with your own key is the option.

---

## Where songs and data live (all on your PC)
- **Audio:**
  - YouTube songs are downloaded in full by yt-dlp to `%LOCALAPPDATA%\MusicPlayer\MusicPlayer\cache\audio`, then played from there;
  - Jamendo streams;
  - Spotify only supplies song details;
  - up to 15 upcoming songs are downloaded ahead, and nothing deletes the cache.
- **Your data:**
  - playlists in SQLite (`moodify.db`);
  - play history and the saved library as JSON files;
  - listening stats in SQLite;
  - settings and tokens in the registry and the upstream secure token store;
  - Spotify matches in `spotify-matches.json`.
- **No cloud:** the app has no server of its own and uploads nothing. It only reads from Spotify, YouTube, iTunes, Deezer, MusicBrainz, the lyrics sites and Jamendo, and talks to Discord on your PC.

---

# What's left to do

## Next up
- **Re-check on 3.0.8 in the running app.** 3.0.7 centers and clamps the update dialog (kept instead of ours), and 3.0.8 fixes a search crash and slow cache writes. Check that playback, search and the Spotify import still behave.
- **Don't accept the in-app update.** The app offers newer stock versions at startup. Installing it replaces this build with stock upstream and drops our changes. Click "Later" until we port.

## Bugs found, not fixed yet

### Seen on screen
- **Pale track rows when nothing is playing.** Upstream's default background makes the rows light under white text. It's readable once a song plays. Check untouched 3.0.6 to see whether this comes from upstream or from our port, then fix it with a darker default background or adaptive darkening on the idle backdrop too.

### Found by reading the 3.0.6 code
- **Notification clicks pass a broken id.** Ids contain spaces and `|` and aren't quoted in the toast launch string, so Windows splits them. Encode the id.
- **Fake playback after a failed load.** If a song fails to load while paused, the next Play runs a silent fake clock. Retry the load, or show an error.
- **Stale queue state.** Replacing the queue leaves shuffle and history stale; the player clears them by hand. Fix it inside `PlaybackQueue::setQueue`.
- **Discord:**
  - it sends a start time of 0;
  - after an oversized message the reader stays out of step;
  - it publishes the song on track change even while paused.
- **Album search:** a stale result chain can still report "album failed".
- **Library:** saving a liked song ignores database errors, and removing a track touches the playlist after committing.
- **Tests:** there are no unit tests for the new Spotify import and library functions (`addTracks`, `setTrackArtwork`, `playlistCoverUrl`).

### Carried over from the first review (re-check on 3.0.6, upstream may have fixed some)
- **Audio cache:** it's never cleaned up, and there's no "clear cache" option (up to 15 songs are prefetched per play).
- **Artwork:** two albums with the same name share one cover.
- **Uninstaller:** it deletes its whole install folder, which is a problem if installed into an existing folder.
- **Settings:** some options may still not be wired up. Check crossfade, normalize, quality and language against 3.0.6.
- **Copy link:** it produces links that open nothing.
- **Labels:**
  - the Artists search row shows YouTube channel names;
  - "PUBLIC PLAYLIST" shows on local playlists;
  - imported songs have empty Album and Date added columns.
- **Track menu:** "Add to playlist" offers the playlist the song is already in.
- **Keyboard:** Tab can't reach the Settings toggles or track lists.
- **Spotify matching:** it sometimes picks a different version, for example an "Extended Mix". Reject matches whose length differs a lot from Spotify's.

## Your decisions
- **Leading silence.** Many YouTube audio files start with 0.4 to 0.9 s of silence, which is the gap you hear after Next. Trimming it would make songs start instantly, but it shifts seek positions and song lengths. Yes or no?
- **Musixmatch lyrics.** The trntdweb method won't be built. The option is Musixmatch's official developer API with your own key, as an extra lyrics source. Want it?

## Not checked in the running app yet (code-reviewed, build green)
- **Playback:** the ported playback fixes, other than basic play and sound: prefetch keys, ffmpeg failure, Jamendo, mute at startup, pause, Previous and seek.
- **Discord on 3.0.6:** reconnect and the watchdog. Discord itself was confirmed working on the old base.
- **Screens and controls:**
  - Settings search;
  - lyrics states;
  - the artist page fixes;
  - Home empty states;
  - fullscreen arrow keys;
  - progress bar keyboard and wheel seek.
- **Windows:** the mini-player and the update dialog as opaque rounded windows (the update dialog was seen once).

## Housekeeping (on the dev machine)
- **Worker copies:** remove them when done (`git worktree remove`): `.claude/worktrees/*`, `.claude/port/*`, `.claude/pristine`.
- **Start-menu shortcuts:** remove "Moodify Dev" and "Moodify Original", which were only used for testing.
- **Test copy of the program:** `build\MusicPlayer.exe` is a copy of `build\Moodify.exe`, kept only so the screen-control permission still works. Delete it when testing is done.
- **Test runs:** `tst_notifications` shows a "no Qt platform plugin" error when run in hidden-window mode, because that plugin isn't deployed in the build folder. Run tests with `ctest` and the normal plugin, or deploy the hidden-window (offscreen) plugin.

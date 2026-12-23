# QtTest unit tests. Run with `ctest --test-dir build` (or the single
# executables under build/). Every test links moodify_core, so shared
# sources (Track, Player, YtDlp, Theme, ...) are compiled once per
# configuration instead of once per test executable.
#
# No network, no display, no audio device required — each test exe uses a
# plain QCoreApplication (tst_dropdown opts into the offscreen platform).

find_package(Qt6 REQUIRED COMPONENTS Test)

# Test runtime deployment happens ONCE via moodify_core's POST_BUILD in
# the top-level CMakeLists (all test exes share the build root in our
# presets). Per-target copies raced each other under parallel Ninja
# builds ("Error copying file" failures in CI), so this is a no-op kept
# for the call sites below.
function(moodify_copy_test_runtime target)
endfunction()

# moodify_add_test(<name>
#     SOURCES <test sources...>
#     [LIBS <extra libraries...>]
#     [SQLITE]      copy the QSQLite driver next to the exe
#     [OFFSCREEN])  run with QT_QPA_PLATFORM=offscreen
function(moodify_add_test name)
    cmake_parse_arguments(ARG "SQLITE;OFFSCREEN" "" "SOURCES;LIBS" ${ARGN})
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "moodify_add_test(${name}) needs SOURCES")
    endif()

    qt_add_executable(tst_${name} ${ARG_SOURCES})
    target_link_libraries(tst_${name} PRIVATE moodify_core Qt6::Test ${ARG_LIBS})
    if(WIN32 AND TARGET moodify_deploy_test_runtime)
        add_dependencies(tst_${name} moodify_deploy_test_runtime)
    endif()
    moodify_apply_warning_options(tst_${name})
    moodify_copy_test_runtime(tst_${name})

    # SQLITE is kept as a marker argument for readability; the driver is
    # deployed once by moodify_core's POST_BUILD (see above).

    add_test(NAME ${name} COMMAND tst_${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 120)
    if(ARG_OFFSCREEN)
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endfunction()

# PlaybackQueue: shuffle bag, repeat, previous-history, removal remapping.
moodify_add_test(playbackqueue SOURCES tst_playbackqueue.cpp)

# PlayHistoryStore: JSON (de)serialization + file round-trip.
moodify_add_test(playhistory SOURCES tst_playhistory.cpp)

# LocalLibrary: playlists/folders/likes in a temporary SQLite database.
moodify_add_test(locallibrary SOURCES tst_locallibrary.cpp SQLITE)

# SecureTokenStore: DPAPI round-trip, legacy plaintext migration.
moodify_add_test(securetokenstore SOURCES tst_securetokenstore.cpp)

# DiscordBotClient: request building and track payloads for the voice bot.
moodify_add_test(discordbotclient SOURCES tst_discordbotclient.cpp)

# NotificationService: dedup/read-state/persistence against QSettings
# (no network: refresh() with a null network manager is a no-op).
moodify_add_test(notifications SOURCES tst_notifications.cpp)

# UserProfile: persistent local profile JSON + avatar PNG round-trip.
moodify_add_test(userprofile SOURCES tst_userprofile.cpp)

# ListeningStats: qualified-play top tracks/artists over a temp SQLite DB.
moodify_add_test(listeningstats SOURCES tst_listeningstats.cpp SQLITE)

# YtDlp quality mapping: pure format-selector strings per settings index.
moodify_add_test(ytdlpquality SOURCES tst_ytdlpquality.cpp)

# SpotifyDownloader official-track matching: pure title/artist/length
# checks and yt-dlp --print parsing (no network).
moodify_add_test(spotifydownloader SOURCES tst_spotifydownloader.cpp)

# Search JSON parsing: the pure YtDlp::parseSearchJson behind the
# off-thread search path — canned yt-dlp payloads, invalid input,
# concurrent parses from pool threads, empty-search cancellation.
moodify_add_test(searchparse SOURCES tst_searchparse.cpp)

# Lyrics precise matching: pure scoring statics on LyricsClient
# (no network — a null network manager is fine, fetch() is not called).
moodify_add_test(lyrics SOURCES tst_lyrics.cpp)

# Local file import: filename parsing, folder scan, .m3u round-trip.
moodify_add_test(localimport SOURCES tst_localimport.cpp)

# Search-bar dropdown: focus/click shows history, typing lands in
# the bar and keeps the popup up with matching history (remote
# suggestion rows are covered by the pure payload-parser test), click
# toggles, Escape dismisses for the exact text. Widget-level (QTest
# synthetic events, offscreen platform — no OS cursor needed).
moodify_add_test(dropdown SOURCES tst_dropdown.cpp OFFSCREEN)

# Download-cache cycle: pure helpers behind the 800 MiB cap and the
# clear-when-everything-played restart (YtDlp::notePlayed).
moodify_add_test(cachecycle SOURCES tst_cachecycle.cpp)

# Seeded parser fuzzing: malformed/random bytes through the search,
# play-history and cache-parsing entry points.
moodify_add_test(fuzz SOURCES tst_fuzz.cpp)

# DspEngine: the audio thread keeps the sink fed while the UI thread is
# blocked (resize drags), and reports end of stream. Needs ffmpeg and an
# audio output device; skips without them.
moodify_add_test(dspengine SOURCES tst_dspengine.cpp)

# SpotifyTrackResolver match cache: forget, rejected ids, duration check,
# old-format file compatibility (AppData redirected via test mode).
moodify_add_test(spotifymatches SOURCES tst_spotifymatches.cpp)

# Artist page data: Deezer artist/top/albums parsing and Wikipedia page pick.
moodify_add_test(deezerartist SOURCES tst_deezerartist.cpp)

# Search page Artists row: channel-name cleaning and artist derivation.
moodify_add_test(searchartists SOURCES tst_searchartists.cpp)

# ToggleSwitch keyboard focus: Tab reaches every visible toggle in
# visual order inside a Settings-style scrolled column (offscreen).
moodify_add_test(toggletab SOURCES tst_toggletab.cpp OFFSCREEN)

# AppContext injection seam: migrated pages render data from injected
# LocalLibrary/UserProfile instances (temp DB/profile; the remaining
# bundle entries are the singletons under QStandardPaths test mode).
moodify_add_test(appcontext SOURCES tst_appcontext.cpp OFFSCREEN SQLITE)

# Radio seeding + Play Next queue insertion (pure builders/queue logic).
moodify_add_test(radio SOURCES tst_radio.cpp)

# Downloads store + manager bookkeeping on a temp library DB.
moodify_add_test(downloads SOURCES tst_downloads.cpp SQLITE)

# Podcast RSS parsing + subscription/episode persistence (temp DB).
moodify_add_test(podcasts SOURCES tst_podcasts.cpp SQLITE)

# Release Radar feed filtering/ordering (pure builder).
moodify_add_test(releaseradar SOURCES tst_releaseradar.cpp)

# Personal mixes, smart-playlist rules, taste store, Wrapped aggregation.
moodify_add_test(personalization SOURCES tst_personalization.cpp SQLITE)

# Backup zip round-trip (stored archive, manifest checksums, staged
# restore into test-mode app data) + playlist share codec.
moodify_add_test(backup SOURCES tst_backup.cpp SQLITE)

# DJ session sets/intros, DJ lines, and audio-feature analysis (pure logic).
moodify_add_test(ai SOURCES tst_ai.cpp)

# Cloud AI (Groq) response/DJ/rerank parsing (pure logic, no network).
moodify_add_test(aiclient SOURCES tst_aiclient.cpp)

# Theme font scale / high contrast, shortcut persistence, accessible
# names on the player bar (offscreen widget construction).
moodify_add_test(accessibility SOURCES tst_accessibility.cpp OFFSCREEN SQLITE)

# DJ session smoke test: real MainWindow, seeded stats/library, DJ
# button click -> intro + hard-reset behavior (offscreen).
moodify_add_test(djsession SOURCES tst_djsession.cpp OFFSCREEN SQLITE)
# The smoke test asserts DJ session behavior via status text; keep it
# hermetic by disabling OS-voice synthesis (loading Debug speech/media
# plugins under OpenCppCoverage fastfails the coverage job).
set_tests_properties(djsession PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;MOODIFY_DISABLE_TTS=1")

# Local tag editing round-trips (ID3v2 / FLAC fixtures built in-test).
moodify_add_test(tags SOURCES tst_tags.cpp)

# Stream-first resolution (hybrid): pure `yt-dlp -g` output parsing
# behind the progressive-stream playback path.
moodify_add_test(streamfirst SOURCES tst_streamfirst.cpp)

# ArchModuleManager (.arch JS modules, Android parity): a JS module in
# the modules dir loads and answers getLyrics end to end. Vacuous pass
# when the build disabled arch modules (Qt Qml unavailable).
moodify_add_test(archmodules SOURCES tst_archmodules.cpp)

# Radio Browser stations: pure payload -> Track mapping (no network).
moodify_add_test(radiobrowser SOURCES tst_radiobrowser.cpp)

# Discord OAuth callback handling: strict scheme/path/state checks, error
# text capping and Application ID validation (no network, no registry).
moodify_add_test(discordauth SOURCES tst_discordauth.cpp)

# Updater-managed tool copies: %LOCALAPPDATA%\Moodify\tools wins in both
# the yt-dlp and FFmpeg resolvers (env/PATH/legacy copies stay behind it).
moodify_add_test(bundledtools SOURCES tst_bundledtools.cpp)

# Library sidebar and side panels in the real MainWindow (offscreen).
moodify_add_test(librarysidebar SOURCES tst_librarysidebar.cpp OFFSCREEN SQLITE)

# The Discord bot is reachable in developer mode only (real Settings and menus).
moodify_add_test(developermode SOURCES tst_developermode.cpp OFFSCREEN SQLITE)

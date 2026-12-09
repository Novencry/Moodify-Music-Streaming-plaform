# QtTest unit tests. Run with `ctest --test-dir build` (or the single
# executables under build/). Every test links moodify_core, so shared
# sources (Track, Player, YtDlp, Theme, ...) are compiled once per
# configuration instead of once per test executable.
#
# No network, no display, no audio device required — each test exe uses a
# plain QCoreApplication (tst_dropdown opts into the offscreen platform).

find_package(Qt6 REQUIRED COMPONENTS Test)

# Test executables need their Qt DLLs beside them (windeployqt only runs
# for MusicPlayer, which does not use QtTest). Copy the runtime next to
# each test exe on Windows so `ctest` and manual runs work from any
# build tree, including CI.
function(moodify_copy_test_runtime target)
    if(WIN32)
        foreach(_lib IN ITEMS
                Qt6::Core Qt6::Gui Qt6::Test Qt6::Widgets
                Qt6::Network Qt6::Svg Qt6::Sql Qt6::Multimedia Qt6::TextToSpeech)
            if(TARGET ${_lib})
                add_custom_command(TARGET ${target} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                            $<TARGET_FILE:${_lib}> $<TARGET_FILE_DIR:${target}>
                    COMMENT "Deploying ${_lib} next to ${target}")
            endif()
        endforeach()
        # Widget tests run headless via QT_QPA_PLATFORM=offscreen; the
        # plugin must sit in platforms/ next to the test exe (the app's
        # windeployqt only ships qwindows).
        if(TARGET Qt6::QOffscreenIntegrationPlugin)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>/platforms
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        $<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin>
                        $<TARGET_FILE_DIR:${target}>/platforms
                COMMENT "Deploying qoffscreen platform plugin next to ${target}")
        endif()
    endif()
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
    moodify_apply_warning_options(tst_${name})
    moodify_copy_test_runtime(tst_${name})

    if(ARG_SQLITE AND WIN32 AND TARGET Qt6::QSQLiteDriverPlugin)
        add_custom_command(TARGET tst_${name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                    $<TARGET_FILE_DIR:tst_${name}>/sqldrivers
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:Qt6::QSQLiteDriverPlugin>
                    $<TARGET_FILE_DIR:tst_${name}>/sqldrivers/
            COMMENT "Deploying QSQLite driver next to tst_${name}")
    endif()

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

# NotificationService: dedup/read-state/persistence against QSettings
# (no network: refresh() with a null network manager is a no-op).
moodify_add_test(notifications SOURCES tst_notifications.cpp)

# UserProfile: persistent local profile JSON + avatar PNG round-trip.
moodify_add_test(userprofile SOURCES tst_userprofile.cpp)

# ListeningStats: qualified-play top tracks/artists over a temp SQLite DB.
moodify_add_test(listeningstats SOURCES tst_listeningstats.cpp SQLITE)

# YtDlp quality mapping: pure format-selector strings per settings index.
moodify_add_test(ytdlpquality SOURCES tst_ytdlpquality.cpp)

# Search JSON parsing: the pure YtDlp::parseSearchJson behind the
# off-thread search path — canned yt-dlp payloads, invalid input,
# concurrent parses from pool threads, empty-search cancellation.
moodify_add_test(searchparse SOURCES tst_searchparse.cpp)

# Lyrics precise matching: pure scoring statics on LyricsClient
# (no network — a null network manager is fine, fetch() is not called).
moodify_add_test(lyrics SOURCES tst_lyrics.cpp)

# Local file import: filename parsing, folder scan, .m3u round-trip.
moodify_add_test(localimport SOURCES tst_localimport.cpp)

# Search-bar history dropdown: focus/click shows it, typing lands in
# the bar and closes it, click toggles, Escape closes. Widget-level
# (QTest synthetic events, offscreen platform — no OS cursor needed).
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

# QtTest unit tests. Run with `ctest --test-dir build` (or the single
# executables under build/). These cover the pure logic that used to be
# buried inside PlayerController/LocalLibrary singletons: queue/shuffle/
# repeat index arithmetic, play-history JSON, the SQLite local library,
# and DPAPI-protected token storage. No network, no display, no audio
# device required — each test exe uses a plain QCoreApplication.

find_package(Qt6 REQUIRED COMPONENTS Test)

# Test executables need their Qt DLLs beside them (windeployqt only runs
# for MusicPlayer, which does not use QtTest). Copy the runtime next to
# each test exe on Windows so `ctest` and manual runs work from any
# build tree, including CI.
function(moodify_copy_test_runtime target)
    if(WIN32)
        foreach(_lib IN ITEMS Qt6::Core Qt6::Gui Qt6::Test Qt6::Sql)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        $<TARGET_FILE:${_lib}> $<TARGET_FILE_DIR:${target}>
                COMMENT "Deploying ${_lib} next to ${target}")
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

# PlaybackQueue: shuffle bag, repeat, previous-history, removal remapping.
qt_add_executable(tst_playbackqueue
    tst_playbackqueue.cpp
    ${CMAKE_SOURCE_DIR}/src/player/PlaybackQueue.cpp
    ${CMAKE_SOURCE_DIR}/src/player/PlaybackQueue.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_playbackqueue PRIVATE
    ${CMAKE_SOURCE_DIR}/src/player ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_playbackqueue PRIVATE Qt6::Test Qt6::Gui)
moodify_apply_warning_options(tst_playbackqueue)
moodify_copy_test_runtime(tst_playbackqueue)
add_test(NAME playbackqueue COMMAND tst_playbackqueue)

# PlayHistoryStore: JSON (de)serialization + file round-trip.
qt_add_executable(tst_playhistory
    tst_playhistory.cpp
    ${CMAKE_SOURCE_DIR}/src/player/PlayHistoryStore.cpp
    ${CMAKE_SOURCE_DIR}/src/player/PlayHistoryStore.h
    ${CMAKE_SOURCE_DIR}/src/player/PlaybackSessionStore.cpp
    ${CMAKE_SOURCE_DIR}/src/player/PlaybackSessionStore.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_playhistory PRIVATE
    ${CMAKE_SOURCE_DIR}/src/player ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_playhistory PRIVATE Qt6::Test Qt6::Gui)
moodify_apply_warning_options(tst_playhistory)
moodify_copy_test_runtime(tst_playhistory)
add_test(NAME playhistory COMMAND tst_playhistory)

# LocalLibrary: playlists/folders/likes in a temporary SQLite database.
qt_add_executable(tst_locallibrary
    tst_locallibrary.cpp
    ${CMAKE_SOURCE_DIR}/src/services/LocalLibrary.cpp
    ${CMAKE_SOURCE_DIR}/src/services/LocalLibrary.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_locallibrary PRIVATE
    ${CMAKE_SOURCE_DIR}/src/services ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_locallibrary PRIVATE Qt6::Test Qt6::Gui Qt6::Sql)
moodify_apply_warning_options(tst_locallibrary)
moodify_copy_test_runtime(tst_locallibrary)
if(WIN32 AND TARGET Qt6::QSQLiteDriverPlugin)
    add_custom_command(TARGET tst_locallibrary POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:tst_locallibrary>/sqldrivers
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt6::QSQLiteDriverPlugin>
                $<TARGET_FILE_DIR:tst_locallibrary>/sqldrivers/
        COMMENT "Deploying QSQLite driver next to tst_locallibrary")
endif()
add_test(NAME locallibrary COMMAND tst_locallibrary)

# SecureTokenStore: DPAPI round-trip, legacy plaintext migration.
qt_add_executable(tst_securetokenstore
    tst_securetokenstore.cpp
    ${CMAKE_SOURCE_DIR}/src/services/SecureTokenStore.cpp
    ${CMAKE_SOURCE_DIR}/src/services/SecureTokenStore.h
)
target_include_directories(tst_securetokenstore PRIVATE ${CMAKE_SOURCE_DIR}/src/services)
target_link_libraries(tst_securetokenstore PRIVATE Qt6::Test Qt6::Core)
moodify_apply_warning_options(tst_securetokenstore)
if(WIN32)
    target_link_libraries(tst_securetokenstore PRIVATE Crypt32)
endif()
moodify_copy_test_runtime(tst_securetokenstore)
add_test(NAME securetokenstore COMMAND tst_securetokenstore)

# NotificationService: dedup/read-state/persistence against QSettings
# (no network: refresh() with a null network manager is a no-op).
qt_add_executable(tst_notifications
    tst_notifications.cpp
    ${CMAKE_SOURCE_DIR}/src/services/NotificationService.cpp
    ${CMAKE_SOURCE_DIR}/src/services/NotificationService.h
    ${CMAKE_SOURCE_DIR}/src/data/SavedLibrary.cpp
    ${CMAKE_SOURCE_DIR}/src/data/SavedLibrary.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_notifications PRIVATE
    ${CMAKE_SOURCE_DIR}/src/services ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_notifications PRIVATE Qt6::Test Qt6::Core Qt6::Gui Qt6::Network)
moodify_apply_warning_options(tst_notifications)
moodify_copy_test_runtime(tst_notifications)
add_test(NAME notifications COMMAND tst_notifications)

# UserProfile: persistent local profile JSON + avatar PNG round-trip.
qt_add_executable(tst_userprofile
    tst_userprofile.cpp
    ${CMAKE_SOURCE_DIR}/src/services/UserProfile.cpp
    ${CMAKE_SOURCE_DIR}/src/services/UserProfile.h
)
target_include_directories(tst_userprofile PRIVATE ${CMAKE_SOURCE_DIR}/src/services)
target_link_libraries(tst_userprofile PRIVATE Qt6::Test Qt6::Gui)
moodify_apply_warning_options(tst_userprofile)
moodify_copy_test_runtime(tst_userprofile)
add_test(NAME userprofile COMMAND tst_userprofile)

# ListeningStats: qualified-play top tracks/artists over a temp SQLite DB.
qt_add_executable(tst_listeningstats
    tst_listeningstats.cpp
    ${CMAKE_SOURCE_DIR}/src/services/ListeningStats.cpp
    ${CMAKE_SOURCE_DIR}/src/services/ListeningStats.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
    ${CMAKE_SOURCE_DIR}/src/data/TrackRegistry.cpp
    ${CMAKE_SOURCE_DIR}/src/data/TrackRegistry.h
)
target_include_directories(tst_listeningstats PRIVATE
    ${CMAKE_SOURCE_DIR}/src/services ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_listeningstats PRIVATE Qt6::Test Qt6::Gui Qt6::Sql)
moodify_apply_warning_options(tst_listeningstats)
moodify_copy_test_runtime(tst_listeningstats)
if(WIN32 AND TARGET Qt6::QSQLiteDriverPlugin)
    add_custom_command(TARGET tst_listeningstats POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:tst_listeningstats>/sqldrivers
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt6::QSQLiteDriverPlugin>
                $<TARGET_FILE_DIR:tst_listeningstats>/sqldrivers/
        COMMENT "Deploying QSQLite driver next to tst_listeningstats")
endif()
add_test(NAME listeningstats COMMAND tst_listeningstats)

# YtDlp quality mapping: pure format-selector strings per settings index.
# (YtDlp.cpp needs Player.cpp for disablePowerThrottlingForProcess, as in
# MusicPlayerSelfTest.)
qt_add_executable(tst_ytdlpquality
    tst_ytdlpquality.cpp
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.cpp
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.h
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.cpp
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_ytdlpquality PRIVATE
    ${CMAKE_SOURCE_DIR}/src/player ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_ytdlpquality PRIVATE Qt6::Test Qt6::Gui Qt6::Multimedia Qt6::Network)
moodify_apply_warning_options(tst_ytdlpquality)
moodify_copy_test_runtime(tst_ytdlpquality)
add_test(NAME ytdlpquality COMMAND tst_ytdlpquality)

# Search JSON parsing: the pure YtDlp::parseSearchJson behind the
# off-thread search path — canned yt-dlp payloads, invalid input,
# concurrent parses from pool threads, empty-search cancellation.
qt_add_executable(tst_searchparse
    tst_searchparse.cpp
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.cpp
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.h
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.cpp
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_searchparse PRIVATE
    ${CMAKE_SOURCE_DIR}/src/player ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_searchparse PRIVATE Qt6::Test Qt6::Gui Qt6::Multimedia Qt6::Network)
moodify_apply_warning_options(tst_searchparse)
moodify_copy_test_runtime(tst_searchparse)
add_test(NAME searchparse COMMAND tst_searchparse)

# Lyrics precise matching: pure scoring statics on LyricsClient
# (no network — a null network manager is fine, fetch() is not called).
qt_add_executable(tst_lyrics
    tst_lyrics.cpp
    ${CMAKE_SOURCE_DIR}/src/services/LyricsClient.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
)
target_include_directories(tst_lyrics PRIVATE
    ${CMAKE_SOURCE_DIR}/src/services ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_lyrics PRIVATE Qt6::Test Qt6::Core Qt6::Gui Qt6::Network)
moodify_apply_warning_options(tst_lyrics)
moodify_copy_test_runtime(tst_lyrics)
add_test(NAME lyrics COMMAND tst_lyrics)

# Local file import: filename parsing, folder scan, .m3u round-trip.
qt_add_executable(tst_localimport
    tst_localimport.cpp
    ${CMAKE_SOURCE_DIR}/src/services/LocalFileImporter.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
)
target_include_directories(tst_localimport PRIVATE
    ${CMAKE_SOURCE_DIR}/src/services ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_localimport PRIVATE Qt6::Test Qt6::Core Qt6::Gui)
moodify_apply_warning_options(tst_localimport)
moodify_copy_test_runtime(tst_localimport)
add_test(NAME localimport COMMAND tst_localimport)

# Search-bar history dropdown: focus/click shows it, typing lands in
# the bar and closes it, click toggles, Escape closes. Widget-level
# (QTest synthetic events, offscreen platform — no OS cursor needed).
qt_add_executable(tst_dropdown
    tst_dropdown.cpp
    ${CMAKE_SOURCE_DIR}/src/services/CountryChartsManager.cpp
    ${CMAKE_SOURCE_DIR}/src/services/CountryChartsManager.h
    ${CMAKE_SOURCE_DIR}/src/theme/Theme.cpp
    ${CMAKE_SOURCE_DIR}/src/theme/Theme.h
    ${CMAKE_SOURCE_DIR}/src/services/ArtworkCache.cpp
    ${CMAKE_SOURCE_DIR}/src/services/ArtworkCache.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_dropdown PRIVATE
    ${CMAKE_SOURCE_DIR}/src/services ${CMAKE_SOURCE_DIR}/src/theme
    ${CMAKE_SOURCE_DIR}/src/data ${CMAKE_SOURCE_DIR}/src/widgets)
target_link_libraries(tst_dropdown PRIVATE Qt6::Test Qt6::Widgets Qt6::Gui Qt6::Network Qt6::Svg)
moodify_apply_warning_options(tst_dropdown)
moodify_copy_test_runtime(tst_dropdown)
add_test(NAME dropdown COMMAND tst_dropdown)
set_tests_properties(dropdown PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

# Download-cache cycle: pure helpers behind the 800 MiB cap and the
# clear-when-everything-played restart (YtDlp::notePlayed).
qt_add_executable(tst_cachecycle
    tst_cachecycle.cpp
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.cpp
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.h
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.cpp
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_cachecycle PRIVATE
    ${CMAKE_SOURCE_DIR}/src/player ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_cachecycle PRIVATE Qt6::Test Qt6::Gui Qt6::Multimedia Qt6::Network)
moodify_apply_warning_options(tst_cachecycle)
moodify_copy_test_runtime(tst_cachecycle)
add_test(NAME cachecycle COMMAND tst_cachecycle)

# DspEngine: the audio thread keeps the sink fed while the UI thread is
# blocked (resize drags), and reports end of stream. Needs ffmpeg and an
# audio output device; skips without them.
qt_add_executable(tst_dspengine
    tst_dspengine.cpp
    ${CMAKE_SOURCE_DIR}/src/player/Player.cpp
    ${CMAKE_SOURCE_DIR}/src/player/Player.h
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_dspengine PRIVATE
    ${CMAKE_SOURCE_DIR}/src/player ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_dspengine PRIVATE Qt6::Test Qt6::Gui Qt6::Multimedia)
moodify_apply_warning_options(tst_dspengine)
moodify_copy_test_runtime(tst_dspengine)
add_test(NAME dspengine COMMAND tst_dspengine)
set_tests_properties(dspengine PROPERTIES TIMEOUT 120)

# SpotifyTrackResolver match cache: forget, rejected ids, duration check,
# old-format file compatibility (AppData redirected via test mode).
qt_add_executable(tst_spotifymatches
    tst_spotifymatches.cpp
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.cpp
    ${CMAKE_SOURCE_DIR}/src/player/SpotifyTrackResolver.h
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.cpp
    ${CMAKE_SOURCE_DIR}/src/player/YtDlp.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/player/DspEngine.h
    ${CMAKE_SOURCE_DIR}/src/player/Player.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_spotifymatches PRIVATE
    ${CMAKE_SOURCE_DIR}/src/player ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_spotifymatches PRIVATE Qt6::Test Qt6::Gui Qt6::Multimedia Qt6::Network)
moodify_apply_warning_options(tst_spotifymatches)
moodify_copy_test_runtime(tst_spotifymatches)
add_test(NAME spotifymatches COMMAND tst_spotifymatches)

# Search page Artists row: channel-name cleaning and artist derivation.
qt_add_executable(tst_searchartists
    tst_searchartists.cpp
    ${CMAKE_SOURCE_DIR}/src/pages/SearchArtists.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_searchartists PRIVATE
    ${CMAKE_SOURCE_DIR}/src/pages ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_searchartists PRIVATE Qt6::Test Qt6::Gui)
moodify_apply_warning_options(tst_searchartists)
moodify_copy_test_runtime(tst_searchartists)
add_test(NAME searchartists COMMAND tst_searchartists)

# ToggleSwitch keyboard focus: Tab reaches every visible toggle in
# visual order inside a Settings-style scrolled column (offscreen).
qt_add_executable(tst_toggletab
    tst_toggletab.cpp
    ${CMAKE_SOURCE_DIR}/src/widgets/ToggleSwitch.cpp
    ${CMAKE_SOURCE_DIR}/src/widgets/ToggleSwitch.h
    ${CMAKE_SOURCE_DIR}/src/theme/Theme.cpp
    ${CMAKE_SOURCE_DIR}/src/theme/Theme.h
    ${CMAKE_SOURCE_DIR}/src/services/ArtworkCache.cpp
    ${CMAKE_SOURCE_DIR}/src/services/ArtworkCache.h
    ${CMAKE_SOURCE_DIR}/src/data/Track.cpp
    ${CMAKE_SOURCE_DIR}/src/data/Track.h
)
target_include_directories(tst_toggletab PRIVATE
    ${CMAKE_SOURCE_DIR}/src/widgets ${CMAKE_SOURCE_DIR}/src/theme
    ${CMAKE_SOURCE_DIR}/src/services ${CMAKE_SOURCE_DIR}/src/data)
target_link_libraries(tst_toggletab PRIVATE Qt6::Test Qt6::Widgets Qt6::Gui Qt6::Network Qt6::Svg)
moodify_apply_warning_options(tst_toggletab)
moodify_copy_test_runtime(tst_toggletab)
add_test(NAME toggletab COMMAND tst_toggletab)
set_tests_properties(toggletab PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

set_tests_properties(playbackqueue playhistory locallibrary securetokenstore notifications
    PROPERTIES TIMEOUT 120)
set_tests_properties(userprofile listeningstats ytdlpquality lyrics localimport searchparse
    cachecycle spotifymatches searchartists
    PROPERTIES TIMEOUT 120)

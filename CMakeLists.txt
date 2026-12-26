cmake_minimum_required(VERSION 3.21)
project(MusicPlayer VERSION 3.7.1 LANGUAGES CXX)

# Default to Release so a bare `cmake -S . -B build` is never an
# unoptimized accidental build.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# CTest defines BUILD_TESTING and calls enable_testing() for us.
include(CTest)

# ArchModuleManager (.arch JS modules: lyrics/search/stream providers,
# Android parity). Backend instantiates it and LyricsClient consults it
# first. ON by default but auto-detected: when the Qt install lacks the
# Qml module the build falls back to no-arch-modules with a warning,
# never an error (same pattern as MOODIFY_TTS below).
option(MOODIFY_ARCH_MODULES "Build ArchModuleManager (needs Qt Qml; auto-disabled when Qml is unavailable)" ON)
option(MOODIFY_BUILD_TESTS "Build the QtTest unit tests in tests/" ${BUILD_TESTING})
option(MOODIFY_USE_COMPILER_CACHE "Use sccache/ccache when available" OFF)
# DJ narration via Qt TextToSpeech (OS speech engines). ON by default but
# auto-detected: when the Qt install lacks the TextToSpeech module the
# build falls back to text-only DJ lines with a warning, never an error.
option(MOODIFY_TTS "Enable spoken DJ narration when Qt TextToSpeech is available" ON)
# Always-on anonymous diagnostics endpoint (crash/performance reports).
# Empty = reports queue locally in <app-data>/diagnostics-outbox and are
# sent once an endpoint is configured (this, the
# MOODIFY_DIAGNOSTICS_ENDPOINT env var, or moodify/diagnostics/endpoint).
set(MOODIFY_DIAGNOSTICS_URL "" CACHE STRING "Diagnostics report endpoint URL (empty = queue locally)")
# Optional shared secret baked alongside the diagnostics URL: sent as a
# Bearer header so the receiving shim (e.g. worker/ Cloudflare Worker
# filing GitHub issues) can reject strangers. Extractable from the
# binary like the Groq key; treat as a shared, rotatable secret.
set(MOODIFY_DIAGNOSTICS_TOKEN "" CACHE STRING "Diagnostics endpoint shared secret (Bearer header)")
# Optional baked-in Groq API key for release builds. WARNING: a key
# compiled into the shipped binary is extractable by anyone with the
# installer, so this must be a dedicated shared/free-tier key whose
# quota may be burned by third parties; never a private personal key.
# Empty (default) = Groq works only with a user-supplied key from
# Settings. A user's own Settings key always overrides the baked one.
set(MOODIFY_GROQ_API_KEY "" CACHE STRING "Baked-in Groq API key for release builds (shared key; extractable from binary)")

if(MOODIFY_USE_COMPILER_CACHE)
    find_program(MOODIFY_COMPILER_CACHE NAMES sccache ccache)
    if(MOODIFY_COMPILER_CACHE)
        message(STATUS "Using compiler cache: ${MOODIFY_COMPILER_CACHE}")
        set(CMAKE_CXX_COMPILER_LAUNCHER "${MOODIFY_COMPILER_CACHE}")
        set(CMAKE_C_COMPILER_LAUNCHER "${MOODIFY_COMPILER_CACHE}")
    else()
        message(STATUS "MOODIFY_USE_COMPILER_CACHE is ON but sccache/ccache was not found")
    endif()
endif()

# Warnings are errors: a deprecation (C4996) must fail the build, not slip
# into a release. Applied to every target in this project.
function(moodify_apply_warning_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /W3 /WX /permissive-)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    endif()
endfunction()

# Link-time optimization: ask CMake whether IPO/LTO works for this
# compiler and, if so, enable it config-agnostically (the plain
# INTERPROCEDURAL_OPTIMIZATION property applies to Release,
# RelWithDebInfo and MinSizeRel alike) instead of hand-rolling
# CMAKE_BUILD_TYPE checks.
include(CheckIPOSupported)
check_ipo_supported(RESULT MOODIFY_IPO_SUPPORTED OUTPUT MOODIFY_IPO_ERROR)
function(moodify_enable_ipo target)
    if(MOODIFY_IPO_SUPPORTED)
        set_target_properties(${target} PROPERTIES INTERPROCEDURAL_OPTIMIZATION TRUE)
    endif()
endfunction()

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Multimedia Network Svg Sql LinguistTools)
if(MOODIFY_TTS)
    find_package(Qt6 COMPONENTS TextToSpeech QUIET)
find_package(Qt6 COMPONENTS WebSockets QUIET)
if(Qt6WebSockets_FOUND)
    message(STATUS "Qt WebSockets found: Together sessions enabled")
endif()
    if(NOT Qt6TextToSpeech_FOUND)
        message(WARNING "MOODIFY_TTS is ON but the Qt TextToSpeech module was not found; "
                        "DJ narration will be text-only. Install it with: "
                        "aqt install-qt windows desktop <version> win64_msvc2022_64 -m qtspeech")
    endif()
endif()
if(MOODIFY_ARCH_MODULES)
    find_package(Qt6 COMPONENTS Qml QUIET)
    if(NOT Qt6Qml_FOUND)
        message(WARNING "MOODIFY_ARCH_MODULES is ON but the Qt6 Qml module was not found; "
                        "ArchModuleManager (.arch JS modules) disabled for this build. "
                        "Install it with: aqt install-qt windows desktop <version> win64_msvc2022_64")
        set(MOODIFY_ARCH_MODULES OFF)
    endif()
endif()
qt_standard_project_setup()

set_source_files_properties(assets/icons/appicon.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/m.ico")

# ---------------------------------------------------------------------------
# moodify_core: every translation unit except main(). The app, the self-test
# and the unit tests all link this one static library, so a source is compiled
# once per configuration instead of once per executable.
# ---------------------------------------------------------------------------
add_library(moodify_core STATIC
    # Application shell
    src/app/Backend.cpp
    src/app/Backend.h
    src/app/AppContext.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/app/MainWindow_navigation.cpp
    src/app/MainWindow_window.cpp
    src/app/IntroSplash.cpp
    src/app/IntroSplash.h

    # Data model & navigation
    src/data/Navigation.cpp
    src/data/Navigation.h
    src/data/SampleData.cpp
    src/data/SampleData.h
    src/data/Track.h
    src/data/Track.cpp
    src/data/SavedLibrary.cpp
    src/data/SavedLibrary.h
    src/data/TrackRegistry.cpp
    src/data/TrackRegistry.h

    # Theme (split: palette/motion, stylesheet, inline SVG icons, artwork)
    src/theme/Theme.cpp
    src/theme/Theme.h
    src/theme/Theme_p.h
    src/theme/Theme_artwork.cpp
    src/theme/Theme_icons.cpp
    src/theme/Theme_minimal.cpp
    src/theme/Theme_style.cpp

    # Reusable widgets
    src/widgets/AvatarWidget.cpp
    src/widgets/AvatarWidget.h
    src/widgets/BarsLoader.cpp
    src/widgets/BarsLoader.h
    src/widgets/CandleLoader.cpp
    src/widgets/CandleLoader.h
    src/widgets/BrowseTile.cpp
    src/widgets/BrowseTile.h
    src/widgets/CardActions.h
    src/widgets/CardFactory.h
    src/widgets/CardKeyboard.h
    src/widgets/MnemonicText.h
    src/widgets/CoverWidget.cpp
    src/widgets/CoverWidget.h
    src/widgets/MediaCardWidget.cpp
    src/widgets/MediaCardWidget.h
    src/widgets/MiniPlayer.cpp
    src/widgets/MiniPlayer.h
    src/widgets/LocalTagDialog.cpp
    src/widgets/LocalTagDialog.h
    src/widgets/TogetherDialog.cpp
    src/widgets/TogetherDialog.h
    src/widgets/ModalDialog.cpp
    src/widgets/ModalDialog.h
    src/widgets/UpdateDialog.cpp
    src/widgets/UpdateDialog.h
    src/widgets/QuickPickCard.cpp
    src/widgets/QuickPickCard.h
    src/widgets/SegmentButton.h
    src/widgets/SegmentButton.cpp
    src/widgets/SegmentedTrack.h
    src/widgets/SegmentedTrack.cpp
    src/widgets/ToggleSwitch.cpp
    src/widgets/ToggleSwitch.h
    src/widgets/TrackDelegate.cpp
    src/widgets/TrackDelegate.h
    src/widgets/TrackMenu.cpp
    src/widgets/TrackMenu.h
    src/widgets/TrackRowWidget.cpp
    src/widgets/TrackRowWidget.h
    src/widgets/TrackTableModel.cpp
    src/widgets/TrackTableModel.h
    src/widgets/TrackTableView.cpp
    src/widgets/TrackTableView.h
    src/widgets/LyricsBackdrop.cpp
    src/widgets/LyricsBackdrop.h
    src/widgets/WaveLoader.cpp
    src/widgets/WaveLoader.h
    src/widgets/ElideLabel.h
    src/widgets/TwoLineText.h
    src/widgets/FlatMenu.h
    src/widgets/WrapLayout.h

    # Shell panels
    src/panels/LibraryOrder.cpp
    src/panels/LibraryOrder.h
    src/panels/ArtistAboutCard.cpp
    src/panels/ArtistAboutCard.h
    src/panels/LibrarySidebar.cpp
    src/panels/LibrarySidebar.h
    src/panels/LibrarySidebar_p.h
    src/panels/LibrarySidebar_actions.cpp
    src/panels/LibrarySidebar_library.cpp
    src/panels/NowPlayingPanel.cpp
    src/panels/NowPlayingPanel.h
    src/panels/PlayerBar.cpp
    src/panels/PlayerBar.h
    src/panels/TitleBar.cpp
    src/panels/TitleBar.h

    # Pages & dialogs
    src/pages/ArtistPage.cpp
    src/pages/ArtistPage.h
    src/pages/EqualizerPage.cpp
    src/pages/EqualizerPage.h
    src/pages/FullscreenPlayer.cpp
    src/pages/FullscreenPlayer.h
    src/pages/HomePage.cpp
    src/pages/HomePage.h
    src/pages/HomePage_recent.cpp
    src/pages/LyricsPage.cpp
    src/pages/LyricsPage.h
    src/pages/LyricsPage_p.h
    src/pages/LyricsPage_paint.cpp
    src/pages/LyricsPage_sync.cpp
    src/pages/PlaylistPage.cpp
    src/pages/PodcastsPage.cpp
    src/pages/PodcastsPage.h
    src/pages/PlaylistPage.h
    src/pages/ProfilePage.cpp
    src/pages/ProfilePage.h
    src/pages/SearchPage.cpp
    src/pages/SearchPage.h
    src/pages/SettingsPage.cpp
    src/pages/SettingsDiscordBot.cpp
    src/pages/SettingsPage.h
    src/pages/WrappedPage.cpp
    src/pages/WrappedPage.h

    # Playback & yt-dlp engine
    src/player/Player.cpp
    src/player/DspEngine.cpp
    src/player/DspEngine.h
    src/player/Player.h
    src/player/Player_p.h
    src/player/Player_audio.cpp
    src/player/Player_control.cpp
    src/player/Player_dsp.cpp
    src/player/Player_ffmpeg.cpp
    src/player/PlayerController.cpp
    src/player/PlayerController.h
    src/player/PlayerController_p.h
    src/player/PlayerController_autoplay.cpp
    src/player/PlayerController_radio.cpp
    src/player/RadioBuilder.cpp
    src/player/RadioBuilder.h
    src/player/PlayerController_persistence.cpp
    src/player/PlayerController_prefetch.cpp
    src/player/PlaybackQueue.cpp
    src/player/PlaybackQueue.h
    src/player/PlayHistoryStore.cpp
    src/player/PlayHistoryStore.h
    src/player/PlaybackSessionStore.cpp
    src/player/PlaybackSessionStore.h
    src/player/SpotifyTrackResolver.cpp
    src/player/SpotifyTrackResolver.h
    src/player/YtDlp.cpp
    src/player/YtDlp.h

    # Metadata, streaming, lyrics & desktop services
    src/services/AiClient.cpp
    src/services/AiClient.h
    src/services/AlbumClient.cpp
    src/services/AlbumClient.h
    src/services/BackupService.cpp
    src/services/BackupService.h
    src/services/PlaylistShare.cpp
    src/services/PlaylistShare.h
    src/services/ZipArchive.cpp
    src/services/ZipArchive.h
    src/services/ArtworkCache.cpp
    src/services/ArtworkCache.h
    src/services/AudioFeatures.cpp
    src/services/AudioFeatures.h
    src/services/CountryChartClient.cpp
    src/services/CountryChartClient.h
    src/services/CountryChartsManager.cpp
    src/services/CountryChartsManager.h
    src/services/DeezerAlbumClient.cpp
    src/services/DeezerAlbumClient.h
    src/services/DeezerArtistClient.cpp
    src/services/DeezerArtistClient.h
    src/services/DiscordRichPresence.cpp
    src/services/DiscordRichPresence.h
    src/services/TogetherClient.cpp
    src/services/TogetherClient.h
    src/services/TogetherSession.cpp
    src/services/TogetherSession.h
    src/services/DownloadManager.cpp
    src/services/DownloadManager.h
    src/services/DiagnosticsReporter.cpp
    src/services/DiagnosticsReporter.h
    src/services/DjNarration.cpp
    src/services/DjNarration.h
    src/services/JamendoClient.cpp
    src/services/JamendoClient.h
    src/services/RadioBrowserClient.cpp
    src/services/RadioBrowserClient.h
    src/services/LocalLibrary.cpp
    src/services/TagEditor.cpp
    src/services/TagEditor.h
    src/services/LocalLibrary.h
    src/services/MediaControls.cpp
    src/services/MediaControls.h
    src/services/LyricaClient.cpp
    src/services/UpdateChecker.cpp
    src/services/UpdateChecker.h
    src/services/UserProfile.cpp
    src/services/UserProfile.h
    src/services/LyricaClient.h
    src/services/ListeningStats.cpp
    src/services/ListeningStats.h
    src/services/MusicBrainzClient.cpp
    src/services/MusicBrainzClient.h
    src/services/LyricsClient.cpp
    src/services/LyricsClient.h
    src/services/LyricsClient_p.h
    src/services/LyricsClient_providers_a.cpp
    src/services/LyricsClient_providers_b.cpp
    src/services/LyricsClient_musixmatch.cpp
    src/services/MetadataClient.cpp
    src/services/MetadataClient.h
    src/services/LocalFileImporter.cpp
    src/services/LocalFileImporter.h
    src/services/DiscordBotClient.cpp
    src/services/DiscordBotClient.h
    src/services/DiscordBotSetup.cpp
    src/services/DiscordBotSetup.h
    src/player/LeadingSilence.cpp
    src/player/LeadingSilence.h
    src/services/BotInstaller.cpp
    src/services/BotInstaller.h
    src/services/DiscordRemote.cpp
    src/services/DiscordRemote.h
    src/services/NowPlayingSource.cpp
    src/services/NowPlayingSource.h
    src/services/ScrobbleClient.cpp
    src/services/ScrobbleClient.h
    src/services/ShortcutSettings.cpp
    src/services/ShortcutSettings.h
    src/services/NotificationService.cpp
    src/services/NotificationService.h
    src/services/ArtistCatalog.cpp
    src/services/ArtistCatalog.h
    src/services/PersonalMixes.cpp
    src/services/PersonalMixes.h
    src/services/RecentPlaces.cpp
    src/services/RecentPlaces.h
    src/services/TopMixes.cpp
    src/services/TopMixes.h
    src/services/DjSession.cpp
    src/services/DjSession.h
    src/services/PodcastClient.cpp
    src/services/PodcastClient.h
    src/services/PodcastRss.cpp
    src/services/PodcastRss.h
    src/services/RecommendationClient.cpp
    src/services/RecommendationClient.h
    src/services/ReleaseRadar.cpp
    src/services/ReleaseRadar.h
    src/services/WrappedStats.cpp
    src/services/WrappedStats.h
    src/services/WindowsToastNotifier.cpp
    src/services/WindowsToastNotifier.h
    src/services/SecureTokenStore.cpp
    src/services/SecureTokenStore.h
    src/services/SpotifyClient.cpp
    src/services/SpotifyClient.h
    src/services/SpotifyDownloader.cpp
    src/services/SpotifyDownloader.h
    src/services/SpotifyClient_p.h
    src/services/SpotifyClient_browse.cpp
    src/services/SpotifyClient_library.cpp
    src/services/SpotifyClient_search.cpp
    src/services/YouTubeClient.cpp
    src/services/YouTubeClient.h
)

target_include_directories(moodify_core PUBLIC
    src/app
    src/data
    src/pages
    src/panels
    src/player
    src/services
    src/theme
    src/widgets
)

target_link_libraries(moodify_core PUBLIC
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::Network
    Qt6::Svg
    Qt6::Sql
)

# Discord bot, embedded and dormant until Settings > Install bot
# (docs/DISCORD_BOT_INSTALL_PLAN.md D1/D2): only what it needs to run, no
# tests, Docker files, docs or .env template.
file(GLOB MOODIFY_BOT_SOURCES CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} bot/src/*.js)
qt_add_resources(moodify_core moodify_bot_bundle
    PREFIX /moodify-bot
    BASE ${CMAKE_CURRENT_SOURCE_DIR}
    FILES ${MOODIFY_BOT_SOURCES} bot/package.json bot/package-lock.json scripts/bot.ps1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS bot/package.json)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/bot/package.json MOODIFY_BOT_PACKAGE_JSON)
string(JSON MOODIFY_BOT_VERSION GET "${MOODIFY_BOT_PACKAGE_JSON}" version)
target_compile_definitions(moodify_core PUBLIC MOODIFY_BOT_VERSION="${MOODIFY_BOT_VERSION}")

if(MOODIFY_TTS AND Qt6TextToSpeech_FOUND)
    target_compile_definitions(moodify_core PUBLIC MOODIFY_TTS=1)
    target_link_libraries(moodify_core PUBLIC Qt6::TextToSpeech)
endif()

if(Qt6WebSockets_FOUND)
    target_compile_definitions(moodify_core PUBLIC MOODIFY_TOGETHER_WS=1)
    target_link_libraries(moodify_core PUBLIC Qt6::WebSockets)
endif()

if(MOODIFY_DIAGNOSTICS_URL)
    target_compile_definitions(moodify_core PRIVATE MOODIFY_DIAGNOSTICS_URL=\"${MOODIFY_DIAGNOSTICS_URL}\")
endif()

if(MOODIFY_DIAGNOSTICS_TOKEN)
    target_compile_definitions(moodify_core PRIVATE MOODIFY_DIAGNOSTICS_TOKEN="${MOODIFY_DIAGNOSTICS_TOKEN}")
endif()

if(MOODIFY_GROQ_API_KEY)
    target_compile_definitions(moodify_core PRIVATE MOODIFY_GROQ_API_KEY="${MOODIFY_GROQ_API_KEY}")
    message(STATUS "Baking a shared Groq API key into this build (release key; extractable from the binary)")
endif()

# Test runtime deployment, ONCE via a custom target (not per test exe):
# every test executable outputs into the build root in our presets, and
# 30 parallel POST_BUILD copies of the same DLLs into that one directory
# race each other on Windows (intermittent "Error copying file" build
# failures, seen in CI's Debug coverage job). A POST_BUILD on the static
# moodify_core library also proved unreliable under CI's Ninja build
# (edge silently never ran), so test targets depend on this custom
# target instead: it runs exactly once, before any test links.
if(WIN32 AND MOODIFY_BUILD_TESTS)
    # Qt6::Test is only found by tests/CMakeLists (added later); pull it
    # in here too so Qt6Test.dll is part of the deployment list.
    find_package(Qt6 COMPONENTS Test QUIET)
    set(_moodify_runtime_dlls "")
    foreach(_lib IN ITEMS
            Qt6::Core Qt6::Gui Qt6::Test Qt6::Widgets
            Qt6::Network Qt6::Svg Qt6::Sql Qt6::Multimedia Qt6::TextToSpeech)
        if(TARGET ${_lib})
            list(APPEND _moodify_runtime_dlls $<TARGET_FILE:${_lib}>)
        endif()
    endforeach()
    if(_moodify_runtime_dlls)
        add_custom_target(moodify_deploy_test_runtime ALL
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_moodify_runtime_dlls} ${CMAKE_BINARY_DIR}
            COMMENT "Deploying Qt runtime DLLs next to test executables"
            VERBATIM)
    endif()
    if(TARGET moodify_deploy_test_runtime AND TARGET Qt6::QOffscreenIntegrationPlugin)
        add_custom_command(TARGET moodify_deploy_test_runtime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/platforms
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin> ${CMAKE_BINARY_DIR}/platforms
            COMMENT "Deploying qoffscreen platform plugin"
            VERBATIM)
    endif()
    if(TARGET moodify_deploy_test_runtime AND TARGET Qt6::QSQLiteDriverPlugin)
        add_custom_command(TARGET moodify_deploy_test_runtime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/sqldrivers
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:Qt6::QSQLiteDriverPlugin> ${CMAKE_BINARY_DIR}/sqldrivers
            COMMENT "Deploying QSQLite driver"
            VERBATIM)
    endif()
endif()

target_precompile_headers(moodify_core PRIVATE <QtWidgets>)
moodify_apply_warning_options(moodify_core)

if(MOODIFY_ARCH_MODULES)
    # Only for QJSEngine used by ArchModuleManager (custom lyrics modules).
    # The UI itself is pure Qt Widgets - no QML or Qt Quick.
    target_sources(moodify_core PRIVATE
        src/services/ArchModuleManager.cpp
        src/services/ArchModuleManager.h)
    target_compile_definitions(moodify_core PUBLIC MOODIFY_ARCH_MODULES=1)
    target_link_libraries(moodify_core PUBLIC Qt6::Qml)
endif()

# Embeds the project version for the in-app update checker (must stay
# in sync with the NSIS version numbers in setup/Moodify.nsi).
target_compile_definitions(moodify_core PUBLIC MOODIFY_VERSION="${PROJECT_VERSION}")

if(MSVC)
    target_compile_options(moodify_core PRIVATE $<$<CONFIG:Release>:/Gy>)
endif()

if(WIN32)
    # DPAPI (CryptProtectData) for SecureTokenStore.
    # Dwmapi: DwmSetWindowAttribute for the rounded main-window corners.
    # WindowsApp: WinRT activation (RoGetActivationFactory) for the
    # SMTC media controls in MediaControls.cpp.
    # Shell32: SetCurrentProcessExplicitAppUserModelID (shell identity).
    target_link_libraries(moodify_core PRIVATE Crypt32 Dbghelp Dwmapi Psapi WindowsApp Shell32 Propsys)
endif()

# ---------------------------------------------------------------------------
# Application executable
# ---------------------------------------------------------------------------
qt_add_executable(MusicPlayer WIN32
    assets/icons/appicon.rc
    resources.qrc
    src/app/main.cpp
)

target_link_libraries(MusicPlayer PRIVATE moodify_core)
target_precompile_headers(MusicPlayer PRIVATE <QtWidgets>)
moodify_apply_warning_options(MusicPlayer)

# UI translations (Settings → Display → Language). Compiles the .ts
# files to .qm resources under :/i18n. Filipino/Spanish are fully
# translated for Settings + dialogs; id/ja/ko ship as source-text
# shells (unfinished entries fall back to English).
qt_add_translations(MusicPlayer
    TS_FILES
        translations/moodify_fil.ts
        translations/moodify_ceb.ts
        translations/moodify_es.ts
        translations/moodify_id.ts
        translations/moodify_ja.ts
        translations/moodify_ko.ts
        translations/moodify_en.ts
    RESOURCE_PREFIX "/i18n")

# Ship the executable as Moodify.exe. The target/internal app name stays
# MusicPlayer so existing QSettings/data locations are preserved on upgrade.
set_target_properties(MusicPlayer PROPERTIES OUTPUT_NAME Moodify)

moodify_enable_ipo(MusicPlayer)
if(MSVC)
    target_link_options(MusicPlayer PRIVATE $<$<CONFIG:Release>:/OPT:ICF>)
endif()

include(cmake/StyleLint.cmake)
add_dependencies(MusicPlayer StyleLint)

if(WIN32)
    # Qt's bin directory, derived from the Qt6 CMake package location.
    get_filename_component(QT6_BIN_DIR "${Qt6_DIR}/../../../bin" ABSOLUTE)

    # Older configurations may have cached a NOTFOUND or stale path. Clear it
    # so a Qt install/move is picked up on the next configure.
    if(DEFINED WINDEPLOYQT_EXE AND (NOT WINDEPLOYQT_EXE OR NOT EXISTS "${WINDEPLOYQT_EXE}"))
        unset(WINDEPLOYQT_EXE CACHE)
    endif()

    # NO_CACHE: keep the lookup fresh instead of persisting a failed result.
    find_program(WINDEPLOYQT_EXE windeployqt
        HINTS "${QT6_INSTALL_PREFIX}/bin" "${QT6_BIN_DIR}"
        NO_CACHE)

    # Required, not optional: without windeployqt the build produces an
    # exe that cannot start outside a Qt developer machine, and the
    # installer would silently ship that broken layout.
    if(NOT WINDEPLOYQT_EXE)
        message(FATAL_ERROR
            "windeployqt was not found. It ships with Qt and is required to put "
            "the Qt runtime next to Moodify.exe; without it the build directory "
            "and the installer are not runnable. Install the full Qt 6 MSVC kit or "
            "pass -DWINDEPLOYQT_EXE=<path> to CMake.")
    endif()

    add_custom_command(TARGET MusicPlayer POST_BUILD
        COMMAND "${WINDEPLOYQT_EXE}" --no-opengl-sw
                --no-system-d3d-compiler --no-system-dxc-compiler
                --no-quick-import
                --dir "$<TARGET_FILE_DIR:MusicPlayer>" "$<TARGET_FILE:MusicPlayer>"
        COMMENT "Deploying Qt runtime next to Moodify.exe")
endif()

# Console diagnostic: downloads and plays a YouTube video id for a few seconds.
#   MusicPlayerSelfTest.exe <youtube-video-id> [seconds]
qt_add_executable(MusicPlayerSelfTest
    tools/selftest.cpp
)
target_link_libraries(MusicPlayerSelfTest PRIVATE moodify_core)
moodify_apply_warning_options(MusicPlayerSelfTest)

# Standalone updater (no Qt): shipped as ONE self-contained EXE with the
# compressed app payload appended by MoodifyPayloadPacker at packaging
# time (make-setup.ps1 -Updater). It installs, updates (closing Moodify
# natively, no PowerShell) and uninstalls; see tools/updater/.
if(WIN32)
    add_executable(MoodifyUpdater WIN32
        assets/icons/appicon.rc
        tools/updater/MoodifyUpdater.cpp
        tools/updater/update_archive.h
    )
    moodify_apply_warning_options(MoodifyUpdater)
    target_link_libraries(MoodifyUpdater PRIVATE Bcrypt Cabinet WinHttp Shell32 Ole32 Comctl32)

    add_executable(MoodifyPayloadPacker
        tools/updater/pack_payload.cpp
        tools/updater/update_archive.h
    )
    moodify_apply_warning_options(MoodifyPayloadPacker)
    target_link_libraries(MoodifyPayloadPacker PRIVATE Bcrypt Cabinet)
endif()

if(MOODIFY_BUILD_TESTS)
    add_subdirectory(tests)
endif()

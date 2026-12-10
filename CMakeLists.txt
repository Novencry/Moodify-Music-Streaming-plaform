cmake_minimum_required(VERSION 3.21)
project(MusicPlayer VERSION 3.0.9 LANGUAGES CXX)

# Default to Release so a bare `cmake -S . -B build` is never an
# unoptimized accidental build.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# ArchModuleManager (.arch JS lyrics modules) is currently never
# instantiated; building it pulls in the whole Qt Qml/Quick chain
# (several MB of DLLs mapped at every launch). Off by default.
option(MOODIFY_ARCH_MODULES "Build ArchModuleManager (needs Qt Qml)" OFF)
option(MOODIFY_BUILD_TESTS "Build the QtTest unit tests in tests/" ON)
if(MOODIFY_BUILD_TESTS)
    enable_testing()
endif()

# Warnings are errors: a deprecation (C4996) must fail the build, not slip
# into a release. Applied to every executable target in this project.
function(moodify_apply_warning_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /W3 /WX /permissive-)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    endif()
endfunction()

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Multimedia Network Svg Sql LinguistTools)
if(MOODIFY_ARCH_MODULES)
    find_package(Qt6 REQUIRED COMPONENTS Qml)
endif()
qt_standard_project_setup()

set_source_files_properties(assets/icons/appicon.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/m.ico")

qt_add_executable(MusicPlayer WIN32
    assets/icons/appicon.rc
    resources.qrc

    # Application shell
    src/app/main.cpp
    src/app/Backend.cpp
    src/app/Backend.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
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

    # Theme
    src/theme/Theme.cpp
    src/theme/Theme.h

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
    src/widgets/CoverWidget.cpp
    src/widgets/CoverWidget.h
    src/widgets/MediaCardWidget.cpp
    src/widgets/MediaCardWidget.h
    src/widgets/MiniPlayer.cpp
    src/widgets/MiniPlayer.h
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
    src/widgets/WaveLoader.cpp
    src/widgets/WaveLoader.h
    src/widgets/ElideLabel.h
    src/widgets/WrapLabel.h

    # Shell panels
    src/panels/LibrarySidebar.cpp
    src/panels/LibrarySidebar.h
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
    src/pages/LyricsPage.cpp
    src/pages/LyricsPage.h
    src/pages/PlaylistPage.cpp
    src/pages/PlaylistPage.h
    src/pages/ProfilePage.cpp
    src/pages/ProfilePage.h
    src/pages/SearchPage.cpp
    src/pages/SearchPage.h
    src/pages/SettingsPage.cpp
    src/pages/SettingsPage.h

    # Playback & yt-dlp engine
    src/player/Player.cpp
    src/player/DspEngine.cpp
    src/player/DspEngine.h
    src/player/Player.h
    src/player/PlayerController.cpp
    src/player/PlayerController.h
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
    src/services/AlbumClient.cpp
    src/services/AlbumClient.h
    src/services/ArtworkCache.cpp
    src/services/ArtworkCache.h
    src/services/CountryChartClient.cpp
    src/services/CountryChartClient.h
    src/services/CountryChartsManager.cpp
    src/services/CountryChartsManager.h
    src/services/DeezerAlbumClient.cpp
    src/services/DeezerAlbumClient.h
    src/services/DiscordRichPresence.cpp
    src/services/DiscordRichPresence.h
    src/services/JamendoClient.cpp
    src/services/JamendoClient.h
    src/services/LocalLibrary.cpp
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
    src/services/MetadataClient.cpp
    src/services/MetadataClient.h
    src/services/LocalFileImporter.cpp
    src/services/LocalFileImporter.h
    src/services/ScrobbleClient.cpp
    src/services/ScrobbleClient.h
    src/services/NotificationService.cpp
    src/services/NotificationService.h
    src/services/WindowsToastNotifier.cpp
    src/services/WindowsToastNotifier.h
    src/services/SecureTokenStore.cpp
    src/services/SecureTokenStore.h
    src/services/SpotifyClient.cpp
    src/services/SpotifyClient.h
    src/services/SpotifyDownloader.cpp
    src/services/SpotifyDownloader.h
    src/services/YouTubeClient.cpp
    src/services/YouTubeClient.h
)

target_include_directories(MusicPlayer PRIVATE
    src/app
    src/data
    src/pages
    src/panels
    src/player
    src/services
    src/theme
    src/widgets
)

target_link_libraries(MusicPlayer PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::Network
    Qt6::Svg
    Qt6::Sql
)

# UI translations (Settings → Display → Language). Compiles the .ts
# files to .qm resources under :/i18n. Filipino/Spanish are fully
# translated for Settings + dialogs; id/ja/ko ship as source-text
# shells (unfinished entries fall back to English).
qt_add_translations(MusicPlayer
    TS_FILES
        translations/moodify_fil.ts
        translations/moodify_es.ts
        translations/moodify_id.ts
        translations/moodify_ja.ts
        translations/moodify_ko.ts
    RESOURCE_PREFIX "/i18n")

if(MOODIFY_ARCH_MODULES)
    # Only for QJSEngine used by ArchModuleManager (custom lyrics modules).
    # The UI itself is pure Qt Widgets - no QML or Qt Quick.
    target_sources(MusicPlayer PRIVATE
        src/services/ArchModuleManager.cpp
        src/services/ArchModuleManager.h)
    target_compile_definitions(MusicPlayer PRIVATE MOODIFY_ARCH_MODULES=1)
    target_link_libraries(MusicPlayer PRIVATE Qt6::Qml)
endif()

target_precompile_headers(MusicPlayer PRIVATE <QtWidgets>)

# Embeds the project version for the in-app update checker (must stay
# in sync with the NSIS version numbers in setup/Moodify.nsi).
target_compile_definitions(MusicPlayer PRIVATE MOODIFY_VERSION="${PROJECT_VERSION}")

# Ship the executable as Moodify.exe. The target/internal app name stays
# MusicPlayer so existing QSettings/data locations are preserved on upgrade.
set_target_properties(MusicPlayer PROPERTIES OUTPUT_NAME Moodify)

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo"
   OR CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    set_target_properties(MusicPlayer PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
endif()

moodify_apply_warning_options(MusicPlayer)
include(cmake/StyleLint.cmake)
add_dependencies(MusicPlayer StyleLint)
if (MSVC)
    target_compile_options(MusicPlayer PRIVATE
        $<$<CONFIG:Release>:/Gy>)
    target_link_options(MusicPlayer PRIVATE
        $<$<CONFIG:Release>:/OPT:ICF>)
endif()

if (WIN32)
    # DPAPI (CryptProtectData) for SecureTokenStore.
    # Dwmapi: DwmSetWindowAttribute for the rounded main-window corners.
    # WindowsApp: WinRT activation (RoGetActivationFactory) for the
    # SMTC media controls in MediaControls.cpp.
    # Shell32: SetCurrentProcessExplicitAppUserModelID (shell identity).
    target_link_libraries(MusicPlayer PRIVATE Crypt32 Dwmapi WindowsApp Shell32 Propsys)
    find_program(WINDEPLOYQT_EXE windeployqt HINTS "${QT6_INSTALL_PREFIX}/bin")
    if (WINDEPLOYQT_EXE)
        add_custom_command(TARGET MusicPlayer POST_BUILD
            COMMAND "${WINDEPLOYQT_EXE}" --no-opengl-sw
                    --no-system-d3d-compiler --no-system-dxc-compiler
                    --no-quick-import
                    --dir "$<TARGET_FILE_DIR:MusicPlayer>" "$<TARGET_FILE:MusicPlayer>"
            COMMENT "Deploying Qt runtime next to Moodify.exe")
    endif()
endif()

# Console diagnostic: downloads and plays a YouTube video id for a few seconds.
#   MusicPlayerSelfTest.exe <youtube-video-id> [seconds]
qt_add_executable(MusicPlayerSelfTest
    tools/selftest.cpp
    src/data/Track.h
    src/player/Player.cpp
    src/player/DspEngine.cpp
    src/player/DspEngine.h
    src/player/Player.h
    src/player/SpotifyTrackResolver.cpp
    src/player/SpotifyTrackResolver.h
    src/player/YtDlp.cpp
    src/player/YtDlp.h
)
target_include_directories(MusicPlayerSelfTest PRIVATE src/data src/player)
target_link_libraries(MusicPlayerSelfTest PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::Network
)
moodify_apply_warning_options(MusicPlayerSelfTest)

if(MOODIFY_BUILD_TESTS)
    add_subdirectory(tests)
endif()

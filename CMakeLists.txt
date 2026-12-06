cmake_minimum_required(VERSION 3.21)
project(MusicPlayer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Multimedia MultimediaWidgets Network Svg Qml Concurrent Sql)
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

    # Data model & navigation
    src/data/Navigation.cpp
    src/data/Navigation.h
    src/data/SampleData.cpp
    src/data/SampleData.h
    src/data/Track.h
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
    src/widgets/BrowseTile.cpp
    src/widgets/BrowseTile.h
    src/widgets/CardActions.h
    src/widgets/CardFactory.h
    src/widgets/CoverWidget.cpp
    src/widgets/CoverWidget.h
    src/widgets/MediaCardWidget.cpp
    src/widgets/MediaCardWidget.h
    src/widgets/QuickPickCard.cpp
    src/widgets/QuickPickCard.h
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
    src/pages/EqualizerDialog.cpp
    src/pages/EqualizerDialog.h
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
    src/player/Player.h
    src/player/PlayerController.cpp
    src/player/PlayerController.h
    src/player/YtDlp.cpp
    src/player/YtDlp.h

    # Metadata, streaming, lyrics & desktop services
    src/services/AlbumClient.cpp
    src/services/AlbumClient.h
    src/services/ArchModuleManager.cpp
    src/services/ArchModuleManager.h
    src/services/ArtworkCache.cpp
    src/services/ArtworkCache.h
    src/services/CountryChartClient.cpp
    src/services/CountryChartClient.h
    src/services/DeezerAlbumClient.cpp
    src/services/DeezerAlbumClient.h
    src/services/DiscordRichPresence.cpp
    src/services/DiscordRichPresence.h
    src/services/JamendoClient.cpp
    src/services/JamendoClient.h
    src/services/LyricaClient.cpp
    src/services/LyricaClient.h
    src/services/ListeningStats.cpp
    src/services/ListeningStats.h
    src/services/MusicBrainzClient.cpp
    src/services/MusicBrainzClient.h
    src/services/LyricsClient.cpp
    src/services/LyricsClient.h
    src/services/MetadataClient.cpp
    src/services/MetadataClient.h
    src/services/SpotifyClient.cpp
    src/services/SpotifyClient.h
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
    Qt6::Concurrent
    # Only for QJSEngine used by ArchModuleManager (custom lyrics modules).
    # The UI itself is pure Qt Widgets - no QML or Qt Quick.
    Qt6::Qml
    Qt6::Sql
    Qt6::MultimediaWidgets
)

if (MSVC)
    target_compile_options(MusicPlayer PRIVATE /utf-8 /W3)
endif()

if (WIN32)
    # Qt's bin directory, derived from the Qt6 CMake package location.
    get_filename_component(QT6_BIN_DIR "${Qt6_DIR}/../../../bin" ABSOLUTE)

    # Older configurations may have cached a NOTFOUND or stale path. Clear it
    # so a Qt install/move is picked up on the next configure.
    if (DEFINED WINDEPLOYQT_EXE AND (NOT WINDEPLOYQT_EXE OR NOT EXISTS "${WINDEPLOYQT_EXE}"))
        unset(WINDEPLOYQT_EXE CACHE)
    endif()

    # NO_CACHE: keep the lookup fresh instead of persisting a failed result.
    find_program(WINDEPLOYQT_EXE windeployqt
        HINTS "${QT6_INSTALL_PREFIX}/bin" "${QT6_BIN_DIR}"
        NO_CACHE)

    if (NOT WINDEPLOYQT_EXE)
        message(FATAL_ERROR
            "windeployqt was not found. It ships with Qt and is required to put "
            "the Qt runtime next to MusicPlayer.exe; without it the build directory "
            "and the installer are not runnable. Install the full Qt 6 MSVC kit or "
            "pass -DWINDEPLOYQT_EXE=<path> to CMake.")
    endif()

    add_custom_command(TARGET MusicPlayer POST_BUILD
        COMMAND "${WINDEPLOYQT_EXE}" --no-translations --dir "$<TARGET_FILE_DIR:MusicPlayer>" "$<TARGET_FILE:MusicPlayer>"
        COMMENT "Deploying Qt runtime next to MusicPlayer.exe")
endif()

# Console diagnostic: downloads and plays a YouTube video id for a few seconds.
#   MusicPlayerSelfTest.exe <youtube-video-id> [seconds]
qt_add_executable(MusicPlayerSelfTest
    tools/selftest.cpp
    src/data/Track.h
    src/player/Player.cpp
    src/player/Player.h
    src/player/YtDlp.cpp
    src/player/YtDlp.h
)
target_include_directories(MusicPlayerSelfTest PRIVATE src/data src/player)
target_link_libraries(MusicPlayerSelfTest PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::MultimediaWidgets
    Qt6::Network
)
if (MSVC)
    target_compile_options(MusicPlayerSelfTest PRIVATE /utf-8)
endif()

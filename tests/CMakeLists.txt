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

set_tests_properties(playbackqueue playhistory locallibrary securetokenstore
    PROPERTIES TIMEOUT 120)

find_package(Qt6 REQUIRED COMPONENTS Test)

add_executable(tst_transport tst_transport.cpp)
target_link_libraries(tst_transport PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_transport COMMAND tst_transport)

add_executable(tst_emptystate tst_emptystate.cpp)
target_link_libraries(tst_emptystate PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_emptystate COMMAND tst_emptystate)

add_executable(tst_playlist tst_playlist.cpp)
target_link_libraries(tst_playlist PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_playlist COMMAND tst_playlist)

add_executable(tst_audio tst_audio.cpp)
target_link_libraries(tst_audio PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_audio COMMAND tst_audio)

add_executable(tst_subtitles tst_subtitles.cpp)
target_link_libraries(tst_subtitles PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_subtitles COMMAND tst_subtitles)

add_executable(tst_library tst_library.cpp)
target_link_libraries(tst_library PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_library COMMAND tst_library)

add_executable(tst_livestreams tst_livestreams.cpp)
target_link_libraries(tst_livestreams PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_livestreams COMMAND tst_livestreams)

add_executable(tst_equalizer tst_equalizer.cpp)
target_link_libraries(tst_equalizer PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_equalizer COMMAND tst_equalizer)

add_executable(tst_tools tst_tools.cpp)
target_link_libraries(tst_tools PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_tools COMMAND tst_tools)

add_executable(tst_lyrics tst_lyrics.cpp)
target_link_libraries(tst_lyrics PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_lyrics COMMAND tst_lyrics)

add_executable(tst_resume tst_resume.cpp)
target_link_libraries(tst_resume PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_resume COMMAND tst_resume)

add_executable(tst_queue tst_queue.cpp)
target_link_libraries(tst_queue PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_queue COMMAND tst_queue)

add_executable(tst_theme tst_theme.cpp)
target_link_libraries(tst_theme PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_theme COMMAND tst_theme)

add_executable(tst_artwork tst_artwork.cpp)
target_link_libraries(tst_artwork PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_artwork COMMAND tst_artwork)

add_executable(tst_search tst_search.cpp)
target_link_libraries(tst_search PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_search COMMAND tst_search)

add_executable(tst_share tst_share.cpp)
target_link_libraries(tst_share PRIVATE top-player-core Qt6::Test)
add_test(NAME tst_share COMMAND tst_share)

# Not a test: plays a file in the real window and reports what mpv says
# (see playcheck.cpp). For checking a port by numbers.
add_executable(playcheck playcheck.cpp)
target_link_libraries(playcheck PRIVATE top-player-core)

# Not a test either: tries the online features against the real services
# (see netcheck.cpp). It needs the network.
add_executable(netcheck netcheck.cpp)
target_link_libraries(netcheck PRIVATE top-player-core Qt6::Network)

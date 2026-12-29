if (NOT SS4S_ENABLE_TESTS)
    return()
endif ()

enable_testing()

message(STATUS "Configuring SS4S tests")
set(TEST_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/../include ${CMAKE_CURRENT_SOURCE_DIR}/../src)
set(TEST_LIBRARIES pthread)

function(ss4s_add_test NAME)
    cmake_parse_arguments(TEST "" "" "SOURCES;ARGS;LIBRARIES" ${ARGN})
    set(SS4S_TEST_CASE "ss4s_test_${NAME}")
    add_executable(${SS4S_TEST_CASE} ${TEST_SOURCES})
    add_test(${NAME} ${SS4S_TEST_CASE} ${TEST_ARGS})
    target_include_directories(${SS4S_TEST_CASE} PRIVATE ${TEST_INCLUDES})
    target_link_libraries(${SS4S_TEST_CASE} PRIVATE ss4s ${TEST_LIBRARIES})
    set_target_properties(${SS4S_TEST_CASE} PROPERTIES
            BUILD_WITH_INSTALL_RPATH TRUE
            INSTALL_RPATH_USE_LINK_PATH TRUE
            INSTALL_RPATH "${SS4S_MODULE_LIBRARY_OUTPUT_DIRECTORY}")
    set_tests_properties(${NAME} PROPERTIES SKIP_RETURN_CODE 127)
    set(SS4S_TEST_CASE ${SS4S_TEST_CASE} PARENT_SCOPE)
endfunction()

configure_file(../samples/av-threaded/sample.pcm ${CMAKE_CURRENT_BINARY_DIR} COPYONLY)
configure_file(../samples/av-threaded/sample.h264 ${CMAKE_CURRENT_BINARY_DIR} COPYONLY)

ss4s_add_test(initialization SOURCES test_initialization.c)

ss4s_add_test(player_panel_phase SOURCES test_player_panel_phase.c)

add_executable(ss4s_test_panel_phase_pts test_panel_phase_pts.c)
add_test(NAME panel_phase_pts COMMAND ss4s_test_panel_phase_pts)

add_executable(ss4s_test_decode_latency test_decode_latency.c ../modules/webos/common/aurora_decode_latency.c)
add_test(NAME decode_latency COMMAND ss4s_test_decode_latency)

add_executable(ss4s_test_decode_backlog test_decode_backlog.c ../modules/webos/common/aurora_decode_backlog.c)
add_test(NAME decode_backlog COMMAND ss4s_test_decode_backlog)

add_executable(ss4s_test_decode_stall test_decode_stall.c ../modules/webos/common/aurora_decode_stall.c)
add_test(NAME decode_stall COMMAND ss4s_test_decode_stall)

ss4s_add_test(feed_guard SOURCES test_feed_guard.c)

ss4s_add_test(video_concurrent_lifecycle_dummy SOURCES test_video_concurrent_lifecycle.c ARGS dummy)

ss4s_add_test(ndl_delayed_load_prime_ndl-webos5 SOURCES test_ndl_delayed_load_prime.c ARGS ndl-webos5)

ss4s_add_test(pcm_playback_sdl SOURCES test_pcm_playback.c ARGS sdl)
ss4s_add_test(pcm_playback_alsa SOURCES test_pcm_playback.c ARGS alsa)
ss4s_add_test(pcm_playback_pulse SOURCES test_pcm_playback.c ARGS pulse)

ss4s_add_test(pcm_playback_mmal SOURCES test_h264_playback.c ARGS mmal)

ss4s_add_test(h264_playback_lgnc SOURCES test_h264_playback.c ARGS lgnc)
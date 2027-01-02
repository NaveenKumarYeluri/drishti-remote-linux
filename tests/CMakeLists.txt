include(CTest)
find_package(Qt6 REQUIRED COMPONENTS Test)

add_executable(drishti_tests
    tst_crypto_protocol.cpp
)

target_link_libraries(drishti_tests PRIVATE drishti_core Qt6::Test Qt6::Network)
target_compile_options(drishti_tests PRIVATE -Wall -Wextra -Wpedantic)

add_test(NAME crypto_protocol COMMAND drishti_tests)
set_tests_properties(crypto_protocol PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(drishti_core_tests
    tst_core.cpp
    ../src/app/services/app_log.cpp
    ../src/app/services/app_log.h
    ../src/app/services/audio_playback_controller.cpp
    ../src/app/services/audio_playback_controller.h
    ../src/app/services/local_relay_manager.cpp
    ../src/app/services/local_relay_manager.h
    ../src/app/services/log_writer.cpp
    ../src/app/services/log_writer.h
    ../src/app/services/recording_controller.cpp
    ../src/app/services/recording_controller.h
    ../src/app/services/recording_export.cpp
    ../src/app/services/recording_export.h
    ../src/app/services/recording_player.cpp
    ../src/app/services/recording_player.h
    ../src/app/services/recordings_library.cpp
    ../src/app/services/recordings_library.h
    ../src/app/services/relay_control_client.cpp
    ../src/app/services/relay_control_client.h
    ../src/app/services/session_recording.cpp
    ../src/app/services/session_recording.h
    ../src/app/services/update_archive.cpp
    ../src/app/services/update_archive.h
    ../src/app/services/update_manifest.cpp
    ../src/app/services/update_manifest.h
    ../src/app/services/update_service.cpp
    ../src/app/services/update_service.h
    ../src/app/services/update_stager.cpp
    ../src/app/services/update_stager.h
    ../src/app/services/update_transport.cpp
    ../src/app/services/update_transport.h
    ../src/app/services/virtual_keys.cpp
    ../src/app/services/virtual_keys.h
    ../src/platform/linux_paths.cpp
    ../src/platform/linux_paths.h
    ../src/platform/linux_session.cpp
    ../src/platform/linux_session.h
    ../src/platform/linux_platform.cpp
    ../src/platform/linux_platform.h
    ../src/platform/portal_screencast_helpers.cpp
    ../src/platform/portal_screencast_helpers.h
    ../src/platform/evdev_key_map.cpp
    ../src/platform/evdev_key_map.h
    ../src/platform/xdg_autostart.cpp
    ../src/platform/xdg_autostart.h
)
target_link_libraries(drishti_core_tests PRIVATE drishti_core Qt6::Test Qt6::Network Qt6::Concurrent ZLIB::ZLIB)
if(DRISHTI_PIPEWIRE_FOUND)
    target_compile_definitions(drishti_core_tests PRIVATE DRISHTI_HAVE_PIPEWIRE)
endif()
target_compile_options(drishti_core_tests PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME core COMMAND drishti_core_tests)
set_tests_properties(core PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${CMAKE_BINARY_DIR}/test-home")

add_executable(drishti_server_tests
    tst_server.cpp
    ../src/server/relay_hub.cpp ../src/server/relay_hub.h
    ../src/server/relay_server.cpp ../src/server/relay_server.h
    ../src/server/relay_udp_reflector.cpp ../src/server/relay_udp_reflector.h
)
target_link_libraries(drishti_server_tests PRIVATE drishti_core Qt6::Test Qt6::Network Qt6::WebSockets)
target_compile_options(drishti_server_tests PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME server COMMAND drishti_server_tests)
set_tests_properties(server PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${CMAKE_BINARY_DIR}/test-home")

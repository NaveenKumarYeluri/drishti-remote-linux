cmake_minimum_required(VERSION 3.22)

project(DrishtiRemoteApp VERSION 0.1.0 LANGUAGES CXX)

add_executable(DrishtiRemote
    main.cpp
    main_window.h
    main_window.cpp
    viewer_window.h
    viewer_window.cpp
    chat_panel.h
    chat_panel.cpp
    file_transfer_panel.h
    file_transfer_panel.cpp
    host_chat_dialog.h
    host_chat_dialog.cpp
    recording_window.h
    recording_window.cpp
    services/app_log.h
    services/app_log.cpp
    services/audio_playback_controller.h
    services/audio_playback_controller.cpp
    services/local_relay_manager.h
    services/local_relay_manager.cpp
    services/log_writer.h
    services/log_writer.cpp
    services/recording_controller.h
    services/recording_controller.cpp
    services/recording_export.h
    services/recording_export.cpp
    services/recording_player.h
    services/recording_player.cpp
    services/recordings_library.h
    services/recordings_library.cpp
    services/relay_control_client.h
    services/relay_control_client.cpp
    services/session_recording.h
    services/session_recording.cpp
    services/update_archive.h
    services/update_archive.cpp
    services/update_manifest.h
    services/update_manifest.cpp
    services/update_service.h
    services/update_service.cpp
    services/update_stager.h
    services/update_stager.cpp
    services/update_transport.h
    services/update_transport.cpp
    services/virtual_keys.h
    services/virtual_keys.cpp
    styles/chip.h
    styles/chip.cpp
    styles/icons.h
    styles/icons.cpp
    styles/nav_button.h
    styles/nav_button.cpp
    styles/theme.h
    styles/theme.cpp
    styles/ui_helpers.h
    styles/ui_helpers.cpp
    styles/styles.qrc
)

target_link_libraries(DrishtiRemote PRIVATE
    drishti_core
    drishti_platform
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::WebSockets
    Qt6::DBus
    Qt6::Svg
    Qt6::Concurrent
    ZLIB::ZLIB
)

target_include_directories(DrishtiRemote PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

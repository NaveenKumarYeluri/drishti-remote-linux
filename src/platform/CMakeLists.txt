add_library(drishti_platform STATIC
    linux_paths.h linux_paths.cpp
    linux_session.h linux_session.cpp
    linux_platform.h linux_platform.cpp
    xdg_autostart.h xdg_autostart.cpp
    linux_clipboard.h linux_clipboard.cpp
    x11_screen_capture.h x11_screen_capture.cpp
    x11_input_sink.h x11_input_sink.cpp
    portal_screencast_helpers.h portal_screencast_helpers.cpp
    portal_screen_capture.h portal_screen_capture.cpp
    evdev_key_map.h evdev_key_map.cpp
    uinput_input_sink.h uinput_input_sink.cpp
    linux_audio.h linux_audio.cpp
)

# PipeWire is resolved at runtime with QLibrary so the app still runs on systems without it.
# Only the PipeWire/SPA headers are needed at build time.
if(DRISHTI_PIPEWIRE_FOUND)
    target_compile_definitions(drishti_platform PRIVATE DRISHTI_HAVE_PIPEWIRE)
    target_include_directories(drishti_platform PRIVATE ${DRISHTI_PIPEWIRE_INCLUDE_DIRS})
endif()

target_link_libraries(drishti_platform PRIVATE
    drishti_core
    Qt6::Core
    Qt6::Gui
    Qt6::DBus
    X11
    Xrandr
    Xfixes
    Xtst
    pulse
    pulse-simple
)

target_include_directories(drishti_platform PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

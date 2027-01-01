add_library(drishti_platform STATIC
    linux_paths.h linux_paths.cpp
    linux_session.h linux_session.cpp
    linux_platform.h linux_platform.cpp
    xdg_autostart.h xdg_autostart.cpp
    linux_clipboard.h linux_clipboard.cpp
    x11_screen_capture.h x11_screen_capture.cpp
    x11_input_sink.h x11_input_sink.cpp
    linux_audio.h linux_audio.cpp
)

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

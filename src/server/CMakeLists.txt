add_executable(DrishtiRelay
    main.cpp
    relay_hub.cpp relay_hub.h
    relay_server.cpp relay_server.h
    relay_udp_reflector.cpp relay_udp_reflector.h
)
target_link_libraries(DrishtiRelay PRIVATE drishti_core Qt6::Network Qt6::WebSockets)
target_compile_options(DrishtiRelay PRIVATE -Wall -Wextra -Wpedantic)

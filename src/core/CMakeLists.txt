add_library(drishti_core STATIC
    crypto/one_time_code.cpp crypto/one_time_code.h
    crypto/secure_channel.cpp crypto/secure_channel.h
    crypto/srp.cpp crypto/srp.h
    protocol/guid.cpp protocol/guid.h
    protocol/packets.cpp protocol/packets.h
    protocol/rules.cpp protocol/rules.h
    protocol/signaling.cpp protocol/signaling.h
)

target_include_directories(drishti_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(drishti_core PUBLIC Qt6::Core Qt6::Network Qt6::Gui OpenSSL::Crypto OpenSSL::SSL)
target_compile_options(drishti_core PRIVATE -Wall -Wextra -Wpedantic)

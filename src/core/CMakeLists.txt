add_library(drishti_core STATIC
    crypto/one_time_code.cpp crypto/one_time_code.h
    crypto/secure_channel.cpp crypto/secure_channel.h
    crypto/srp.cpp crypto/srp.h
    protocol/audio_adpcm_codec.cpp protocol/audio_adpcm_codec.h
    protocol/guid.cpp protocol/guid.h
    protocol/packets.cpp protocol/packets.h
    protocol/rules.cpp protocol/rules.h
    protocol/signaling.cpp protocol/signaling.h
    transport/transport.cpp transport/transport.h
    transport/tcp_transport.cpp transport/tcp_transport.h
    transport/relay_client.cpp transport/relay_client.h
    transport/proxy_rules.cpp transport/proxy_rules.h
    transport/udp_transport.cpp transport/udp_transport.h
    transport/p2p_negotiator.cpp transport/p2p_negotiator.h
    session/secure_session.cpp session/secure_session.h
    session/handshake.cpp session/handshake.h
    net/endpoint_parser.cpp net/endpoint_parser.h
    net/lan_discovery.cpp net/lan_discovery.h
    storage/address_book.cpp storage/address_book.h
    storage/app_settings.cpp storage/app_settings.h
    storage/session_history.cpp storage/session_history.h
    storage/settings_store.cpp storage/settings_store.h
    platform/audio_pcm_converter.cpp platform/audio_pcm_converter.h
    platform/abstractions.h
    services/host_options.cpp services/host_options.h
    services/host_session_runner.cpp services/host_session_runner.h
    services/host_service.cpp services/host_service.h
    services/controller_service.cpp services/controller_service.h
    services/connection_quality.cpp services/connection_quality.h
    services/session_diagnostics.cpp services/session_diagnostics.h
)

target_include_directories(drishti_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(drishti_core PUBLIC Qt6::Core Qt6::Network Qt6::Gui Qt6::WebSockets OpenSSL::Crypto OpenSSL::SSL)
target_compile_options(drishti_core PRIVATE -Wall -Wextra -Wpedantic)

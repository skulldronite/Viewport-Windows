find_package(unofficial-sodium CONFIG REQUIRED)

add_library(viewport_crypto STATIC)
add_library(viewport::crypto ALIAS viewport_crypto)

target_sources(
    viewport_crypto
    PRIVATE
        cpace.cpp
        cpace.hpp
        credential.cpp
        credential.hpp
        handshake.cpp
        handshake.hpp
        handshake_messages.cpp
        handshake_messages.hpp
        pin.cpp
        pin.hpp
        replay_window.cpp
        replay_window.hpp
        secret.hpp
        secure_channel.cpp
        secure_channel.hpp
        sodium.cpp
        sodium.hpp
)

target_link_libraries(
    viewport_crypto
    PUBLIC viewport::common
    PRIVATE viewport::protocol unofficial-sodium::sodium
)

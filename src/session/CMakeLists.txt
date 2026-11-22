add_library(viewport_session STATIC)
add_library(viewport::session ALIAS viewport_session)

target_sources(
    viewport_session
    PRIVATE control_channel.cpp control_channel.hpp handshake_io.cpp handshake_io.hpp
)

target_link_libraries(viewport_session PUBLIC viewport::crypto viewport::net viewport::protocol)

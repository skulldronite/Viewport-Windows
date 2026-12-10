add_library(viewport_session STATIC)
add_library(viewport::session ALIAS viewport_session)

target_sources(
    viewport_session
    PRIVATE
        client_session.cpp
        client_session.hpp
        control_channel.cpp
        control_channel.hpp
        handshake_io.cpp
        handshake_io.hpp
        host_connections.cpp
        host_server.cpp
        host_server.hpp
        resume_slot.cpp
        resume_slot.hpp
)

target_link_libraries(viewport_session PUBLIC viewport::crypto viewport::net viewport::protocol)

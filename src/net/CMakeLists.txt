add_library(viewport_net STATIC)
add_library(viewport::net ALIAS viewport_net)

target_sources(
    viewport_net
    PRIVATE
        detail/sockaddr.cpp
        detail/sockaddr.hpp
        detail/socket_util.cpp
        detail/socket_util.hpp
        endpoint.cpp
        endpoint.hpp
        tcp.cpp
        tcp.hpp
        udp.cpp
        udp.hpp
        winsock.cpp
        winsock.hpp
)

# WIL comes in publicly through viewport::common.
target_link_libraries(viewport_net PUBLIC viewport::common ws2_32 PRIVATE iphlpapi)

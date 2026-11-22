add_library(viewport_net STATIC)
add_library(viewport::net ALIAS viewport_net)

target_sources(
    viewport_net
    PRIVATE
        detail/sockaddr.cpp
        detail/sockaddr.hpp
        endpoint.cpp
        endpoint.hpp
        winsock.cpp
        winsock.hpp
)

target_link_libraries(viewport_net PUBLIC viewport::common PRIVATE iphlpapi ws2_32)

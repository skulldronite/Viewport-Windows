# Host-side components, in a library so the unit tests can link them.
add_library(viewport_host_broker STATIC)
add_library(viewport::host_broker ALIAS viewport_host_broker)

target_sources(
    viewport_host_broker
    PRIVATE
        broker/firewall.cpp
        broker/firewall.hpp
        broker/stream_config.cpp
        broker/stream_config.hpp
)

target_link_libraries(
    viewport_host_broker
    PUBLIC viewport::common viewport::protocol
    PRIVATE ole32 oleaut32
)

add_executable(ViewportHost WIN32)

target_sources(ViewportHost PRIVATE main.cpp resources/host.manifest)

target_link_libraries(ViewportHost PRIVATE viewport::options viewport::host_broker)

# The UAC level comes from host.manifest, not from the linker's generated manifest.
target_link_options(ViewportHost PRIVATE /MANIFESTUAC:NO)

viewport_add_version_resource(ViewportHost DESCRIPTION "Viewport host")

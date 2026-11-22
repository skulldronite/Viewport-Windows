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

# Capture, conversion and encoding on the GPU.
add_library(viewport_host_video STATIC)
add_library(viewport::host_video ALIAS viewport_host_video)

target_sources(
    viewport_host_video
    PRIVATE
        video/desktop_duplicator.cpp
        video/desktop_duplicator.hpp
        video/gpu_device.cpp
        video/gpu_device.hpp
)

target_link_libraries(viewport_host_video PUBLIC viewport::host_broker d3d11 dxgi)

add_executable(ViewportHost WIN32)

target_sources(
    ViewportHost
    PRIVATE app.cpp app.hpp main.cpp ui/host_window.cpp ui/host_window.hpp
)

target_link_libraries(
    ViewportHost
    PRIVATE viewport::options viewport::host_broker viewport::session viewport::ui ole32
)

# The host registers a temporary service and a firewall rule, so it must run elevated.
if(VIEWPORT_DEV_UNELEVATED_HOST)
    message(WARNING "VIEWPORT_DEV_UNELEVATED_HOST is ON: the host will not request elevation")
    set(host_execution_level asInvoker)
    # Loopback only and no firewall changes, so Windows never prompts about the dev build.
    target_compile_definitions(ViewportHost PRIVATE VIEWPORT_DEV_UNELEVATED_HOST)
else()
    set(host_execution_level requireAdministrator)
endif()
viewport_add_manifest(ViewportHost DESCRIPTION "Viewport host" LEVEL ${host_execution_level})
viewport_add_version_resource(ViewportHost DESCRIPTION "Viewport host")

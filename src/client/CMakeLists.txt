# Client-side video components, in a library so the unit tests can link them.
add_library(viewport_client_video STATIC)
add_library(viewport::client_video ALIAS viewport_client_video)

target_sources(
    viewport_client_video
    PRIVATE
        video/keyframe_gate.cpp
        video/keyframe_gate.hpp
        video/media_receiver.cpp
        video/media_receiver.hpp
)

target_link_libraries(
    viewport_client_video
    PUBLIC viewport::crypto viewport::net viewport::protocol
)

add_executable(ViewportClient WIN32)

target_sources(
    ViewportClient
    PRIVATE app.cpp app.hpp main.cpp ui/connect_window.cpp ui/connect_window.hpp
)

target_link_libraries(ViewportClient PRIVATE viewport::options viewport::session viewport::ui)

# The client never needs administrator rights.
viewport_add_manifest(ViewportClient DESCRIPTION "Viewport client" LEVEL asInvoker)
viewport_add_version_resource(ViewportClient DESCRIPTION "Viewport client")

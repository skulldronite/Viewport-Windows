add_executable(ViewportClient WIN32)

target_sources(
    ViewportClient
    PRIVATE app.cpp app.hpp main.cpp ui/connect_window.cpp ui/connect_window.hpp
)

target_link_libraries(ViewportClient PRIVATE viewport::options viewport::session viewport::ui)

# The client never needs administrator rights.
viewport_add_manifest(ViewportClient DESCRIPTION "Viewport client" LEVEL asInvoker)
viewport_add_version_resource(ViewportClient DESCRIPTION "Viewport client")

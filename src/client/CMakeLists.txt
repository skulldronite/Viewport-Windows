add_executable(ViewportClient WIN32)

target_sources(ViewportClient PRIVATE main.cpp)

target_link_libraries(ViewportClient PRIVATE viewport::options)

# The client never needs administrator rights.
viewport_add_manifest(ViewportClient DESCRIPTION "Viewport client" LEVEL asInvoker)
viewport_add_version_resource(ViewportClient DESCRIPTION "Viewport client")

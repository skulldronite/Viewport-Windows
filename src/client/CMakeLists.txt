add_executable(ViewportClient WIN32)

target_sources(ViewportClient PRIVATE main.cpp resources/client.manifest)

target_link_libraries(ViewportClient PRIVATE viewport::options)

# The UAC level comes from client.manifest, not from the linker's generated manifest.
target_link_options(ViewportClient PRIVATE /MANIFESTUAC:NO)

viewport_add_version_resource(ViewportClient DESCRIPTION "Viewport client")

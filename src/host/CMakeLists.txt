add_executable(ViewportHost WIN32)

target_sources(ViewportHost PRIVATE main.cpp resources/host.manifest)

target_link_libraries(ViewportHost PRIVATE viewport::options)

# The UAC level comes from host.manifest, not from the linker's generated manifest.
target_link_options(ViewportHost PRIVATE /MANIFESTUAC:NO)

viewport_add_version_resource(ViewportHost DESCRIPTION "Viewport host")

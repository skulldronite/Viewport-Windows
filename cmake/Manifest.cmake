# Embeds an application manifest generated from cmake/app.manifest.in.
include_guard(GLOBAL)

set(VIEWPORT_MANIFEST_TEMPLATE "${CMAKE_CURRENT_LIST_DIR}/app.manifest.in")

# viewport_add_manifest(<target> DESCRIPTION <text> LEVEL <asInvoker|requireAdministrator>)
function(viewport_add_manifest target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "DESCRIPTION;LEVEL" "")
    if(NOT arg_DESCRIPTION OR NOT arg_LEVEL)
        message(FATAL_ERROR "viewport_add_manifest(${target}) requires DESCRIPTION and LEVEL")
    endif()

    set(VIEWPORT_MANIFEST_DESCRIPTION "${arg_DESCRIPTION}")
    set(VIEWPORT_MANIFEST_LEVEL "${arg_LEVEL}")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/${target}.manifest")
    configure_file("${VIEWPORT_MANIFEST_TEMPLATE}" "${output}" @ONLY)
    target_sources(${target} PRIVATE "${output}")

    # The UAC level comes from this manifest, not from the linker's generated one.
    target_link_options(${target} PRIVATE /MANIFESTUAC:NO)
endfunction()

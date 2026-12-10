# Adds a Windows VERSIONINFO resource (shown in Explorer's file properties) and the application
# icon to an executable.
include_guard(GLOBAL)

set(VIEWPORT_VERSION_RC_TEMPLATE "${CMAKE_CURRENT_LIST_DIR}/version.rc.in")
# A screen sending a signal, 16-256 px (design "B", chosen by the user on 2026-12-10).
set(VIEWPORT_ICON_FILE "${PROJECT_SOURCE_DIR}/src/ui/viewport.ico")

# viewport_add_version_resource(<target> DESCRIPTION <text>)
function(viewport_add_version_resource target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "DESCRIPTION" "")
    if(NOT arg_DESCRIPTION)
        message(FATAL_ERROR "viewport_add_version_resource(${target}) requires DESCRIPTION")
    endif()

    set(VIEWPORT_RC_DESCRIPTION "${arg_DESCRIPTION}")
    set(VIEWPORT_RC_INTERNAL_NAME "${target}")
    set(VIEWPORT_RC_FILENAME "${target}.exe")

    set(output "${CMAKE_CURRENT_BINARY_DIR}/${target}_version.rc")
    configure_file("${VIEWPORT_VERSION_RC_TEMPLATE}" "${output}" @ONLY)
    target_sources(${target} PRIVATE "${output}")
    # The resource compiler does not report the icon as a dependency; rebuild when it changes.
    set_source_files_properties("${output}" PROPERTIES OBJECT_DEPENDS "${VIEWPORT_ICON_FILE}")
endfunction()

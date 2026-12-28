# Ships Viewport's license and the third-party license texts with a program.
include_guard(GLOBAL)

# viewport_add_licenses(<target>): copies LICENSE and THIRD-PARTY-LICENSES.txt beside it, and
# builds the latter into it for the Licenses window.
function(viewport_add_licenses target)
    set(VIEWPORT_LICENSES_FILE "${PROJECT_SOURCE_DIR}/THIRD-PARTY-LICENSES.txt")
    set(script "${CMAKE_CURRENT_BINARY_DIR}/${target}_licenses.rc")
    configure_file("${PROJECT_SOURCE_DIR}/src/about/licenses.rc.in" "${script}" @ONLY)
    target_sources(${target} PRIVATE "${script}")
    set_source_files_properties("${script}" PROPERTIES OBJECT_DEPENDS "${VIEWPORT_LICENSES_FILE}")
    add_custom_command(
        TARGET ${target}
        POST_BUILD
        COMMAND
            "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/THIRD-PARTY-LICENSES.txt"
            "${PROJECT_SOURCE_DIR}/LICENSE" "$<TARGET_FILE_DIR:${target}>"
        VERBATIM
    )
endfunction()

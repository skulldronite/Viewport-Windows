# Ships Viewport's license and the third-party license texts with a program.
include_guard(GLOBAL)

# viewport_add_licenses(<target>): copies LICENSE and THIRD-PARTY-LICENSES.txt beside it.
function(viewport_add_licenses target)
    add_custom_command(
        TARGET ${target}
        POST_BUILD
        COMMAND
            "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/THIRD-PARTY-LICENSES.txt"
            "${PROJECT_SOURCE_DIR}/LICENSE" "$<TARGET_FILE_DIR:${target}>"
        VERBATIM
    )
endfunction()

# Compiles HLSL shaders at build time with fxc (Windows SDK) into C++ headers holding the
# bytecode, so no shader files ship next to the executables.
include_guard(GLOBAL)

find_program(VIEWPORT_FXC fxc REQUIRED DOC "HLSL compiler from the Windows SDK")

# viewport_add_shader(<target> SOURCE <file.hlsl> PROFILE <vs_5_0|ps_5_0> VARIABLE <name>
#                     [DEPENDS <included files...>])
# Generates shaders/<name>.h (const BYTE <name>[]) and adds it to <target>'s include path.
function(viewport_add_shader target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE;PROFILE;VARIABLE" "DEPENDS")
    if(NOT arg_SOURCE OR NOT arg_PROFILE OR NOT arg_VARIABLE)
        message(FATAL_ERROR "viewport_add_shader(${target}) requires SOURCE, PROFILE and VARIABLE")
    endif()

    set(directory "${CMAKE_CURRENT_BINARY_DIR}/shaders")
    set(output "${directory}/${arg_VARIABLE}.h")
    # Relative paths are relative to the calling directory; absolute paths allow shared shaders.
    cmake_path(
        ABSOLUTE_PATH arg_SOURCE
        BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE source
    )
    list(TRANSFORM arg_DEPENDS PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
        COMMAND
            "${VIEWPORT_FXC}" /nologo /O3 /WX /Ges /T ${arg_PROFILE} /E main /Vn ${arg_VARIABLE} /Fh
            "${output}" "${source}"
        DEPENDS "${source}" ${arg_DEPENDS}
        COMMENT "Compiling shader ${arg_SOURCE}"
        VERBATIM
    )
    target_sources(${target} PRIVATE "${output}")
    target_include_directories(${target} PRIVATE "${directory}")
endfunction()

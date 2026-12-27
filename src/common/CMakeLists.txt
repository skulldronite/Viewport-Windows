find_package(wil CONFIG REQUIRED)

add_library(viewport_common STATIC)
add_library(viewport::common ALIAS viewport_common)

target_sources(
    viewport_common
    PRIVATE
        byte_io.hpp
        clock.hpp
        error.cpp
        error.hpp
        log.cpp
        log.hpp
        mmcss.hpp
        sample_summary.hpp
        test_pin.hpp
        text.cpp
        text.hpp
        timer_resolution.hpp
)

# The version label as constants (common/version.hpp), generated into the build tree.
configure_file(
    "${PROJECT_SOURCE_DIR}/cmake/version.hpp.in"
    "${PROJECT_BINARY_DIR}/generated/common/version.hpp"
    @ONLY
)

# Project headers are included as "common/...", "protocol/..." etc. relative to src/ (or to
# the generated directory, for the version header).
target_include_directories(
    viewport_common
    PUBLIC "${PROJECT_SOURCE_DIR}/src" "${PROJECT_BINARY_DIR}/generated"
)

# Logging exists in debug builds only (common/log.hpp): release builds write no log at all.
target_compile_definitions(viewport_common PUBLIC "VIEWPORT_LOGGING=$<IF:$<CONFIG:Debug>,1,0>")

target_link_libraries(
    viewport_common
    PUBLIC viewport::options WIL::WIL avrt winmm
    PRIVATE ole32 shell32
)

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
        text.cpp
        text.hpp
        timer_resolution.hpp
)

# Project headers are included as "common/...", "protocol/..." etc. relative to src/.
target_include_directories(viewport_common PUBLIC "${PROJECT_SOURCE_DIR}/src")

target_link_libraries(
    viewport_common
    PUBLIC viewport::options WIL::WIL avrt winmm
    PRIVATE ole32 shell32
)

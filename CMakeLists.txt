cmake_minimum_required(VERSION 3.28)

project(
    Viewport
    VERSION 1.0.4
    DESCRIPTION "Low-latency LAN remote desktop for Windows"
    LANGUAGES CXX
)

# The version people see (title bars, file properties, logs). Test builds before the first
# release are "1.0-preview.N"; the first release is "1.0", then "1.0.1", "1.0.2" and so on.
# Change the project VERSION above together with it (1.0.1 -> VERSION 1.0.1).
set(VIEWPORT_VERSION_LABEL "1.0.4")

if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not supported; configure with a CMake preset.")
endif()
if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "Viewport is Windows-only and requires an MSVC-compatible compiler.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# The project does not use C++20 modules; skip the per-file dependency scan.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Static CRT to match the x64-windows-static vcpkg triplet: each exe is self-contained, so the
# laptop does not need the Visual C++ redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# /Z7 debug info is embedded in object files, which avoids PDB contention under Ninja.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")

option(VIEWPORT_BUILD_TESTS "Build the unit tests" ON)
# Development only: lets the host start without a UAC prompt so its window can be inspected.
# Firewall changes then fail (and are reported); never use this for real builds.
option(VIEWPORT_DEV_UNELEVATED_HOST "Development: build the host with asInvoker" OFF)

# Testing only: a fixed PIN, so a test run needs no typing. Debug builds only (common/test_pin.hpp).
set(VIEWPORT_TEST_PIN "" CACHE STRING "Testing: a fixed six-digit PIN for Debug builds")
if(NOT VIEWPORT_TEST_PIN MATCHES "^([0-9][0-9][0-9][0-9][0-9][0-9])?$")
    message(FATAL_ERROR "VIEWPORT_TEST_PIN must be six digits, or empty")
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CompilerOptions)
include(Manifest)
include(Shaders)
include(VersionResource)

add_subdirectory(src)

if(VIEWPORT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Client-side video components, in a library so the unit tests can link them.
add_library(viewport_client_video STATIC)
add_library(viewport::client_video ALIAS viewport_client_video)

target_sources(
    viewport_client_video
    PRIVATE
        video/decoder_choice.cpp
        video/decoder_choice.hpp
        video/keyframe_gate.cpp
        video/keyframe_gate.hpp
        video/letterbox.hpp
        video/diagnostics.cpp
        video/diagnostics.hpp
        video/media_receiver.cpp
        video/media_receiver.hpp
        video/plane_uploader.cpp
        video/plane_uploader.hpp
        video/stream_statistics.cpp
        video/stream_statistics.hpp
        video/video_decoder.cpp
        video/video_decoder.hpp
        video/video_device.cpp
        video/video_device.hpp
        video/video_pipeline.cpp
        video/video_pipeline.hpp
        video/video_renderer.cpp
        video/video_renderer.hpp
)

foreach(debug_option VIEWPORT_DEBUG_SOFTWARE_DECODE VIEWPORT_DEBUG_BLT_PRESENT)
    if(${debug_option})
        message(WARNING "${debug_option} is ON: debugging build of the client")
        target_compile_definitions(viewport_client_video PRIVATE ${debug_option})
    endif()
endforeach()

# FFmpeg's decoders (LGPL, static, from vcpkg with only libavcodec and libavutil built).
find_package(FFMPEG REQUIRED)
target_include_directories(viewport_client_video SYSTEM PRIVATE ${FFMPEG_INCLUDE_DIRS})

target_link_libraries(
    viewport_client_video
    PUBLIC viewport::crypto viewport::net viewport::protocol d3d11 dxgi dxguid
    PRIVATE ${FFMPEG_LIBRARIES}
)

viewport_add_shader(
    viewport_client_video
    SOURCE "${PROJECT_SOURCE_DIR}/src/shaders/fullscreen_vs.hlsl"
    PROFILE vs_5_0
    VARIABLE g_fullscreen_vs
)
viewport_add_shader(
    viewport_client_video
    SOURCE video/shaders/nv12_to_rgb_ps.hlsl
    PROFILE ps_5_0
    VARIABLE g_nv12_to_rgb_ps
)

# Translation of window messages into input events.
add_library(viewport_client_input STATIC)
add_library(viewport::client_input ALIAS viewport_client_input)

target_sources(viewport_client_input PRIVATE input/input_mapping.cpp input/input_mapping.hpp)
target_link_libraries(viewport_client_input PUBLIC viewport::protocol user32)

add_executable(ViewportClient WIN32)

target_sources(
    ViewportClient
    PRIVATE
        app.cpp
        app.hpp
        main.cpp
        session_mailbox.cpp
        session_mailbox.hpp
        stats_reporter.cpp
        stats_reporter.hpp
        stream_player.cpp
        stream_player.hpp
        ui/connect_window.cpp
        ui/connect_window.hpp
        ui/cursor_image.cpp
        ui/cursor_image.hpp
        ui/input_capture.cpp
        ui/input_capture.hpp
        ui/keyboard_hook.cpp
        ui/keyboard_hook.hpp
        ui/stream_window.cpp
        ui/stream_window.hpp
        wifi_link.cpp
        wifi_link.hpp
)

target_link_libraries(
    ViewportClient
    PRIVATE
        viewport::options
        viewport::client_input
        viewport::client_video
        viewport::session
        viewport::ui
        wlanapi
)

if(VIEWPORT_DEBUG_FORCE_H264)
    message(WARNING "VIEWPORT_DEBUG_FORCE_H264 is ON: the client always asks for H.264")
    target_compile_definitions(ViewportClient PRIVATE VIEWPORT_DEBUG_FORCE_H264)
endif()

# The client never needs administrator rights.
viewport_add_manifest(ViewportClient DESCRIPTION "Viewport client" LEVEL asInvoker)
viewport_add_version_resource(ViewportClient DESCRIPTION "Viewport client")

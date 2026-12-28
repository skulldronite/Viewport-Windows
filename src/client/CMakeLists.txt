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

# Playback of the PC's sound.
add_library(viewport_client_audio STATIC)
add_library(viewport::client_audio ALIAS viewport_client_audio)

target_sources(
    viewport_client_audio
    PRIVATE
        audio/audio_output.cpp
        audio/audio_output.hpp
        audio/audio_player.cpp
        audio/audio_player.hpp
        audio/drift_resampler.cpp
        audio/drift_resampler.hpp
        audio/jitter_buffer.cpp
        audio/jitter_buffer.hpp
)
target_link_libraries(viewport_client_audio PUBLIC viewport::audio)

# Translation of window messages into input events, and the host's pointer resized for this
# display (window-free, so the unit tests can link them).
add_library(viewport_client_input STATIC)
add_library(viewport::client_input ALIAS viewport_client_input)

target_sources(
    viewport_client_input
    PRIVATE
        input/hook_key_rule.hpp
        input/input_mapping.cpp
        input/input_mapping.hpp
        input/local_keys.hpp
        ui/cursor_scale.cpp
        ui/cursor_scale.hpp
)
target_link_libraries(viewport_client_input PUBLIC viewport::protocol user32)

# Session-level client logic that needs no window: reconnection timing and saved settings.
add_library(viewport_client_core STATIC)
add_library(viewport::client_core ALIAS viewport_client_core)

target_sources(
    viewport_client_core
    PRIVATE
        reconnector.cpp
        reconnector.hpp
        saved_pcs.cpp
        saved_pcs.hpp
        settings.cpp
        settings.hpp
        stream_quality.cpp
        stream_quality.hpp
)
target_link_libraries(
    viewport_client_core
    PUBLIC viewport::common viewport::protocol
    PRIVATE viewport::net ole32 shell32
)

add_executable(ViewportClient WIN32)

target_sources(
    ViewportClient
    PRIVATE
        app.cpp
        app.hpp
        main.cpp
        session_connect.cpp
        session_connect.hpp
        session_controller.cpp
        session_controller.hpp
        session_mailbox.cpp
        session_mailbox.hpp
        stats_reporter.cpp
        stats_reporter.hpp
        stream_player.cpp
        stream_player.hpp
        ui/address_picker.cpp
        ui/address_picker.hpp
        ui/connect_window.cpp
        ui/connect_window.hpp
        ui/cursor_image.cpp
        ui/cursor_image.hpp
        ui/input_capture.cpp
        ui/input_capture.hpp
        ui/keyboard_hook.cpp
        ui/keyboard_hook.hpp
        ui/option_boxes.cpp
        ui/option_boxes.hpp
        ui/overlay_button.cpp
        ui/overlay_button.hpp
        ui/quality_options.cpp
        ui/quality_options.hpp
        ui/status_banner.cpp
        ui/status_banner.hpp
        ui/stream_window.cpp
        ui/stream_window.hpp
        wifi_link.cpp
        wifi_link.hpp
)

target_link_libraries(
    ViewportClient
    PRIVATE
        viewport::options
        viewport::about
        viewport::clipboard
        viewport::client_audio
        viewport::client_core
        viewport::client_input
        viewport::client_video
        viewport::session
        viewport::ui
        comctl32
        wlanapi
)

# The client never needs administrator rights.
viewport_add_manifest(ViewportClient DESCRIPTION "Viewport client" LEVEL asInvoker)
viewport_add_version_resource(ViewportClient DESCRIPTION "Viewport client")
viewport_add_licenses(ViewportClient)

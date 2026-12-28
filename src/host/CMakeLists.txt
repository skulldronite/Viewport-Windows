# Host-side components, in a library so the unit tests can link them.
add_library(viewport_host_broker STATIC)
add_library(viewport::host_broker ALIAS viewport_host_broker)

target_sources(
    viewport_host_broker
    PRIVATE
        broker/firewall.cpp
        broker/firewall.hpp
        broker/host_media.cpp
        broker/host_media.hpp
        broker/stream_config.cpp
        broker/stream_config.hpp
)

target_link_libraries(
    viewport_host_broker
    PUBLIC viewport::common viewport::protocol viewport::crypto viewport::net
    PRIVATE ole32 oleaut32
)

# Giving the screen the client's resolution and zoom for a session.
add_library(viewport_host_display STATIC)
add_library(viewport::host_display ALIAS viewport_host_display)

target_sources(
    viewport_host_display
    PRIVATE
        display/display_matcher.cpp
        display/display_matcher.hpp
        display/display_mode.cpp
        display/display_mode.hpp
        display/display_scale.cpp
        display/display_scale.hpp
)
target_link_libraries(viewport_host_display PUBLIC viewport::common user32 PRIVATE ole32 shell32)

# Following the desktop that receives input (UAC prompts, lock screen).
add_library(viewport_host_system STATIC)
add_library(viewport::host_system ALIAS viewport_host_system)

target_sources(viewport_host_system PRIVATE system/input_desktop.cpp system/input_desktop.hpp)
target_link_libraries(viewport_host_system PUBLIC viewport::common user32)

# Input injection (SendInput).
add_library(viewport_host_input STATIC)
add_library(viewport::host_input ALIAS viewport_host_input)

target_sources(viewport_host_input PRIVATE input/input_injector.cpp input/input_injector.hpp)
target_link_libraries(
    viewport_host_input
    PUBLIC viewport::common viewport::protocol user32
    PRIVATE viewport::host_system
)

# The PC's sound: loopback capture and Opus encoding.
add_library(viewport_host_audio STATIC)
add_library(viewport::host_audio ALIAS viewport_host_audio)

target_sources(
    viewport_host_audio
    PRIVATE
        audio/audio_bursts.hpp
        audio/audio_streamer.cpp
        audio/audio_streamer.hpp
        audio/loopback_capture.cpp
        audio/loopback_capture.hpp
)
target_link_libraries(viewport_host_audio PUBLIC viewport::audio)

# Capture, conversion and encoding on the GPU.
add_library(viewport_host_video STATIC)
add_library(viewport::host_video ALIAS viewport_host_video)

target_sources(
    viewport_host_video
    PRIVATE
        video/amf_config.cpp
        video/amf_config.hpp
        video/amf_encoder.cpp
        video/amf_encoder.hpp
        video/desktop_duplicator.cpp
        video/desktop_duplicator.hpp
        video/encoder_choice.cpp
        video/encoder_choice.hpp
        video/frame_bridge.cpp
        video/frame_bridge.hpp
        video/frame_pacer.cpp
        video/frame_pacer.hpp
        video/gpu_device.cpp
        video/gpu_device.hpp
        video/luma_scaler.cpp
        video/luma_scaler.hpp
        video/nv12_converter.cpp
        video/nv12_converter.hpp
        video/nvenc_encoder.cpp
        video/nvenc_encoder.hpp
        video/nvenc_library.cpp
        video/nvenc_library.hpp
        video/pointer_shape.cpp
        video/pointer_shape.hpp
        video/qsv_encoder.cpp
        video/qsv_encoder.hpp
        video/qsv_session.cpp
        video/qsv_session.hpp
        video/rotation.hpp
        video/send_statistics.cpp
        video/send_statistics.hpp
        video/video_encoder.hpp
        video/video_streamer.cpp
        video/video_streamer.hpp
)

# NVENC headers (MIT, from the vcpkg ffnvcodec port); the DLL comes with the NVIDIA driver.
find_path(VIEWPORT_FFNVCODEC_INCLUDE_DIR "ffnvcodec/nvEncodeAPI.h" REQUIRED)
target_include_directories(viewport_host_video SYSTEM PUBLIC "${VIEWPORT_FFNVCODEC_INCLUDE_DIR}")

# AMD AMF headers (MIT, vcpkg amd-amf); amfrt64.dll comes with AMD's display driver.
find_path(VIEWPORT_AMF_INCLUDE_DIR "AMF/core/Factory.h" REQUIRED)
target_include_directories(viewport_host_video SYSTEM PRIVATE "${VIEWPORT_AMF_INCLUDE_DIR}")

# Intel oneVPL dispatcher (MIT, vcpkg libvpl); the runtime comes with Intel's display driver.
find_package(VPL CONFIG REQUIRED)

target_link_libraries(
    viewport_host_video
    PUBLIC viewport::host_broker d3d11 dxgi
    PRIVATE VPL::dispatcher viewport::host_system shcore
)

viewport_add_shader(
    viewport_host_video
    SOURCE "${PROJECT_SOURCE_DIR}/src/shaders/fullscreen_vs.hlsl"
    PROFILE vs_5_0
    VARIABLE g_fullscreen_vs
)
viewport_add_shader(
    viewport_host_video
    SOURCE video/shaders/luma_rows_ps.hlsl
    PROFILE ps_5_0
    VARIABLE g_luma_rows_ps
    DEPENDS video/shaders/nv12_common.hlsli video/shaders/luma_scale.hlsli
)
viewport_add_shader(
    viewport_host_video
    SOURCE video/shaders/luma_columns_ps.hlsl
    PROFILE ps_5_0
    VARIABLE g_luma_columns_ps
    DEPENDS video/shaders/nv12_common.hlsli video/shaders/luma_scale.hlsli
)
viewport_add_shader(
    viewport_host_video
    SOURCE video/shaders/nv12_chroma_ps.hlsl
    PROFILE ps_5_0
    VARIABLE g_nv12_chroma_ps
    DEPENDS video/shaders/nv12_common.hlsli
)
viewport_add_shader(
    viewport_host_video
    SOURCE video/shaders/nv12_colour_even_rows_ps.hlsl
    PROFILE ps_5_0
    VARIABLE g_nv12_colour_even_rows_ps
    DEPENDS video/shaders/nv12_common.hlsli
)
viewport_add_shader(
    viewport_host_video
    SOURCE video/shaders/nv12_colour_odd_columns_ps.hlsl
    PROFILE ps_5_0
    VARIABLE g_nv12_colour_odd_columns_ps
    DEPENDS video/shaders/nv12_common.hlsli
)
viewport_add_shader(
    viewport_host_video
    SOURCE video/shaders/nv12_colour_odd_rows_ps.hlsl
    PROFILE ps_5_0
    VARIABLE g_nv12_colour_odd_rows_ps
    DEPENDS video/shaders/nv12_common.hlsli
)

# The work on the desktop itself, behind the HostEngine interface.
add_library(viewport_host_engine STATIC)
add_library(viewport::host_engine ALIAS viewport_host_engine)

target_sources(
    viewport_host_engine
    PRIVATE engine/host_engine.hpp engine/local_engine.cpp engine/local_engine.hpp
)
target_link_libraries(
    viewport_host_engine
    PUBLIC viewport::host_video viewport::host_audio viewport::host_input
)

# What crosses between the host window and its agent process.
add_library(viewport_host_ipc STATIC)
add_library(viewport::host_ipc ALIAS viewport_host_ipc)

target_sources(
    viewport_host_ipc
    PRIVATE
        ipc/agent_commands.cpp
        ipc/agent_events.cpp
        ipc/agent_messages.hpp
        ipc/identity.cpp
        ipc/identity.hpp
        ipc/peer.cpp
        ipc/peer.hpp
        ipc/pipe.cpp
        ipc/pipe.hpp
        ipc/pipe_endpoints.cpp
        ipc/process_job.cpp
        ipc/process_job.hpp
        ipc/remote_engine.cpp
        ipc/remote_engine.hpp
)
target_link_libraries(viewport_host_ipc PUBLIC viewport::host_engine PRIVATE advapi32 bcrypt)

# The agent process: serving the desktop work over the pipe, and starting it.
add_library(viewport_host_agent STATIC)
add_library(viewport::host_agent ALIAS viewport_host_agent)

target_sources(
    viewport_host_agent
    PRIVATE
        agent/agent_main.cpp
        agent/agent_main.hpp
        agent/agent_server.cpp
        agent/agent_server.hpp
        broker/agent_link.cpp
        broker/agent_link.hpp
        broker/helper_process.cpp
        broker/helper_process.hpp
)
target_link_libraries(viewport_host_agent PUBLIC viewport::host_ipc PRIVATE viewport::ui ole32)

# The temporary service: the locked folder it runs from, installing it, and running as it.
add_library(viewport_host_service STATIC)
add_library(viewport::host_service ALIAS viewport_host_service)

target_sources(
    viewport_host_service
    PRIVATE
        service/agent_keeper.cpp
        service/agent_keeper.hpp
        service/agent_process.cpp
        service/agent_process.hpp
        service/sas_policy.cpp
        service/sas_policy.hpp
        service/service_control.cpp
        service/service_control.hpp
        service/service_main.cpp
        service/service_main.hpp
        service/service_session.cpp
        service/service_session.hpp
        service/staging.cpp
        service/staging.hpp
)
target_link_libraries(
    viewport_host_service
    PUBLIC viewport::common
    PRIVATE viewport::host_broker viewport::host_ipc viewport::ui advapi32 ole32 shell32
)

# Drag and drop: where dropped files go on this PC, and the tile they are dragged onto.
add_library(viewport_host_drop STATIC)
add_library(viewport::host_drop ALIAS viewport_host_drop)

target_sources(
    viewport_host_drop
    PRIVATE
        drop/app_identity.hpp
        drop/close_prompt.cpp
        drop/close_prompt.hpp
        drop/drop_destination.cpp
        drop/drop_destination.hpp
        drop/drop_tile.cpp
        drop/drop_tile.hpp
        drop/dropped_paths.cpp
        drop/dropped_paths.hpp
        drop/host_messages.cpp
        drop/host_messages.hpp
        drop/log_row.hpp
        drop/log_tree.cpp
        drop/log_tree.hpp
        drop/outbox.cpp
        drop/outbox.hpp
        drop/send_log.cpp
        drop/send_log.hpp
        drop/shell_user.cpp
        drop/shell_user.hpp
        drop/tile_items.cpp
        drop/tile_items.hpp
        drop/tile_messages.cpp
        drop/tile_messages.hpp
        drop/tile_progress.cpp
        drop/tile_progress.hpp
        drop/tile_settings.cpp
        drop/tile_settings.hpp
)
target_link_libraries(
    viewport_host_drop
    PUBLIC viewport::common viewport::protocol viewport::ui
    PRIVATE viewport::host_ipc advapi32 ole32 oleaut32 shell32 shlwapi user32 uuid
)

# Runs as the ordinary user: Windows lets nothing be dragged onto the elevated host window.
add_executable(ViewportDropTile WIN32)

target_sources(
    ViewportDropTile
    PRIVATE
        drop/measurer.cpp
        drop/measurer.hpp
        drop/log_list.cpp
        drop/log_list.hpp
        drop/log_window.cpp
        drop/log_window.hpp
        drop/pick_items.cpp
        drop/pick_items.hpp
        drop/tile_list.cpp
        drop/tile_list.hpp
        drop/tile_main.cpp
        drop/tile_pipe.cpp
        drop/tile_pipe.hpp
        drop/tile_window.cpp
        drop/tile_window.hpp
)
target_link_libraries(
    ViewportDropTile
    PRIVATE
        viewport::options
        viewport::clipboard
        viewport::host_drop
        viewport::ui
        comctl32
        gdi32
        ole32
        shell32
        user32
        uuid
)
viewport_add_manifest(ViewportDropTile DESCRIPTION "Viewport drop tile" LEVEL asInvoker)
# The second icon is for the tile's own taskbar button.
viewport_add_version_resource(
    ViewportDropTile
    DESCRIPTION "Viewport drop tile"
    SECOND_ICON "${PROJECT_SOURCE_DIR}/src/ui/send_to_pc.ico"
)

add_executable(ViewportHost WIN32)

target_sources(
    ViewportHost
    PRIVATE
        app.cpp
        app.hpp
        desktop.cpp
        desktop.hpp
        main.cpp
        session_setup.cpp
        session_setup.hpp
        shared_clipboard.cpp
        shared_clipboard.hpp
        ui/host_window.cpp
        ui/host_window.hpp
)

target_link_libraries(
    ViewportHost
    PRIVATE
        viewport::options
        viewport::clipboard
        viewport::host_broker
        viewport::host_display
        viewport::about
        viewport::host_drop
        viewport::host_engine
        viewport::host_agent
        viewport::host_service
        viewport::session
        viewport::ui
        ole32
        shell32
)

# The host registers a temporary service and a firewall rule, so it must run elevated.
if(VIEWPORT_DEV_UNELEVATED_HOST)
    message(WARNING "VIEWPORT_DEV_UNELEVATED_HOST is ON: the host will not request elevation")
    set(host_execution_level asInvoker)
    # Loopback only and no firewall changes, so Windows never prompts about the dev build.
    target_compile_definitions(ViewportHost PRIVATE VIEWPORT_DEV_UNELEVATED_HOST)
else()
    set(host_execution_level requireAdministrator)
endif()
viewport_add_manifest(ViewportHost DESCRIPTION "Viewport host" LEVEL ${host_execution_level})
viewport_add_version_resource(ViewportHost DESCRIPTION "Viewport host")
# The host starts the tile from its own folder.
add_dependencies(ViewportHost ViewportDropTile)
viewport_add_licenses(ViewportHost)

find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

# viewport_add_test(<name> [SERIAL] SOURCES <files...> [LIBRARIES <targets...>])
# Builds a GoogleTest executable and registers each of its tests with CTest.
function(viewport_add_test name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "SERIAL" "" "SOURCES;LIBRARIES")
    if(NOT arg_SOURCES)
        message(FATAL_ERROR "viewport_add_test(${name}) requires SOURCES")
    endif()

    add_executable(${name} ${arg_SOURCES})
    target_link_libraries(
        ${name}
        PRIVATE viewport::options GTest::gtest GTest::gtest_main ${arg_LIBRARIES}
    )
    gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST PROPERTIES RUN_SERIAL ${arg_SERIAL})
endfunction()

viewport_add_test(
    viewport_common_tests
    SOURCES
        common/byte_io_test.cpp
        common/error_test.cpp
        common/log_test.cpp
        common/sample_summary_test.cpp
        common/text_test.cpp
    LIBRARIES viewport::common
)

viewport_add_test(
    viewport_audio_tests
    SOURCES audio/opus_codec_test.cpp
    LIBRARIES viewport::audio
)

# SERIAL: the clipboard tests share one private clipboard.
viewport_add_test(
    viewport_clipboard_tests
    SERIAL
    SOURCES
        clipboard/clipboard_share_test.cpp
        clipboard/clipboard_transfer_test.cpp
        clipboard/copy_ahead_test.cpp
        clipboard/drop_target_test.cpp
        clipboard/file_receiver_test.cpp
        clipboard/offer_test.cpp
        clipboard/sent_drops_test.cpp
        clipboard/sparse_file_test.cpp
        clipboard/system_clipboard_test.cpp
    LIBRARIES viewport::clipboard viewport::crypto viewport::net ole32 shell32
)

viewport_add_test(viewport_about_tests SOURCES about/about_test.cpp LIBRARIES viewport::about)
viewport_add_licenses(viewport_about_tests)

viewport_add_test(
    viewport_ui_tests
    SOURCES
        ui/info_button_test.cpp
        ui/modal_test.cpp
        ui/size_keeper_test.cpp
        ui/theme_palette_test.cpp
    LIBRARIES viewport::ui
)

viewport_add_test(
    viewport_protocol_tests
    SOURCES
        protocol/audio_packet_test.cpp
        protocol/bulk_messages_test.cpp
        protocol/bulk_parts_test.cpp
        protocol/control_messages_test.cpp
        protocol/input_events_test.cpp
        protocol/input_packet_test.cpp
        protocol/input_sequencing_test.cpp
        protocol/offered_path_test.cpp
        protocol/stream_stats_test.cpp
        protocol/video_framing_test.cpp
        protocol/video_packet_test.cpp
    LIBRARIES viewport::protocol
)

viewport_add_test(
    viewport_crypto_tests
    SOURCES
        crypto/cpace_test.cpp
        crypto/handshake_messages_test.cpp
        crypto/handshake_test.cpp
        crypto/pin_test.cpp
        crypto/replay_window_test.cpp
        crypto/secure_channel_test.cpp
        crypto/sodium_test.cpp
    LIBRARIES viewport::crypto viewport::protocol
)

viewport_add_test(
    viewport_net_tests
    SOURCES net/endpoint_test.cpp net/tcp_test.cpp net/udp_test.cpp
    LIBRARIES viewport::net
)

viewport_add_test(
    viewport_session_tests
    SOURCES
        session/handshake_io_test.cpp
        session/resume_slot_test.cpp
        session/session_flow_test.cpp
    LIBRARIES viewport::session
)

viewport_add_test(
    viewport_client_tests
    SOURCES
        client/audio_chain_test.cpp
        client/audio_output_test.cpp
        client/cursor_scale_test.cpp
        client/decoder_choice_test.cpp
        client/drift_resampler_test.cpp
        client/hook_key_rule_test.cpp
        client/input_mapping_test.cpp
        client/jitter_buffer_test.cpp
        client/keyframe_gate_test.cpp
        client/local_keys_test.cpp
        client/media_receiver_test.cpp
        client/reconnector_test.cpp
        client/saved_pcs_test.cpp
        client/settings_test.cpp
        client/stream_quality_test.cpp
        client/stream_statistics_test.cpp
        client/video_decoder_test.cpp
    # The host's encoder produces real video for the decoder tests.
    LIBRARIES
        viewport::client_audio
        viewport::client_core
        viewport::client_input
        viewport::client_video
        viewport::host_video
)

viewport_add_test(
    viewport_host_tests
    SOURCES
        host/agent_messages_test.cpp
        host/agent_pipe_test.cpp
        host/audio_bursts_test.cpp
        host/audio_capture_test.cpp
        host/desktop_capture_test.cpp
        host/display_match_test.cpp
        host/drop_test.cpp
        host/tile_items_test.cpp
        host/tile_messages_test.cpp
        host/send_log_test.cpp
        host/encoder_choice_test.cpp
        host/firewall_test.cpp
        host/frame_bridge_test.cpp
        host/frame_pacer_test.cpp
        host/host_media_input_test.cpp
        host/host_media_test.cpp
        host/input_injector_test.cpp
        host/encoder_effort_test.cpp
        host/nv12_converter_test.cpp
        host/nv12_full_colour_test.cpp
        host/nvenc_encoder_test.cpp
        host/pointer_shape_test.cpp
        host/remote_engine_test.cpp
        host/service_test.cpp
        host/send_statistics_test.cpp
        host/video_streamer_test.cpp
        host/stream_config_test.cpp
    LIBRARIES
        viewport::host_broker
        viewport::host_display
        viewport::host_drop
        viewport::host_engine
        viewport::host_agent
        viewport::host_service
        viewport::host_system
        ole32
)
target_compile_definitions(
    viewport_host_tests
    PRIVATE VIEWPORT_DROP_TILE_PROGRAM=L"$<TARGET_FILE:ViewportDropTile>"
)
add_dependencies(viewport_host_tests ViewportDropTile)

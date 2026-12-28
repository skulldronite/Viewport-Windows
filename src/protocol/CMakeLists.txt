add_library(viewport_protocol STATIC)
add_library(viewport::protocol ALIAS viewport_protocol)

target_sources(
    viewport_protocol
    PRIVATE
        audio_packet.cpp
        bulk_messages.cpp
        bulk_messages.hpp
        bulk_parts.cpp
        bulk_parts.hpp
        offered_path.cpp
        offered_path.hpp
        clipboard_chunk.cpp
        clipboard_chunk.hpp
        audio_packet.hpp
        constants.hpp
        control_messages.cpp
        control_messages.hpp
        datagram.hpp
        input_events.cpp
        input_events.hpp
        input_packet.cpp
        input_packet.hpp
        input_sequencing.cpp
        input_sequencing.hpp
        stream_negotiation.cpp
        stream_negotiation.hpp
        stream_stats.cpp
        stream_stats.hpp
        video_framing.cpp
        video_framing.hpp
        video_packet.cpp
        video_packet.hpp
)

target_link_libraries(viewport_protocol PUBLIC viewport::common)

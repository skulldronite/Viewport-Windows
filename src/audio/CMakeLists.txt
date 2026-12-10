# Audio shared by host and client: the Opus codec and Windows audio-device helpers.
find_package(Opus CONFIG REQUIRED)

add_library(viewport_audio STATIC)
add_library(viewport::audio ALIAS viewport_audio)

target_sources(viewport_audio PRIVATE endpoint.cpp endpoint.hpp opus_codec.cpp opus_codec.hpp)

target_link_libraries(
    viewport_audio
    PUBLIC viewport::common viewport::protocol ole32
    PRIVATE Opus::opus ksuser
)

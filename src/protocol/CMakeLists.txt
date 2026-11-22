add_library(viewport_protocol STATIC)
add_library(viewport::protocol ALIAS viewport_protocol)

target_sources(viewport_protocol PRIVATE constants.hpp control_messages.cpp control_messages.hpp)

target_link_libraries(viewport_protocol PUBLIC viewport::common)

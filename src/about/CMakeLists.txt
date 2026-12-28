# The About window both programs have.
add_library(viewport_about STATIC)
add_library(viewport::about ALIAS viewport_about)

target_sources(
    viewport_about
    PRIVATE about_window.cpp about_window.hpp capabilities.cpp capabilities.hpp
)

target_link_libraries(
    viewport_about
    PUBLIC viewport::ui
    PRIVATE viewport::client_video viewport::host_video
)

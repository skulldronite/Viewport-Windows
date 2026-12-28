# The About window both programs have, and the license texts they carry.
add_library(viewport_about STATIC)
add_library(viewport::about ALIAS viewport_about)

target_sources(
    viewport_about
    PRIVATE
        about_window.cpp
        about_window.hpp
        capabilities.cpp
        capabilities.hpp
        license_text.cpp
        license_text.hpp
        licenses_window.cpp
        licenses_window.hpp
)

target_link_libraries(
    viewport_about
    PUBLIC viewport::ui
    PRIVATE viewport::client_video viewport::host_video uxtheme
)

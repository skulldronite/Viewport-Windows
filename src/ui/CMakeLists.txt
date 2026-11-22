add_library(viewport_ui STATIC)
add_library(viewport::ui ALIAS viewport_ui)

target_sources(viewport_ui PRIVATE controls.cpp controls.hpp window.cpp window.hpp)

target_link_libraries(viewport_ui PUBLIC viewport::common user32 gdi32)

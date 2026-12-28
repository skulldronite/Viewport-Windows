add_library(viewport_ui STATIC)
add_library(viewport::ui ALIAS viewport_ui)

target_sources(
    viewport_ui
    PRIVATE
        controls.cpp
        controls.hpp
        confirm.cpp
        confirm.hpp
        info_button.cpp
        info_button.hpp
        modal.cpp
        modal.hpp
        size_keeper.cpp
        size_keeper.hpp
        theme.cpp
        theme.hpp
        theme_controls.cpp
        theme_fields.cpp
        theme_palette.hpp
        window.cpp
        window.hpp
)

target_link_libraries(
    viewport_ui
    PUBLIC viewport::common user32 gdi32
    PRIVATE comctl32 d2d1 dwmapi uxtheme runtimeobject
)

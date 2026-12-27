add_library(viewport_clipboard STATIC)
add_library(viewport::clipboard ALIAS viewport_clipboard)

target_sources(
    viewport_clipboard
    PRIVATE
        clipboard_item.hpp
        clipboard_sync.cpp
        clipboard_sync.hpp
        clipboard_transfer.cpp
        clipboard_transfer.hpp
        system_clipboard.cpp
        system_clipboard.hpp
)

target_link_libraries(
    viewport_clipboard
    PUBLIC viewport::common viewport::protocol
    PRIVATE cabinet user32 gdi32
)

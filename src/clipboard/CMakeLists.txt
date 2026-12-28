add_library(viewport_clipboard STATIC)
add_library(viewport::clipboard ALIAS viewport_clipboard)

target_sources(
    viewport_clipboard
    PRIVATE
        clipboard_item.hpp
        copy_ahead.cpp
        copy_ahead.hpp
        clipboard_share.cpp
        clipboard_share.hpp
        drop_target.cpp
        drop_target.hpp
        drops.cpp
        drops.hpp
        file_receiver.cpp
        file_receiver.hpp
        fetcher.cpp
        fetcher.hpp
        file_list.cpp
        file_list.hpp
        local_offer.cpp
        local_offer.hpp
        remote_data.cpp
        remote_data.hpp
        remote_stream.cpp
        remote_stream.hpp
        sent_drops.cpp
        sent_drops.hpp
        share_clipboard.cpp
        share_worker.hpp
        sparse_file.cpp
        sparse_file.hpp
        win32_clipboard.cpp
        win32_clipboard.hpp
        clipboard_sync.cpp
        clipboard_sync.hpp
        clipboard_transfer.cpp
        clipboard_transfer.hpp
        system_clipboard.cpp
        system_clipboard.hpp
)

target_link_libraries(
    viewport_clipboard
    PUBLIC viewport::common viewport::protocol viewport::session
    PRIVATE cabinet user32 gdi32 ole32 shell32 uuid
)

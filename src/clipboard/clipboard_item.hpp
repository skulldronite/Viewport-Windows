// One thing on the clipboard that Viewport shares: text or a picture.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol/control_messages.hpp"

namespace viewport::clipboard {

struct ClipboardItem {
    protocol::ClipboardKind kind = protocol::ClipboardKind::Text;
    std::uint16_t width = 0; ///< Pictures only, as is height.
    std::uint16_t height = 0;
    std::vector<std::byte> bytes; ///< UTF-8 text, or BGRA pixels with the top row first.

    bool operator==(const ClipboardItem&) const = default;
};

} // namespace viewport::clipboard

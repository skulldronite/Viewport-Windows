// One offered file as a read-only stream that fetches its bytes while it is read.

#pragma once

#include <windows.h>

#include <objidl.h>
#include <wil/com.h>

#include <cstdint>
#include <memory>
#include <string>

#include <functional>
#include <optional>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

struct RemoteFile {
    std::uint32_t offer = 0;
    std::uint32_t index = 0;
    std::uint64_t size = 0;
    std::wstring name; ///< Without folders.
};

/// Gives a piece of a file; std::nullopt if it cannot be had.
using PieceSource =
    std::function<std::optional<protocol::ClipboardData>(const protocol::ClipboardFetch&)>;

/// nullptr if out of memory.
[[nodiscard]] wil::com_ptr_nothrow<IStream> make_remote_stream(RemoteFile file, PieceSource source);

} // namespace viewport::clipboard

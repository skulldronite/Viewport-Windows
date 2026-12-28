// One offered file as a read-only stream that fetches its bytes while it is read.

#pragma once

#include <windows.h>

#include <objidl.h>
#include <wil/com.h>

#include <cstdint>
#include <memory>
#include <string>

#include "clipboard/fetcher.hpp"

namespace viewport::clipboard {

struct RemoteFile {
    std::uint32_t offer = 0;
    std::uint32_t index = 0;
    std::uint64_t size = 0;
    std::wstring name; ///< Without folders.
};

/// nullptr if out of memory.
[[nodiscard]] wil::com_ptr_nothrow<IStream>
make_remote_stream(RemoteFile file, std::shared_ptr<Fetcher> fetcher);

} // namespace viewport::clipboard

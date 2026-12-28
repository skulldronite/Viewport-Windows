// The other computer's offer as a clipboard data object of this one.
//
// Nothing is transferred until a program pastes: it then asks this object, which fetches. Files
// are offered the way virtual files are (file descriptors plus one stream per file), so
// Explorer creates them itself, shows its own progress window, and can be cancelled.

#pragma once

#include <windows.h>

#include <objidl.h>
#include <wil/com.h>

#include <memory>

#include "clipboard/copy_ahead.hpp"
#include "clipboard/fetcher.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

/// nullptr if the offer holds nothing. Hand it to OleSetClipboard on an OLE thread. With
/// head, the files are read from what it has fetched.
[[nodiscard]] wil::com_ptr_nothrow<IDataObject> make_remote_data(
    protocol::ClipboardOffer offer,
    std::shared_ptr<Fetcher> fetcher,
    std::shared_ptr<CopyAhead> ahead = nullptr
);

} // namespace viewport::clipboard

// Sending a bulk message that is too large for one frame (an offer of very many files).
//
// Such a message crosses in parts: u8 type, u8 1 on the last part (else 0), then the next
// bytes of the encoded message. Messages that fit one frame are sent as they are, and may come
// between the parts of a large one, so the data of a running paste does not wait for it.

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "common/error.hpp"

namespace viewport::protocol {

/// Most bytes of a message in one part; a message up to this size is not split.
inline constexpr std::size_t k_bulk_part_size = std::size_t{1} * 1024U * 1024U;

/// The frames to send for an encoded bulk message, in order.
[[nodiscard]] std::vector<std::vector<std::byte>>
split_bulk_message(std::span<const std::byte> message);

/// Puts received frames back together. One per connection; used by its reading thread only.
class BulkAssembler {
public:
    /// The message a frame completes: the frame itself if it is not a part; std::nullopt while
    /// parts are still missing. ErrorKind::Protocol if a part is malformed or the message would
    /// exceed k_max_bulk_message_size.
    [[nodiscard]] Result<std::optional<std::vector<std::byte>>> take(std::vector<std::byte> frame);

private:
    std::vector<std::byte> m_whole; ///< The parts so far.
};

} // namespace viewport::protocol

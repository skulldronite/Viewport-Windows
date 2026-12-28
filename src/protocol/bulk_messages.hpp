// Messages of the bulk connection: the "Everything" clipboard.
//
// A second encrypted TCP connection of the session carries them, so large data never waits in
// front of input or control messages. Copying only sends an offer (which formats, which files).
// Data moves when something is pasted: the pasting side asks for one piece at a time, so little
// is ever in flight beside the video, and cancelling is simply not asking any more.
//
// Wire format of one message (before encryption): u8 type, then its payload; integers
// little-endian. Decoding is strict, and every decoded file name is safe to create (see
// offered_path.hpp).

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "protocol/constants.hpp"

namespace viewport::protocol {

/// Largest bulk message (an offer of very many files), before encryption. It crosses in parts
/// if it is larger than one frame should be (bulk_parts.hpp).
inline constexpr std::size_t k_max_bulk_message_size = std::size_t{40} * 1024U * 1024U;
/// Largest piece of data one request may ask for.
inline constexpr std::uint32_t k_max_bulk_read = 256U * 1024U;
/// Most files and folders in one offer.
inline constexpr std::size_t k_max_offered_files = 200'000;
/// Largest clipboard format (not file) that can be pasted: it is held in memory. Room for a
/// bitmap of k_max_clipboard_image_pixels with its header.
inline constexpr std::uint64_t k_max_offered_format_size = std::uint64_t{257} * 1024U * 1024U;

enum class ClipboardFormat : std::uint8_t {
    Text = 0, ///< CF_UNICODETEXT: UTF-16, without the terminating zero.
    Html = 1, ///< "HTML Format".
    Rtf = 2,  ///< "Rich Text Format".
    Png = 3,  ///< "PNG".
    Dib = 4,  ///< CF_DIBV5.
};
inline constexpr std::uint8_t k_clipboard_format_count = 5;

[[nodiscard]] constexpr std::uint8_t format_bit(ClipboardFormat format) noexcept {
    return static_cast<std::uint8_t>(1U << static_cast<unsigned>(format));
}

struct OfferedFile {
    std::string path;           ///< UTF-8, relative, folders separated by backslashes.
    std::uint64_t size = 0;     ///< 0 for a folder.
    std::uint64_t modified = 0; ///< Last write time as a Windows FILETIME.
    bool directory = false;

    bool operator==(const OfferedFile&) const = default;
};

/// What was just copied. Replaces the previous offer; with no formats and no files it only
/// withdraws it. Either `formats` or `files` is used, not both.
struct ClipboardOffer {
    std::uint32_t id = 0;
    std::uint8_t formats = 0; ///< format_bit() of each format on offer.
    std::vector<OfferedFile> files;

    bool operator==(const ClipboardOffer&) const = default;
};

enum class FetchKind : std::uint8_t {
    Format = 1, ///< `index` is a ClipboardFormat.
    File = 2,   ///< `index` is a position in the offer's files.
};

/// Asks for a piece of something in the current offer. There is no way to name anything else.
struct ClipboardFetch {
    std::uint32_t request = 0; ///< Repeated in the answer.
    std::uint32_t offer = 0;
    FetchKind kind = FetchKind::Format;
    std::uint32_t index = 0;
    std::uint64_t offset = 0;
    std::uint32_t length = 0; ///< 1..k_max_bulk_read.

    bool operator==(const ClipboardFetch&) const = default;
};

enum class FetchStatus : std::uint8_t {
    Ok = 0,
    Gone = 1,      ///< The offer was replaced, or the source changed.
    Failed = 2,    ///< It could not be read.
    Cancelled = 3, ///< The sender of a drop cancelled it.
};

struct ClipboardData {
    std::uint32_t request = 0;
    FetchStatus status = FetchStatus::Failed;
    std::uint64_t total = 0;      ///< Size of the whole format or file.
    std::vector<std::byte> bytes; ///< At most k_max_bulk_read.

    bool operator==(const ClipboardData&) const = default;
};

/// Offer ids of drops have this bit, so they never name a clipboard offer.
inline constexpr std::uint32_t k_drop_offer_bit = 0x8000'0000U;

/// Files and folders dragged and dropped: the receiver saves them at once, fetching their
/// content as for any offer. `offer.formats` is 0 and `offer.id` has k_drop_offer_bit.
struct DropOffer {
    /// Where on the host's screen they were dropped, as in MouseMove; 0 towards the client.
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    ClipboardOffer offer;

    bool operator==(const DropOffer&) const = default;
};

enum class DropOutcome : std::uint8_t {
    Saved = 0,
    Cancelled = 1,
    Failed = 2,
};

/// The receiver of a drop has finished with it.
struct DropEnded {
    std::uint32_t offer = 0; ///< Has k_drop_offer_bit.
    DropOutcome outcome = DropOutcome::Failed;

    bool operator==(const DropEnded&) const = default;
};

using BulkMessage =
    std::variant<ClipboardOffer, ClipboardFetch, ClipboardData, DropOffer, DropEnded>;

/// The message must be valid (as decode_bulk_message would accept).
[[nodiscard]] std::vector<std::byte> encode_bulk_message(const BulkMessage& message);

/// Parses exactly one message; ErrorKind::Protocol on anything malformed or unsafe.
[[nodiscard]] Result<BulkMessage> decode_bulk_message(std::span<const std::byte> bytes);

} // namespace viewport::protocol

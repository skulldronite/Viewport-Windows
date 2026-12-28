// What passes between the "Send To PC" window and the host window, both ways. Each sending has
// a number the window chose (its ticket, never 0), by which its progress is told and it can be
// cancelled.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace viewport::host::drop {

/// Characters a request has before its paths.
inline constexpr std::size_t k_request_header = 3;

/// From the window: send these.
struct SendRequest {
    std::uint32_t ticket = 0;
    std::vector<std::filesystem::path> paths;
};

/// From the window: stop sending that.
struct CancelRequest {
    std::uint32_t ticket = 0;
};

/// From the window: tell what the send log holds there.
struct LogRequest {
    std::uint32_t sending = 0; ///< 0 with no node: the top of the log.
    std::uint32_t node = 0;
};

struct Request {
    std::optional<SendRequest> send;
    std::optional<CancelRequest> cancel;
    std::optional<LogRequest> log;
};

/// Empty if the paths do not fit in one message (dropped_paths.hpp).
[[nodiscard]] std::wstring
write_send(std::uint32_t ticket, std::span<const std::filesystem::path> paths);
[[nodiscard]] std::wstring write_cancel(std::uint32_t ticket);
[[nodiscard]] std::wstring write_log_request(std::uint32_t sending, std::uint32_t node);
/// No member is set if the message is not well formed.
[[nodiscard]] Request read_request(std::wstring_view message);

enum class TileState : std::uint8_t {
    Sending,
    Saved,
    Cancelled,
    Failed,
};

/// To the window: how a sending fares.
struct TileStatus {
    std::uint32_t ticket = 0;
    TileState state = TileState::Sending;
    std::uint64_t done = 0;
    std::uint64_t total = 0;

    bool operator==(const TileStatus&) const = default;
};

} // namespace viewport::host::drop

#include "host/drop/tile_messages.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "host/drop/dropped_paths.hpp"

namespace viewport::host::drop {

namespace {

// A message is its kind, a number in two characters (a ticket, or a sending of the log), and
// then for a sending the paths, for a request of the log the node in two characters.
constexpr wchar_t k_send = L'S';
constexpr wchar_t k_cancel = L'C';
constexpr wchar_t k_log = L'G';
constexpr std::size_t k_log_length = k_request_header + 2;
constexpr unsigned k_half = 16;
constexpr std::uint32_t k_low_half = 0xFFFF;

[[nodiscard]] std::wstring header(wchar_t kind, std::uint32_t ticket) {
    return {
        kind,
        static_cast<wchar_t>(ticket & k_low_half),
        static_cast<wchar_t>(ticket >> k_half),
    };
}

} // namespace

std::wstring write_send(std::uint32_t ticket, std::span<const std::filesystem::path> paths) {
    const std::wstring listed = write_dropped(paths);
    return listed.empty() ? std::wstring{} : header(k_send, ticket) + listed;
}

std::wstring write_cancel(std::uint32_t ticket) {
    return header(k_cancel, ticket);
}

std::wstring write_log_request(std::uint32_t sending, std::uint32_t node) {
    std::wstring message = header(k_log, sending);
    message += static_cast<wchar_t>(node & k_low_half);
    message += static_cast<wchar_t>(node >> k_half);
    return message;
}

Request read_request(std::wstring_view message) {
    Request request;
    if (message.size() < k_request_header) {
        return request;
    }
    const auto number_at = [message](std::size_t at) {
        return static_cast<std::uint32_t>(message.at(at))
               | (static_cast<std::uint32_t>(message.at(at + 1)) << k_half);
    };
    const std::uint32_t ticket = number_at(1);
    if (message.front() == k_log && message.size() == k_log_length) {
        request.log = LogRequest{.sending = ticket, .node = number_at(k_request_header)};
        return request;
    }
    if (ticket == 0) {
        return request;
    }
    if (message.front() == k_cancel && message.size() == k_request_header) {
        request.cancel = CancelRequest{.ticket = ticket};
    } else if (message.front() == k_send) {
        if (auto paths = read_dropped(message.substr(k_request_header)); !paths.empty()) {
            request.send = SendRequest{.ticket = ticket, .paths = std::move(paths)};
        }
    }
    return request;
}

} // namespace viewport::host::drop

#include "host/drop/tile_messages.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "host/drop/dropped_paths.hpp"

namespace viewport::host::drop {

namespace {

// A message is its kind, the ticket in two characters, and for a sending the paths.
constexpr wchar_t k_send = L'S';
constexpr wchar_t k_cancel = L'C';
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

Request read_request(std::wstring_view message) {
    Request request;
    if (message.size() < k_request_header) {
        return request;
    }
    const std::uint32_t ticket = static_cast<std::uint32_t>(message.at(1))
                                 | (static_cast<std::uint32_t>(message.at(2)) << k_half);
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

#include "host/drop/send_log.hpp"

#include <windows.h>

#include <shlwapi.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/text.hpp"

namespace viewport::host::drop {

void SendLog::begin(
    std::uint32_t ticket, std::span<const std::filesystem::path> paths, std::uint64_t time
) {
    Sending sending{.ticket = ticket, .time = time, .nodes = {}};
    for (const std::filesystem::path& path : paths) {
        const std::filesystem::path name = path.filename();
        sending.nodes.push_back({.name = name.empty() ? path.native() : name.native()});
    }
    const std::scoped_lock lock{m_mutex};
    m_sendings.push_back(std::move(sending));
}

void SendLog::listed(std::uint32_t ticket, std::span<const protocol::OfferedFile> files) {
    std::vector<Node> nodes;
    nodes.reserve(files.size());
    std::unordered_map<std::string_view, std::uint32_t> folders;
    for (const protocol::OfferedFile& file : files) {
        const std::string_view path = file.path;
        const std::size_t cut = path.rfind('\\');
        Node node{.size = file.size, .folder = file.directory};
        node.name = to_wide(path.substr(cut == std::string_view::npos ? 0 : cut + 1))
                        .value_or(std::wstring{});
        if (cut != std::string_view::npos) {
            const auto parent = folders.find(path.substr(0, cut));
            if (parent != folders.end()) {
                node.parent = parent->second;
            }
        }
        if (file.directory) {
            folders.emplace(path, static_cast<std::uint32_t>(nodes.size()));
        }
        nodes.push_back(std::move(node));
    }
    // A folder is listed before what is in it, so going backwards adds up its whole content.
    for (const Node& node : nodes | std::views::reverse) {
        if (node.parent != k_no_node) {
            Node& parent = nodes.at(node.parent);
            parent.size += node.size;
            parent.files += node.folder ? node.files : 1U;
        }
    }
    const std::scoped_lock lock{m_mutex};
    if (Sending* const sending = latest(ticket)) {
        sending->nodes = std::move(nodes);
        sending->sized = true;
    }
}

void SendLog::set_state(std::uint32_t ticket, TileState state) {
    const std::scoped_lock lock{m_mutex};
    if (Sending* const sending = latest(ticket);
        sending != nullptr && sending->state == TileState::Sending) {
        sending->state = state;
    }
}

SendLog::Sending* SendLog::latest(std::uint32_t ticket) noexcept {
    auto backwards = m_sendings | std::views::reverse;
    const auto found = std::ranges::find(backwards, ticket, &Sending::ticket);
    return found == backwards.end() ? nullptr : &*found;
}

LogRow SendLog::row(const Sending& sending, std::uint32_t number, std::uint32_t node) {
    const Node& from = sending.nodes.at(node);
    return {
        .key = {.sending = number, .node = node},
        .folder = from.folder,
        .sized = sending.sized,
        .size = from.size,
        .files = from.files,
        .time = sending.time,
        .state = sending.state,
        .name = from.name,
    };
}

std::vector<LogRow> SendLog::top() const {
    const std::scoped_lock lock{m_mutex};
    std::vector<LogRow> rows;
    for (std::size_t number = m_sendings.size(); number > 0; --number) {
        const Sending& sending = m_sendings.at(number - 1);
        for (std::uint32_t node = 0; node < sending.nodes.size(); ++node) {
            if (sending.nodes.at(node).parent == k_no_node) {
                rows.push_back(row(sending, static_cast<std::uint32_t>(number), node));
            }
        }
    }
    return rows;
}

std::vector<LogRow> SendLog::children(LogKey folder) const {
    const std::scoped_lock lock{m_mutex};
    std::vector<LogRow> rows;
    if (folder.sending == 0 || folder.sending > m_sendings.size() || folder.node == k_no_node) {
        return rows;
    }
    const Sending& sending = m_sendings.at(folder.sending - 1);
    for (std::uint32_t node = 0; node < sending.nodes.size(); ++node) {
        if (sending.nodes.at(node).parent == folder.node) {
            rows.push_back(row(sending, folder.sending, node));
        }
    }
    // As Explorer lists them: folders first, then by name, numbers by their value.
    std::ranges::sort(rows, [](const LogRow& left, const LogRow& right) {
        if (left.folder != right.folder) {
            return left.folder;
        }
        return StrCmpLogicalW(left.name.c_str(), right.name.c_str()) < 0;
    });
    return rows;
}

} // namespace viewport::host::drop

#include "client/saved_pcs.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "protocol/control_messages.hpp"

namespace viewport::client {

namespace {

constexpr unsigned char k_first_printable = 0x20;
constexpr unsigned char k_delete = 0x7F;

[[nodiscard]] std::string clean_name(std::string name) {
    std::erase_if(name, [](char character) {
        const auto value = static_cast<unsigned char>(character);
        return value < k_first_printable || value == k_delete;
    });
    if (name.size() > protocol::k_max_computer_name_bytes) {
        name.resize(protocol::k_max_computer_name_bytes);
    }
    return name;
}

} // namespace

void remember_pc(std::vector<SavedPc>& pcs, SavedPc pc) {
    pc.name = clean_name(std::move(pc.name));
    std::erase_if(pcs, [&pc](const SavedPc& other) {
        return other.address == pc.address || (!pc.name.empty() && other.name == pc.name);
    });
    pcs.insert(pcs.begin(), std::move(pc));
    if (pcs.size() > k_max_saved_pcs) {
        pcs.resize(k_max_saved_pcs);
    }
}

bool forget_pc(std::vector<SavedPc>& pcs, std::string_view address) {
    return std::erase_if(pcs, [address](const SavedPc& pc) { return pc.address == address; }) > 0;
}

std::string pc_label(const SavedPc& pc) {
    return pc.name.empty() ? pc.address : std::format("{}  ({})", pc.name, pc.address);
}

std::string_view address_in(std::string_view text) noexcept {
    constexpr std::string_view k_blank = " \t";
    const auto first = text.find_first_not_of(k_blank);
    if (first == std::string_view::npos) {
        return {};
    }
    text = text.substr(first, text.find_last_not_of(k_blank) - first + 1);
    const auto open = text.rfind('(');
    if (text.ends_with(')') && open != std::string_view::npos) {
        return text.substr(open + 1, text.size() - open - 2);
    }
    return text;
}

} // namespace viewport::client

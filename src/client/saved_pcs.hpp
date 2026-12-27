// The PCs the client has connected to before: name and address, most recently used first.
// Never the PIN.

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace viewport::client {

inline constexpr std::size_t k_max_saved_pcs = 10;

struct SavedPc {
    std::string address; ///< Dotted IPv4.
    std::string name;    ///< As the PC reported it; may be empty.

    bool operator==(const SavedPc&) const = default;
};

/// Puts `pc` first. It replaces the entry with the same address, and one with the same name (a
/// PC whose address changed). The name comes from the network, so control characters are
/// dropped from it and its length is limited. The oldest entry falls off a full list.
void remember_pc(std::vector<SavedPc>& pcs, SavedPc pc);

/// Removes the entry with this address; false if there is none.
bool forget_pc(std::vector<SavedPc>& pcs, std::string_view address);

/// How an entry is listed: "name  (address)", or the address alone.
[[nodiscard]] std::string pc_label(const SavedPc& pc);

/// The address in what the address field holds: a listed entry's, or the text as typed.
[[nodiscard]] std::string_view address_in(std::string_view text) noexcept;

} // namespace viewport::client

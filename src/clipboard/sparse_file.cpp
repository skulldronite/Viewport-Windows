#include "clipboard/sparse_file.hpp"

#include <windows.h>

#include <winioctl.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>

namespace viewport::clipboard {

void RangeSet::add(std::uint64_t begin, std::uint64_t end) {
    if (begin >= end) {
        return;
    }
    auto next = m_ranges.upper_bound(begin);
    if (next != m_ranges.begin() && std::prev(next)->second >= begin) {
        --next;
        begin = next->first;
    }
    while (next != m_ranges.end() && next->first <= end) {
        end = std::max(end, next->second);
        next = m_ranges.erase(next);
    }
    m_ranges.emplace(begin, end);
}

bool RangeSet::contains(std::uint64_t at) const noexcept {
    const auto next = m_ranges.upper_bound(at);
    return next != m_ranges.begin() && std::prev(next)->second > at;
}

std::uint64_t RangeSet::next_after(std::uint64_t at) const noexcept {
    const auto next = m_ranges.upper_bound(at);
    return next == m_ranges.end() ? std::numeric_limits<std::uint64_t>::max() : next->first;
}

std::uint64_t RangeSet::start_with(std::uint64_t begin) const noexcept {
    const auto next = m_ranges.upper_bound(begin);
    return next != m_ranges.begin() && std::prev(next)->second >= begin ? std::prev(next)->first
                                                                        : begin;
}

bool make_sparse(HANDLE file) noexcept {
    DWORD returned = 0;
    return DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr)
           != FALSE;
}

bool free_range(HANDLE file, std::uint64_t begin, std::uint64_t end) noexcept {
    FILE_ZERO_DATA_INFORMATION range{};
    range.FileOffset.QuadPart = static_cast<LONGLONG>(begin);
    range.BeyondFinalZero.QuadPart = static_cast<LONGLONG>(end);
    DWORD returned = 0;
    return DeviceIoControl(
               file, FSCTL_SET_ZERO_DATA, &range, sizeof(range), nullptr, 0, &returned, nullptr
           )
           != FALSE;
}

} // namespace viewport::clipboard

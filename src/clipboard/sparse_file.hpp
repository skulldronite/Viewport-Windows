// Giving the disk space of parts of a file back while the rest is still in use.

#pragma once

#include <windows.h>

#include <cstdint>
#include <map>

namespace viewport::clipboard {

/// Byte ranges [begin, end); ones that touch or overlap are one. Not thread-safe.
class RangeSet {
public:
    void add(std::uint64_t begin, std::uint64_t end);
    [[nodiscard]] bool contains(std::uint64_t at) const noexcept;
    /// Where the first range after `at` begins; the largest value if there is none.
    [[nodiscard]] std::uint64_t next_after(std::uint64_t at) const noexcept;
    /// Where the range would begin that holds `begin` once a range starting there is added.
    [[nodiscard]] std::uint64_t start_with(std::uint64_t begin) const noexcept;

private:
    std::map<std::uint64_t, std::uint64_t> m_ranges; ///< Begin -> end.
};

/// Lets parts of the file be given back later. false if its file system cannot.
[[nodiscard]] bool make_sparse(HANDLE file) noexcept;

/// Frees the disk space of [begin, end) of a sparse file; it then reads as zeros. Only whole
/// 64 KiB units are given back, so pass what was released before as well.
[[nodiscard]] bool free_range(HANDLE file, std::uint64_t begin, std::uint64_t end) noexcept;

} // namespace viewport::clipboard

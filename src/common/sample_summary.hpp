// Count, minimum, average and maximum of a series of measurements (e.g. frame times), for the
// periodic statistics both programs log. Not thread-safe: guard it like any other value.

#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace viewport {

class SampleSummary {
public:
    void add(std::uint64_t value) noexcept {
        ++m_count;
        m_total += value;
        m_min = std::min(m_min, value);
        m_max = std::max(m_max, value);
    }

    [[nodiscard]] std::uint64_t count() const noexcept { return m_count; }
    [[nodiscard]] bool empty() const noexcept { return m_count == 0; }

    /// All three are 0 while empty.
    [[nodiscard]] std::uint64_t min() const noexcept { return empty() ? 0 : m_min; }
    [[nodiscard]] std::uint64_t max() const noexcept { return m_max; }
    [[nodiscard]] std::uint64_t average() const noexcept { return empty() ? 0 : m_total / m_count; }

private:
    std::uint64_t m_count = 0;
    std::uint64_t m_total = 0;
    std::uint64_t m_min = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t m_max = 0;
};

} // namespace viewport

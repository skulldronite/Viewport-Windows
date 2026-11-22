#include "crypto/replay_window.hpp"

#include <cstddef>
#include <cstdint>

namespace viewport::crypto {

bool ReplayWindow::is_acceptable(std::uint64_t counter) const {
    if (m_empty || counter > m_highest) {
        return true;
    }
    const std::uint64_t age = m_highest - counter;
    return age < k_size && !m_seen.test(static_cast<std::size_t>(age));
}

bool ReplayWindow::accept(std::uint64_t counter) {
    if (!is_acceptable(counter)) {
        return false;
    }

    if (m_empty || counter > m_highest) {
        const std::uint64_t advance = m_empty ? k_size : counter - m_highest;
        if (advance >= k_size) {
            m_seen.reset();
        } else {
            m_seen <<= static_cast<std::size_t>(advance);
        }
        m_seen.set(0);
        m_highest = counter;
        m_empty = false;
        return true;
    }

    m_seen.set(static_cast<std::size_t>(m_highest - counter));
    return true;
}

} // namespace viewport::crypto

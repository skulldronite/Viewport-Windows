#include "client/reconnector.hpp"

#include <algorithm>

#include "common/error.hpp"

namespace viewport::client {

bool Reconnector::on_failure(
    const Error& error, Clock::time_point started, Clock::time_point now
) noexcept {
    if (!worth_retrying(error)) {
        return false;
    }
    const bool early = started - m_lost_at < k_fast_period;
    const Clock::duration interval =
        early ? Clock::duration{k_fast_interval} : Clock::duration{k_slow_interval};
    m_next = std::max(started + interval, now);
    return m_next < m_deadline;
}

bool Reconnector::worth_retrying(const Error& error) noexcept {
    switch (error.kind()) {
        case ErrorKind::Refused:
        case ErrorKind::Authentication:
        case ErrorKind::Unsupported:
            return false;
        default:
            return true;
    }
}

} // namespace viewport::client

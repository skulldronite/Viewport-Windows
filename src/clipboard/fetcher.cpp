#include "clipboard/fetcher.hpp"

#include <mutex>
#include <optional>
#include <utility>

#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

std::optional<protocol::ClipboardData> Fetcher::fetch(protocol::ClipboardFetch what) {
    {
        const std::scoped_lock lock{m_mutex};
        if (m_closed) {
            return std::nullopt;
        }
        what.request = ++m_last_request;
        m_waiting.emplace(what.request, std::nullopt);
    }
    const bool sent = m_send(what);
    std::unique_lock lock{m_mutex};
    if (sent) {
        m_answered.wait_for(lock, k_fetch_timeout, [this, &what] {
            return m_closed || m_waiting.at(what.request).has_value();
        });
    }
    auto answer = std::move(m_waiting.at(what.request));
    m_waiting.erase(what.request);
    if (!answer || answer->status != protocol::FetchStatus::Ok
        || answer->bytes.size() > what.length) {
        return std::nullopt;
    }
    return answer;
}

void Fetcher::deliver(protocol::ClipboardData data) {
    {
        const std::scoped_lock lock{m_mutex};
        const auto waiting = m_waiting.find(data.request);
        if (waiting == m_waiting.end()) {
            return;
        }
        waiting->second = std::move(data);
    }
    m_answered.notify_all();
}

void Fetcher::close() noexcept {
    {
        const std::scoped_lock lock{m_mutex};
        m_closed = true;
    }
    m_answered.notify_all();
}

} // namespace viewport::clipboard

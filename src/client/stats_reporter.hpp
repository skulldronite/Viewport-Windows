// Every k_stats_interval while the stream plays: takes the period's StreamStatistics, adds the
// session's round-trip time, writes it to client.log and sends it to the host (which logs it
// too, so a session on another laptop can be judged from the host PC alone). The Diagnostics
// line and the Wi-Fi link's state follow as ClientLog messages. While the reporter runs (the
// session's stream), the Wi-Fi link is tuned for streaming (see WifiLink).
//
// Runs on its own thread, off the latency path: a slow control channel never delays video.

#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>

#include "client/video/diagnostics.hpp"
#include "client/video/stream_statistics.hpp"
#include "client/wifi_link.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

class StatsReporter {
public:
    /// `statistics`, `diagnostics` and `session` must outlive the reporter.
    [[nodiscard]] static std::unique_ptr<StatsReporter> start(
        StreamStatistics& statistics,
        Diagnostics& diagnostics,
        const session::ClientSession& session
    );

    StatsReporter(const StatsReporter&) = delete;
    StatsReporter& operator=(const StatsReporter&) = delete;
    StatsReporter(StatsReporter&&) = delete;
    StatsReporter& operator=(StatsReporter&&) = delete;
    ~StatsReporter();

private:
    StatsReporter(
        StreamStatistics& statistics,
        Diagnostics& diagnostics,
        const session::ClientSession& session
    ) noexcept
        : m_statistics{&statistics}, m_diagnostics{&diagnostics}, m_session{&session} {}

    void run(const std::stop_token& stop);
    void report();
    /// Writes `line` to client.log and sends it to the host's log.
    void report_line(std::string_view label, const std::string& line) const;

    StreamStatistics* m_statistics;
    Diagnostics* m_diagnostics;
    /// Opened (and tuned) on the reporter thread; may stay empty. Destroyed with the reporter,
    /// which restores the Wi-Fi settings when the stream ends.
    std::unique_ptr<WifiLink> m_wifi;
    const session::ClientSession* m_session;
    std::mutex m_mutex; ///< Only for waiting on m_wake.
    std::condition_variable_any m_wake;
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::client

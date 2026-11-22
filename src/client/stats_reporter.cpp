#include "client/stats_reporter.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>

#include "client/video/diagnostics.hpp"
#include "client/video/stream_statistics.hpp"
#include "client/wifi_link.hpp"
#include "common/clock.hpp"
#include "common/log.hpp"
#include "protocol/stream_stats.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

std::unique_ptr<StatsReporter> StatsReporter::start(
    StreamStatistics& statistics, Diagnostics& diagnostics, const session::ClientSession& session
) {
    // Private constructor, so std::make_unique cannot be used.
    std::unique_ptr<StatsReporter> reporter{new StatsReporter{statistics, diagnostics, session}};
    reporter->m_thread =
        std::jthread{[raw = reporter.get()](const std::stop_token& stop) { raw->run(stop); }};
    return reporter;
}

StatsReporter::~StatsReporter() {
    m_thread.request_stop();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void StatsReporter::run(const std::stop_token& stop) {
    m_wifi = WifiLink::open();
    if (m_wifi) {
        report_line("wifi tuning", m_wifi->tune_for_streaming());
        report_line("wifi", m_wifi->describe());
    }
    for (;;) {
        {
            std::unique_lock lock{m_mutex};
            // Wakes early only to stop; a stopped session's last partial period is not reported.
            m_wake.wait_for(lock, stop, protocol::k_stats_interval, [] { return false; });
        }
        if (stop.stop_requested()) {
            return;
        }
        report();
    }
}

void StatsReporter::report() {
    auto stats = m_statistics->take(monotonic_microseconds());
    const auto round_trip = m_session->round_trip_time().count();
    stats.round_trip_us = static_cast<std::uint32_t>(
        std::clamp<std::int64_t>(round_trip, 0, std::numeric_limits<std::uint32_t>::max())
    );
    log::info("stream stats: {}", protocol::describe(stats));
    if (auto sent = m_session->send(stats); !sent) {
        log::debug("stream stats not sent: {}", sent.error().describe());
    }
    report_line("diagnostics", m_diagnostics->take_line());
    if (m_wifi) {
        report_line("wifi", m_wifi->describe());
    }
}

void StatsReporter::report_line(std::string_view label, const std::string& line) const {
    log::info("{}: {}", label, line);
    if (auto sent = m_session->send(protocol::make_client_log(std::format("{}: {}", label, line)));
        !sent) {
        log::debug("{} not sent: {}", label, sent.error().describe());
    }
}

} // namespace viewport::client

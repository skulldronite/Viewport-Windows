// Every k_stats_interval while the stream plays: takes the period's StreamStatistics, adds the
// session's round-trip time, writes it to client.log and sends it to the host (which logs it
// too, so a session on another laptop can be judged from the host PC alone).
//
// Runs on its own thread, off the latency path: a slow control channel never delays video.

#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>

#include "client/video/stream_statistics.hpp"
#include "session/client_session.hpp"

namespace viewport::client {

class StatsReporter {
public:
    /// `statistics` and `session` must outlive the reporter.
    [[nodiscard]] static std::unique_ptr<StatsReporter>
    start(StreamStatistics& statistics, const session::ClientSession& session);

    StatsReporter(const StatsReporter&) = delete;
    StatsReporter& operator=(const StatsReporter&) = delete;
    StatsReporter(StatsReporter&&) = delete;
    StatsReporter& operator=(StatsReporter&&) = delete;
    ~StatsReporter();

private:
    StatsReporter(StreamStatistics& statistics, const session::ClientSession& session) noexcept
        : m_statistics{&statistics}, m_session{&session} {}

    void run(const std::stop_token& stop);
    void report();

    StreamStatistics* m_statistics;
    const session::ClientSession* m_session;
    std::mutex m_mutex; ///< Only for waiting on m_wake.
    std::condition_variable_any m_wake;
    std::jthread m_thread; ///< Last member: joined before the others are destroyed.
};

} // namespace viewport::client

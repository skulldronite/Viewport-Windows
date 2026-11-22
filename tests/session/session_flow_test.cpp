// End-to-end tests: a real HostServer and real ClientSessions talking over loopback.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "crypto/pin.hpp"
#include "net/endpoint.hpp"
#include "net/winsock.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"
#include "session/host_server.hpp"

namespace viewport::session {
namespace {

using namespace std::chrono_literals;

/// Thread-safe log of events raised by the server and client callbacks.
class Recorder {
public:
    void record(std::string event) {
        {
            const std::scoped_lock lock{m_mutex};
            m_events.push_back(std::move(event));
        }
        m_changed.notify_all();
    }

    [[nodiscard]] bool wait_for(std::string_view prefix, std::chrono::milliseconds timeout = 5s) {
        std::unique_lock lock{m_mutex};
        return m_changed.wait_for(lock, timeout, [&] { return count_locked(prefix) > 0; });
    }

    [[nodiscard]] std::size_t count(std::string_view prefix) {
        const std::scoped_lock lock{m_mutex};
        return count_locked(prefix);
    }

private:
    [[nodiscard]] std::size_t count_locked(std::string_view prefix) const {
        return static_cast<std::size_t>(std::ranges::count_if(
            m_events, [prefix](const std::string& event) { return event.starts_with(prefix); }
        ));
    }

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::vector<std::string> m_events;
};

[[nodiscard]] crypto::Pin wrong_version_of(const crypto::Pin& pin) {
    std::string digits{pin.digits()};
    digits.front() = digits.front() == '9' ? '0' : static_cast<char>(digits.front() + 1);
    return crypto::Pin::parse(digits).value();
}

[[nodiscard]] protocol::StreamRequest stream_request() {
    return protocol::StreamRequest{
        .preference = protocol::CodecPreference::Automatic,
        .decodes_h264 = true,
        .decodes_hevc = true,
        .width = 1920,
        .height = 1080,
        .frame_rate = 60,
        .bitrate_kbps = 30'000,
    };
}

class SessionFlowTest : public ::testing::Test {
protected:
    void SetUp() override { m_winsock.emplace(net::WinsockSession::start().value()); }

    void start_server(HostServerOptions options = {}) {
        options.scope = net::BindScope::LoopbackOnly;
        options.port = 0;
        HostServerEvents events{
            .pin_changed = [this](const crypto::Pin&) { m_host_events.record("pin"); },
            .client_connected = [this](
                                    const net::Endpoint&, SessionDatagramKeys
                                ) { m_host_events.record("connected"); },
            .client_disconnected = [this](
                                       const std::string& reason
                                   ) { m_host_events.record("disconnected:" + reason); },
            .wrong_pin = [this](const net::Endpoint&) { m_host_events.record("wrong-pin"); },
            .configure_stream =
                [](const protocol::StreamRequest& request) {
                    return protocol::StreamStarted{
                        .codec = protocol::Codec::Hevc,
                        .width = request.width,
                        .height = request.height,
                        .frame_rate = request.frame_rate,
                        .bitrate_kbps = request.bitrate_kbps,
                    };
                },
        };
        m_server = HostServer::start(options, std::move(events)).value();
    }

    [[nodiscard]] Result<std::unique_ptr<ClientSession>> connect(const crypto::Pin& pin) {
        const net::Endpoint host{.address = net::Ipv4Address::loopback(), .port = m_server->port()};
        ClientSessionEvents events{
            .stream_started =
                [this](const protocol::StreamStarted& started) {
                    m_client_events.record("stream:" + std::to_string(started.width));
                },
            .disconnected = [this](
                                const std::string& reason
                            ) { m_client_events.record("disconnected:" + reason); },
        };
        return ClientSession::connect(host, pin, stream_request(), std::move(events), 2s);
    }

    std::optional<net::WinsockSession> m_winsock;
    Recorder m_host_events;
    Recorder m_client_events;
    std::unique_ptr<HostServer> m_server;
};

TEST_F(SessionFlowTest, ConnectsAndReceivesTheConfiguredStream) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    EXPECT_TRUE(m_host_events.wait_for("connected"));
    EXPECT_TRUE(m_client_events.wait_for("stream:1920"));
}

TEST_F(SessionFlowTest, PinChangesAfterASuccessfulConnection) {
    start_server();
    const std::string before{m_server->pin().digits()};
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value());
    ASSERT_TRUE(m_host_events.wait_for("pin"));
    EXPECT_NE(std::string{m_server->pin().digits()}, before);
}

TEST_F(SessionFlowTest, WrongPinIsRefusedAndReported) {
    start_server();
    const auto client = connect(wrong_version_of(m_server->pin()));
    ASSERT_FALSE(client.has_value());
    EXPECT_EQ(client.error().kind(), ErrorKind::Authentication);
    EXPECT_TRUE(m_host_events.wait_for("wrong-pin"));
}

TEST_F(SessionFlowTest, RepeatedWrongPinsLockTheHostOutForAWhile) {
    start_server(HostServerOptions{.max_failed_attempts = 2, .first_lockout = 600ms});
    for (int attempt = 0; attempt < 2; ++attempt) {
        EXPECT_FALSE(connect(wrong_version_of(m_server->pin())).has_value());
    }
    ASSERT_TRUE(m_host_events.wait_for("pin")); // the host now shows a new PIN

    const auto locked = connect(m_server->pin()); // even the right PIN waits out the lockout
    ASSERT_FALSE(locked.has_value());
    EXPECT_NE(locked.error().message().find("Too many"), std::string::npos)
        << locked.error().message();

    std::this_thread::sleep_for(800ms);
    const auto after = connect(m_server->pin());
    EXPECT_TRUE(after.has_value()) << after.error().describe();
}

TEST_F(SessionFlowTest, SecondClientIsToldTheHostIsBusy) {
    start_server();
    const auto first = connect(m_server->pin());
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    const auto second = connect(m_server->pin());
    ASSERT_FALSE(second.has_value());
    EXPECT_EQ(second.error().kind(), ErrorKind::Closed);
    EXPECT_NE(second.error().message().find("already in use"), std::string::npos);
}

TEST_F(SessionFlowTest, HostDisconnectEndsTheSession) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value());
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    m_server->disconnect_client();
    EXPECT_TRUE(m_client_events.wait_for("disconnected:The host ended the session."));
    EXPECT_TRUE(m_host_events.wait_for("disconnected:"));
}

TEST_F(SessionFlowTest, ClientLeavingIsNoticedByTheHost) {
    start_server();
    auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value());
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    client->reset();
    EXPECT_TRUE(m_host_events.wait_for("disconnected:The client disconnected."));
}

TEST_F(SessionFlowTest, ClosingTheHostDisconnectsTheClient) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value());
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    m_server.reset();
    EXPECT_TRUE(m_client_events.wait_for("disconnected:The host was closed."));
}

TEST_F(SessionFlowTest, RoundTripTimeIsMeasured) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value());
    for (int wait = 0; wait < 30 && (*client)->round_trip_time().count() == 0; ++wait) {
        std::this_thread::sleep_for(100ms);
    }
    EXPECT_GT((*client)->round_trip_time().count(), 0);
}

} // namespace
} // namespace viewport::session

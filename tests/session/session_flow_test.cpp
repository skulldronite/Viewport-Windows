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

#include "crypto/credential.hpp"
#include "crypto/handshake_messages.hpp"
#include "crypto/pin.hpp"
#include "crypto/secure_channel.hpp"
#include "net/endpoint.hpp"
#include "net/tcp.hpp"
#include "net/winsock.hpp"
#include "protocol/bulk_messages.hpp"
#include "protocol/constants.hpp"
#include "protocol/control_messages.hpp"
#include "session/client_session.hpp"
#include "session/handshake_io.hpp"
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
        .audio = true,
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
            .client_lost = [this](const net::Endpoint&) { m_host_events.record("lost"); },
            .wrong_pin = [this](const net::Endpoint&) { m_host_events.record("wrong-pin"); },
            .configure_stream =
                [](const protocol::StreamRequest& request) {
                    return protocol::StreamStarted{
                        .codec = protocol::Codec::Hevc,
                        .width = request.width,
                        .height = request.height,
                        .frame_rate = request.frame_rate,
                        .bitrate_kbps = request.bitrate_kbps,
                        .audio = request.audio,
                    };
                },
            .clipboard_received =
                [this](const protocol::ClipboardChunk& chunk) {
                    m_host_events.record("clipboard:" + std::to_string(chunk.transfer));
                },
            .lock_requested = [this] { m_host_events.record("lock"); },
            .bulk_connected =
                [this](std::unique_ptr<ControlChannel> channel) {
                    m_bulk = std::move(channel);
                    m_host_events.record("bulk");
                },
        };
        m_server = HostServer::start(options, std::move(events)).value();
    }

    [[nodiscard]] net::Endpoint host() const {
        return net::Endpoint{.address = net::Ipv4Address::loopback(), .port = m_server->port()};
    }

    [[nodiscard]] Result<std::unique_ptr<ClientSession>> connect(crypto::Credential credential) {
        return ClientSession::connect(
            host(), std::move(credential), stream_request(), client_events(), 2s
        );
    }

    [[nodiscard]] Result<std::unique_ptr<ClientSession>> connect(const crypto::Pin& pin) {
        return connect(crypto::Credential::from_pin(pin));
    }

    [[nodiscard]] Result<std::unique_ptr<ClientSession>> resume(const crypto::Key& key) {
        return connect(crypto::Credential::from_resume_key(key));
    }

    /// A bare client that completes the handshake and nothing more: dropping it loses the
    /// connection without a goodbye, as a laptop whose Wi-Fi fails would.
    [[nodiscard]] EstablishedSession connect_bare() {
        return connect_to_host(host(), crypto::Credential::from_pin(m_server->pin()), 2s).value();
    }

    [[nodiscard]] ClientSessionEvents client_events() {
        return ClientSessionEvents{
            .stream_started =
                [this](const protocol::StreamStarted& started) {
                    m_client_events.record("stream:" + std::to_string(started.width));
                    if (started.audio) {
                        m_client_events.record("audio");
                    }
                },
            .disconnected =
                [this](const std::string& reason, bool resumable) {
                    m_client_events.record((resumable ? "lost:" : "disconnected:") + reason);
                },
            .clipboard_received =
                [this](const protocol::ClipboardChunk& chunk) {
                    m_client_events.record("clipboard:" + std::to_string(chunk.transfer));
                },
        };
    }

    std::optional<net::WinsockSession> m_winsock;
    Recorder m_host_events;
    Recorder m_client_events;
    std::unique_ptr<ControlChannel> m_bulk; ///< The host's end, once it is connected.
    std::unique_ptr<HostServer> m_server;
};

TEST_F(SessionFlowTest, ConnectsAndReceivesTheConfiguredStream) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    EXPECT_TRUE(m_host_events.wait_for("connected"));
    EXPECT_TRUE(m_client_events.wait_for("stream:1920"));
    EXPECT_TRUE(m_client_events.wait_for("audio")); // the sound request made the round trip
}

TEST_F(SessionFlowTest, ClipboardPiecesTravelBothWays) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    protocol::ClipboardChunk chunk{
        .transfer = 7,
        .size = 1,
        .packed_size = 1,
        .data = {std::byte{1}},
    };
    ASSERT_TRUE((*client)->send(chunk).has_value());
    EXPECT_TRUE(m_host_events.wait_for("clipboard:7"));
    chunk.transfer = 8;
    ASSERT_TRUE(m_server->send_to_client(chunk).has_value());
    EXPECT_TRUE(m_client_events.wait_for("clipboard:8"));
}

TEST_F(SessionFlowTest, TheLockRequestReachesTheHost) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    ASSERT_TRUE((*client)->send(protocol::LockWorkstation{}).has_value());
    EXPECT_TRUE(m_host_events.wait_for("lock"));
}

TEST_F(SessionFlowTest, TheSessionCanOpenASecondConnectionForBulkData) {
    start_server();
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    ASSERT_TRUE(m_host_events.wait_for("connected"));

    auto bulk = (*client)->open_bulk();

    ASSERT_TRUE(bulk.has_value()) << bulk.error().describe();
    ASSERT_TRUE(m_host_events.wait_for("bulk"));
    // Far more than a control message may be: a piece of a file and its header.
    const std::vector<std::byte> sent(protocol::k_max_bulk_read + 64U, std::byte{4});
    ASSERT_TRUE((*bulk)->send_bytes(sent).has_value());
    const auto received = m_bulk->receive_bytes(5s, protocol::k_max_bulk_message_size);
    ASSERT_TRUE(received.has_value() && received->has_value());
    EXPECT_EQ(**received, sent);
    EXPECT_EQ(m_host_events.count("connected"), 1U); // the session itself was not replaced
}

TEST_F(SessionFlowTest, ABulkConnectionNeedsTheRunningSessionsKey) {
    start_server();
    const crypto::Key made_up;
    EXPECT_FALSE(
        connect_to_host(host(), crypto::Credential::from_bulk_key(made_up), 2s).has_value()
    ); // there is no session at all
    const auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    EXPECT_FALSE(
        connect_to_host(host(), crypto::Credential::from_bulk_key(made_up), 2s).has_value()
    ); // not this session's key

    m_server->disconnect_client();
    ASSERT_TRUE(m_host_events.wait_for("disconnected:"));

    EXPECT_FALSE((*client)->open_bulk().has_value());
    EXPECT_EQ(m_host_events.count("bulk"), 0U);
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

TEST_F(SessionFlowTest, LostSessionWaitsAndCanBeResumed) {
    start_server();
    auto bare = connect_bare();
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    const crypto::Key key = std::move(bare.resume_key);
    bare.control.reset(); // the connection breaks without a goodbye
    ASSERT_TRUE(m_host_events.wait_for("lost"));
    EXPECT_EQ(m_host_events.count("disconnected:"), 0U);

    const auto resumed = resume(key);
    ASSERT_TRUE(resumed.has_value()) << resumed.error().describe();
    EXPECT_TRUE(m_client_events.wait_for("stream:1920"));
    EXPECT_EQ(m_host_events.count("connected"), 2U);
}

TEST_F(SessionFlowTest, ResumeAfterTheGracePeriodIsRefused) {
    start_server(HostServerOptions{.resume_grace = 300ms});
    auto bare = connect_bare();
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    const crypto::Key key = std::move(bare.resume_key);
    bare.control.reset();
    ASSERT_TRUE(m_host_events.wait_for("lost"));
    ASSERT_TRUE(m_host_events.wait_for("disconnected:")); // gave up waiting

    const auto late = resume(key);
    ASSERT_FALSE(late.has_value());
    EXPECT_EQ(late.error().kind(), ErrorKind::Refused);
}

TEST_F(SessionFlowTest, PinConnectionReplacesAWaitingSession) {
    start_server();
    auto bare = connect_bare();
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    const crypto::Key old_key = std::move(bare.resume_key);
    bare.control.reset();
    ASSERT_TRUE(m_host_events.wait_for("lost"));

    const auto fresh = connect(m_server->pin());
    ASSERT_TRUE(fresh.has_value()) << fresh.error().describe();
    EXPECT_FALSE(resume(old_key).has_value()); // the waiting session is gone
}

TEST_F(SessionFlowTest, ResumeTakesOverASessionTheHostStillThinksIsAlive) {
    start_server();
    const auto bare = connect_bare(); // the laptop noticed a drop the host has not seen yet
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    const auto resumed = resume(bare.resume_key);
    ASSERT_TRUE(resumed.has_value()) << resumed.error().describe();
    EXPECT_TRUE(m_client_events.wait_for("stream:1920"));
    EXPECT_EQ(m_host_events.count("connected"), 2U);
    EXPECT_EQ(m_host_events.count("lost"), 0U);
    EXPECT_EQ(m_host_events.count("disconnected:"), 0U);
}

TEST_F(SessionFlowTest, SessionsEndedOnPurposeCannotBeResumed) {
    start_server();
    auto client = connect(m_server->pin());
    ASSERT_TRUE(client.has_value());
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    const crypto::Key key = (*client)->take_resume_key();
    client->reset(); // says goodbye
    ASSERT_TRUE(m_host_events.wait_for("disconnected:The client disconnected."));
    EXPECT_EQ(m_host_events.count("lost"), 0U);
    const auto again = resume(key);
    ASSERT_FALSE(again.has_value());
    EXPECT_EQ(again.error().kind(), ErrorKind::Refused);
}

TEST_F(SessionFlowTest, ClientReportsALostHostAsResumable) {
    auto listener = net::TcpListener::listen(net::BindScope::LoopbackOnly, 0).value();
    const net::Endpoint fake_host{.address = net::Ipv4Address::loopback(), .port = listener.port()};
    const std::jthread host_side{[&listener] {
        auto accepted = listener.accept(5s).value();
        const auto session = accept_client(std::move(accepted.value()), [](crypto::CredentialKind) {
            return CredentialChoice{
                crypto::Credential::from_pin(crypto::Pin::parse("123456").value())
            };
        });
        std::this_thread::sleep_for(200ms);
        // Returning drops the session: the connection breaks without a goodbye.
    }};
    const auto client = ClientSession::connect(
        fake_host,
        crypto::Credential::from_pin(crypto::Pin::parse("123456").value()),
        stream_request(),
        client_events(),
        2s
    );
    ASSERT_TRUE(client.has_value()) << client.error().describe();
    EXPECT_TRUE(m_client_events.wait_for("lost:"));
    EXPECT_EQ(m_client_events.count("disconnected:"), 0U);
}

TEST_F(SessionFlowTest, WrongResumeKeysDoNotLockOutThePin) {
    start_server(HostServerOptions{.max_failed_attempts = 2});
    auto bare = connect_bare();
    ASSERT_TRUE(m_host_events.wait_for("connected"));
    bare.control.reset();
    ASSERT_TRUE(m_host_events.wait_for("lost"));

    crypto::Key forged;
    forged.bytes().front() = std::byte{0x5A};
    for (int attempt = 0; attempt < 3; ++attempt) {
        const auto refused = resume(forged);
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error().kind(), ErrorKind::Authentication);
    }
    const auto by_pin = connect(m_server->pin());
    EXPECT_TRUE(by_pin.has_value()) << by_pin.error().describe();
}

} // namespace
} // namespace viewport::session

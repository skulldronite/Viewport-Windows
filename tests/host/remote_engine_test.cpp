// RemoteEngine and the agent's server talking over a real pipe, around a fake engine.

#include "host/ipc/remote_engine.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "host/agent/agent_main.hpp"
#include "host/agent/agent_server.hpp"
#include "host/broker/agent_link.hpp"
#include "host/engine/host_engine.hpp"
#include "host/ipc/peer.hpp"
#include "host/ipc/pipe.hpp"

namespace viewport::host {
namespace {

using namespace std::chrono_literals;

/// Something the test thread can wait for.
class Recorder {
public:
    void add(std::string entry) {
        const std::scoped_lock lock{m_mutex};
        m_entries.push_back(std::move(entry));
        m_changed.notify_all();
    }

    [[nodiscard]] bool wait_for(const std::string& entry, std::size_t times = 1) {
        std::unique_lock lock{m_mutex};
        return m_changed.wait_for(lock, 5s, [&] {
            return std::cmp_greater_equal(std::ranges::count(m_entries, entry), times);
        });
    }

    [[nodiscard]] std::vector<std::string> entries() {
        const std::scoped_lock lock{m_mutex};
        return m_entries;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::vector<std::string> m_entries;
};

class FakeEngine final : public HostEngine {
public:
    FakeEngine(Recorder& calls, bool video_works) : m_calls{calls}, m_video_works{video_works} {}

    void connect_outputs(EngineOutputs outputs) override { m_outputs = std::move(outputs); }

    Result<protocol::StreamStarted>
    start_video(const protocol::StreamRequest& request, SourceSize source) override {
        m_calls.add("start_video");
        if (!m_video_works) {
            return make_unexpected(ErrorKind::Unsupported, "no encoder here");
        }
        // Two frames, numbered from 0 as a real stream is, then a pointer change and sound.
        const std::array<std::byte, 3> data{std::byte{1}, std::byte{2}, std::byte{3}};
        m_outputs.frame({.frame_number = 0, .keyframe = true}, data);
        m_outputs.frame({.frame_number = 1}, data);
        m_outputs.pointer({.shape = std::nullopt, .visible = false});
        m_outputs.audio(data);
        return protocol::StreamStarted{
            .codec = protocol::Codec::Hevc,
            .width = source.width,
            .height = source.height,
            .frame_rate = request.frame_rate,
            .bitrate_kbps = 10'000,
            .audio = false,
            .video_problem = {},
        };
    }

    void stop_video() override { m_calls.add("stop_video"); }
    void request_keyframe() noexcept override {
        try {
            m_calls.add("keyframe");
        } catch (const std::exception& error) {
            std::fputs(error.what(), stderr);
        }
    }
    Status start_audio() override {
        m_calls.add("start_audio");
        return {};
    }
    void stop_audio() override { m_calls.add("stop_audio"); }
    void apply_input(std::span<const protocol::InputEvent> events) override {
        m_calls.add("input " + std::to_string(events.size()));
    }
    void release_input() override { m_calls.add("release"); }

private:
    Recorder& m_calls;
    bool m_video_works;
    EngineOutputs m_outputs;
};

/// An agent served on its own thread, attached to `engine`.
class Agent {
public:
    explicit Agent(ipc::RemoteEngine& remote, Recorder& calls, bool video_works = true)
        : m_engine{calls, video_works} {
        const auto name = ipc::random_pipe_name();
        auto server = ipc::PipeServer::create(*name, ipc::PipeAccess::CurrentUser);
        auto client = ipc::connect_pipe(*name);
        auto accepted = server->accept(5s);
        EXPECT_TRUE(client && accepted);
        m_connection = std::move(*client);
        m_thread = std::jthread{[this] {
            EXPECT_TRUE(agent::serve(*m_connection, m_engine).has_value());
        }};
        remote.attach(std::move(*accepted));
    }

    Agent(const Agent&) = delete;
    Agent& operator=(const Agent&) = delete;
    Agent(Agent&&) = delete;
    Agent& operator=(Agent&&) = delete;
    ~Agent() { kill(); }

    /// As if the agent process ended.
    void kill() {
        m_connection->close();
        if (m_thread.joinable()) {
            m_thread.join();
        }
    }

private:
    FakeEngine m_engine;
    std::unique_ptr<ipc::PipeConnection> m_connection;
    std::jthread m_thread;
};

[[nodiscard]] protocol::StreamRequest sample_request() {
    return {
        .decodes_hevc = true,
        .width = 1920,
        .height = 1080,
        .frame_rate = 60,
    };
}

constexpr SourceSize k_desktop{.width = 1600, .height = 900};

struct Outputs {
    Recorder seen;
    Recorder frame_numbers;

    [[nodiscard]] EngineOutputs sinks() {
        return EngineOutputs{
            .frame =
                [this](const auto& info, auto /*data*/) {
                    frame_numbers.add(std::to_string(info.frame_number));
                },
            .audio = [this](auto data) { seen.add("audio " + std::to_string(data.size())); },
            .pointer = [this](const auto& /*update*/) { seen.add("pointer"); },
        };
    }
};

TEST(RemoteEngineTest, VideoAndItsOutputsCrossThePipe) {
    Outputs outputs;
    Recorder calls;
    ipc::RemoteEngine remote;
    remote.connect_outputs(outputs.sinks());
    const Agent agent{remote, calls};

    const auto stream = remote.start_video(sample_request(), k_desktop);
    ASSERT_TRUE(stream.has_value()) << stream.error().describe();
    EXPECT_EQ(stream->width, k_desktop.width);
    EXPECT_EQ(stream->frame_rate, 60);
    // Everything sent before the reply has been delivered by now.
    EXPECT_EQ(outputs.frame_numbers.entries(), (std::vector<std::string>{"0", "1"}));
    EXPECT_EQ(outputs.seen.entries(), (std::vector<std::string>{"pointer", "audio 3"}));
}

TEST(RemoteEngineTest, TheAgentsFailureComesBack) {
    Recorder calls;
    ipc::RemoteEngine remote;
    const Agent agent{remote, calls, false};
    const auto stream = remote.start_video(sample_request(), k_desktop);
    ASSERT_FALSE(stream.has_value());
    EXPECT_EQ(stream.error().kind(), ErrorKind::Unsupported);
    EXPECT_EQ(stream.error().message(), "no encoder here");
}

TEST(RemoteEngineTest, CommandsArriveInOrder) {
    Recorder calls;
    ipc::RemoteEngine remote;
    const Agent agent{remote, calls};
    ASSERT_TRUE(remote.start_audio().has_value());
    const std::array<protocol::InputEvent, 2> events{
        protocol::MouseMove{.x = 1, .y = 1},
        protocol::MouseMove{.x = 2, .y = 2},
    };
    remote.apply_input(events);
    remote.release_input();
    remote.request_keyframe();
    remote.stop_audio();
    remote.stop_video();
    EXPECT_EQ(
        calls.entries(),
        (std::vector<std::string>{
            "start_audio", "input 2", "release", "keyframe", "stop_audio", "stop_video"
        })
    );
}

TEST(RemoteEngineTest, WithoutAnAgentStartingFailsAndStoppingReturns) {
    ipc::RemoteEngine remote;
    const auto stream = remote.start_video(sample_request(), k_desktop);
    ASSERT_FALSE(stream.has_value());
    EXPECT_EQ(stream.error().kind(), ErrorKind::Closed);
    EXPECT_FALSE(remote.start_audio().has_value());
    remote.stop_video();
    remote.stop_audio();
    remote.release_input();
}

TEST(RemoteEngineTest, ANewAgentIsGivenWhatWasRunningAndFrameNumbersGoOn) {
    Outputs outputs;
    Recorder calls;
    ipc::RemoteEngine remote;
    remote.connect_outputs(outputs.sinks());
    Agent first{remote, calls};
    ASSERT_TRUE(remote.start_video(sample_request(), k_desktop).has_value());
    ASSERT_TRUE(remote.start_audio().has_value());
    first.kill();

    const Agent second{remote, calls};
    EXPECT_TRUE(calls.wait_for("start_video", 2));
    EXPECT_TRUE(calls.wait_for("start_audio", 2));
    EXPECT_TRUE(outputs.frame_numbers.wait_for("3"));
}

TEST(RemoteEngineTest, TheAgentStopsEverythingWhenTheWindowLetsGo) {
    Recorder calls;
    ipc::RemoteEngine remote;
    const Agent agent{remote, calls};
    remote.detach();
    EXPECT_TRUE(calls.wait_for("stop_video"));
    EXPECT_TRUE(calls.wait_for("stop_audio"));
    EXPECT_TRUE(calls.wait_for("release"));
}

TEST(AgentLinkTest, TakesTheNextAgentAfterOneGoesAndGivesItWhatWasRunning) {
    ipc::RemoteEngine remote;
    const auto name = ipc::random_pipe_name();
    ASSERT_TRUE(name.has_value());
    const auto image = ipc::process_image(GetCurrentProcessId());
    ASSERT_TRUE(image.has_value());
    auto link = AgentLink::create(*name, ipc::PipeAccess::CurrentUser, remote);
    ASSERT_TRUE(link.has_value()) << link.error().describe();
    (*link)->accept_from(*image);

    for (int round = 0; round < 2; ++round) {
        Recorder calls;
        FakeEngine engine{calls, true};
        auto client = ipc::connect_pipe(*name);
        for (int tries = 0; !client && tries < 100; ++tries) {
            std::this_thread::sleep_for(50ms); // the next pipe is not there yet
            client = ipc::connect_pipe(*name);
        }
        ASSERT_TRUE(client.has_value()) << client.error().describe();
        const std::jthread agent_thread{[&] {
            EXPECT_TRUE(agent::serve(**client, engine).has_value());
        }};
        if (round == 0) {
            ASSERT_TRUE((*link)->wait_for_agent(5s));
            EXPECT_TRUE(remote.start_audio().has_value());
        }
        EXPECT_TRUE(calls.wait_for("start_audio")) << "round " << round;
        (*client)->close(); // the agent stops serving...
        EXPECT_TRUE(calls.wait_for("release"));
        client->reset(); // ...and, like a process that ended, lets go of the pipe
    }
}

TEST(AgentArgumentsTest, ReadsOnlyAWellFormedAgentCommandLine) {
    const std::array<const wchar_t*, 3> good{L"--agent", L"Viewport.Agent.1", L"1234"};
    const auto parsed = agent::parse_agent_arguments(good);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->pipe_name, L"Viewport.Agent.1");
    EXPECT_EQ(parsed->window_process, 1234U);

    for (const wchar_t* const process : {L"", L"0", L"-4", L"12x", L"99999999999"}) {
        const std::array<const wchar_t*, 3> bad{L"--agent", L"name", process};
        EXPECT_FALSE(agent::parse_agent_arguments(bad).has_value());
    }
    const std::array<const wchar_t*, 3> unnamed{L"--agent", L"", L"4"};
    EXPECT_FALSE(agent::parse_agent_arguments(unnamed).has_value());
    EXPECT_FALSE(agent::parse_agent_arguments({}).has_value());
}

} // namespace
} // namespace viewport::host

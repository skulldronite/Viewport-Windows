// The HostEngine whose work happens in an agent process at the other end of a pipe.
//
// The agent can be replaced while this object lives (the service restarts it when the user at
// the PC changes): attach() gives the new one whatever was running, and frames keep being
// numbered upwards, so the client sees one stream.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <variant>

#include "common/error.hpp"
#include "host/engine/host_engine.hpp"
#include "host/ipc/agent_messages.hpp"
#include "host/ipc/pipe.hpp"

namespace viewport::host::ipc {

/// Longest the agent may take to answer (starting a video encoder can take seconds).
inline constexpr std::chrono::milliseconds k_reply_timeout{10'000};

class RemoteEngine final : public HostEngine {
public:
    RemoteEngine() = default;
    RemoteEngine(const RemoteEngine&) = delete;
    RemoteEngine& operator=(const RemoteEngine&) = delete;
    RemoteEngine(RemoteEngine&&) = delete;
    RemoteEngine& operator=(RemoteEngine&&) = delete;
    ~RemoteEngine() override;

    /// Works with this agent from now on. Its peer must already have been verified.
    void attach(std::unique_ptr<PipeConnection> connection);
    /// Lets go of the agent, if any.
    void detach();
    /// Waits up to `timeout`; true if there is no working agent (any more).
    [[nodiscard]] bool wait_until_lost(std::chrono::milliseconds timeout);

    void connect_outputs(EngineOutputs outputs) override;
    [[nodiscard]] Result<protocol::StreamStarted>
    start_video(const protocol::StreamRequest& request, SourceSize source) override;
    void stop_video() override;
    void request_keyframe() noexcept override;
    [[nodiscard]] Status start_audio() override;
    void stop_audio() override;
    void apply_input(std::span<const protocol::InputEvent> events) override;
    void release_input() override;

private:
    using Outcome = decltype(Reply::outcome);

    struct Ticket {
        std::uint32_t id = 0;
        std::shared_ptr<PipeConnection> connection; ///< Null if there is no agent.
    };

    /// Sends a command (m_control_mutex held) and returns what await() needs.
    template <typename Command>
    [[nodiscard]] Ticket post(Command command);
    void send(const AgentCommand& command);
    [[nodiscard]] Result<Outcome> await(const Ticket& ticket);
    /// Waits until no output callback is running.
    void drain_outputs();

    void read_loop(const std::shared_ptr<PipeConnection>& connection);
    void deliver(AgentEvent& event);
    void deliver_reply(Reply& reply);

    EngineOutputs m_outputs; ///< Set before anything starts, then only read.

    /// Orders commands and guards the connection and what should be running. Held while
    /// sending, never while waiting; the reader thread never takes it.
    std::mutex m_control_mutex;
    std::shared_ptr<PipeConnection> m_connection;
    std::optional<StartVideo> m_video;
    bool m_audio = false;
    std::uint32_t m_next_request = 1;

    std::mutex m_reply_mutex; ///< Guards the fields below.
    std::condition_variable m_replied;
    std::map<std::uint32_t, std::optional<Outcome>> m_waiting;
    const PipeConnection* m_live = nullptr; ///< The connection that can still answer.

    std::mutex m_output_mutex;      ///< Held while an output callback runs.
    std::uint32_t m_next_frame = 0; ///< Reader thread only.

    std::mutex m_attach_mutex; ///< Serialises attach() and detach(); guards m_reader.
    std::jthread m_reader;
};

} // namespace viewport::host::ipc

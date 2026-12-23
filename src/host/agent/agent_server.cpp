#include "host/agent/agent_server.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "host/engine/host_engine.hpp"
#include "host/ipc/agent_messages.hpp"
#include "host/ipc/pipe.hpp"

namespace viewport::host::agent {

namespace {

void send(ipc::PipeConnection& connection, const ipc::AgentEvent& event) {
    if (auto sent = connection.send(ipc::encode_event(event)); !sent) {
        log::debug("event not sent: {}", sent.error().describe());
    }
}

[[nodiscard]] ipc::Failure to_failure(const Error& error) {
    return ipc::Failure{
        .kind = error.kind(),
        .native_code = error.native_code(),
        .message = error.message(),
    };
}

/// Carries out one command.
class Commands {
public:
    Commands(ipc::PipeConnection& connection, HostEngine& engine) noexcept
        : m_connection{&connection}, m_engine{&engine} {}

    void operator()(const ipc::StartVideo& command) const {
        auto started = m_engine->start_video(command.request, command.source);
        if (started) {
            reply(command.request_id, std::move(*started));
        } else {
            reply(command.request_id, to_failure(started.error()));
        }
    }

    void operator()(const ipc::StopVideo& command) const {
        m_engine->stop_video();
        reply(command.request_id, ipc::Done{});
    }

    void operator()(const ipc::RequestKeyframe& /*command*/) const { m_engine->request_keyframe(); }

    void operator()(const ipc::StartAudio& command) const {
        if (auto started = m_engine->start_audio(); !started) {
            reply(command.request_id, to_failure(started.error()));
        } else {
            reply(command.request_id, ipc::Done{});
        }
    }

    void operator()(const ipc::StopAudio& command) const {
        m_engine->stop_audio();
        reply(command.request_id, ipc::Done{});
    }

    void operator()(const ipc::ApplyInput& command) const { m_engine->apply_input(command.events); }

    void operator()(const ipc::ReleaseInput& /*command*/) const { m_engine->release_input(); }

private:
    void reply(std::uint32_t request_id, decltype(ipc::Reply::outcome) outcome) const {
        send(*m_connection, ipc::Reply{.request_id = request_id, .outcome = std::move(outcome)});
    }

    ipc::PipeConnection* m_connection;
    HostEngine* m_engine;
};

} // namespace

Status serve(ipc::PipeConnection& connection, HostEngine& engine) {
    engine.connect_outputs(
        EngineOutputs{
            .frame = [&connection](
                         const protocol::FrameInfo& info, std::span<const std::byte> data
                     ) { send(connection, ipc::VideoFrame{.info = info, .data = data}); },
            .audio = [&connection](
                         std::span<const std::byte> data
                     ) { send(connection, ipc::AudioPayload{.data = data}); },
            .pointer =
                [&connection](const PointerUpdate& update) {
                    if (!update.empty()) {
                        send(connection, ipc::PointerChanged{.update = update});
                    }
                },
        }
    );

    Status result;
    std::vector<std::byte> message;
    const Commands commands{connection, engine};
    while (true) {
        if (auto received = connection.receive(message); !received) {
            if (received.error().kind() != ErrorKind::Closed) {
                result = std::move(received);
            }
            break;
        }
        const auto command = ipc::decode_command(message);
        if (!command) {
            result = std::unexpected{command.error()};
            break;
        }
        std::visit(commands, *command);
    }
    connection.close(); // first, so no output thread stays blocked sending
    engine.stop_video();
    engine.stop_audio();
    engine.release_input();
    return result;
}

} // namespace viewport::host::agent

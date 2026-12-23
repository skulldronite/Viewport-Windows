#include "host/ipc/remote_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "common/error.hpp"
#include "common/log.hpp"
#include "common/mmcss.hpp"
#include "host/ipc/agent_messages.hpp"
#include "host/ipc/pipe.hpp"

namespace viewport::host::ipc {

namespace {

[[nodiscard]] std::unexpected<Error> no_agent() {
    return make_unexpected(ErrorKind::Closed, "the helper that captures the screen is not running");
}

[[nodiscard]] std::unexpected<Error> to_error(const Failure& failure) {
    return std::unexpected{Error{failure.kind, failure.message, failure.native_code}};
}

} // namespace

RemoteEngine::~RemoteEngine() {
    detach();
}

void RemoteEngine::connect_outputs(EngineOutputs outputs) {
    const std::scoped_lock lock{m_output_mutex};
    m_outputs = std::move(outputs);
}

void RemoteEngine::attach(std::unique_ptr<PipeConnection> connection) {
    detach();
    const std::scoped_lock attach_lock{m_attach_mutex};
    const std::shared_ptr<PipeConnection> shared{std::move(connection)};
    {
        const std::scoped_lock lock{m_reply_mutex};
        m_live = shared.get();
    }
    m_reader = std::jthread{[this, shared] { read_loop(shared); }};

    // Give the new agent what was running. Nobody waits for these answers.
    const std::scoped_lock lock{m_control_mutex};
    m_connection = shared;
    if (m_video) {
        StartVideo start = *m_video;
        start.request_id = m_next_request++;
        send(start);
    }
    if (m_audio) {
        send(StartAudio{.request_id = m_next_request++});
    }
}

void RemoteEngine::detach() {
    const std::scoped_lock attach_lock{m_attach_mutex};
    {
        const std::scoped_lock lock{m_control_mutex};
        if (m_connection) {
            m_connection->close();
            m_connection.reset();
        }
    }
    if (m_reader.joinable()) {
        m_reader.join();
    }
}

bool RemoteEngine::wait_until_lost(std::chrono::milliseconds timeout) {
    std::unique_lock lock{m_reply_mutex};
    return m_replied.wait_for(lock, timeout, [this] { return m_live == nullptr; });
}

void RemoteEngine::send(const AgentCommand& command) {
    if (!m_connection) {
        return;
    }
    if (auto sent = m_connection->send(encode_command(command)); !sent) {
        log::warning("helper command not sent: {}", sent.error().describe());
    }
}

template <typename Command>
RemoteEngine::Ticket RemoteEngine::post(Command command) {
    const Ticket ticket{.id = m_next_request++, .connection = m_connection};
    if (ticket.connection) {
        {
            const std::scoped_lock lock{m_reply_mutex};
            m_waiting.emplace(ticket.id, std::nullopt);
        }
        command.request_id = ticket.id;
        send(command);
    }
    return ticket;
}

Result<RemoteEngine::Outcome> RemoteEngine::await(const Ticket& ticket) {
    if (!ticket.connection) {
        return no_agent();
    }
    std::unique_lock lock{m_reply_mutex};
    const bool finished = m_replied.wait_for(lock, k_reply_timeout, [this, &ticket] {
        return m_waiting.at(ticket.id).has_value() || m_live != ticket.connection.get();
    });
    auto outcome = std::move(m_waiting.at(ticket.id));
    m_waiting.erase(ticket.id);
    lock.unlock();
    if (outcome) {
        return std::move(*outcome);
    }
    if (!finished) {
        // An agent that does not answer is no use: drop it, so it gets replaced.
        ticket.connection->close();
        return make_unexpected(ErrorKind::Timeout, "the screen capture helper did not answer");
    }
    return no_agent();
}

void RemoteEngine::drain_outputs() {
    const std::scoped_lock lock{m_output_mutex};
}

Result<protocol::StreamStarted>
RemoteEngine::start_video(const protocol::StreamRequest& request, SourceSize source) {
    Ticket ticket;
    {
        const std::scoped_lock lock{m_control_mutex};
        m_video = StartVideo{.request = request, .source = source};
        ticket = post(*m_video);
    }
    auto outcome = await(ticket);
    if (!outcome) {
        // The helper is gone, not the request refused: the next one is asked again.
        return std::unexpected{std::move(outcome.error())};
    }
    if (auto* const stream = std::get_if<protocol::StreamStarted>(&*outcome)) {
        return std::move(*stream);
    }
    {
        const std::scoped_lock lock{m_control_mutex};
        m_video.reset();
    }
    if (const auto* const failure = std::get_if<Failure>(&*outcome)) {
        return to_error(*failure);
    }
    return make_unexpected(ErrorKind::Protocol, "the helper did not describe the stream");
}

void RemoteEngine::stop_video() {
    Ticket ticket;
    {
        const std::scoped_lock lock{m_control_mutex};
        m_video.reset();
        ticket = post(StopVideo{});
    }
    // Without an agent there is nothing left to stop, so a failure changes nothing.
    [[maybe_unused]] const auto stopped = await(ticket);
    drain_outputs();
}

void RemoteEngine::request_keyframe() noexcept {
    try {
        const std::scoped_lock lock{m_control_mutex};
        send(RequestKeyframe{});
    } catch (const std::exception& error) {
        log::warning("keyframe request not sent: {}", error.what());
    }
}

Status RemoteEngine::start_audio() {
    Ticket ticket;
    {
        const std::scoped_lock lock{m_control_mutex};
        m_audio = true;
        ticket = post(StartAudio{});
    }
    const auto outcome = await(ticket);
    if (!outcome) {
        return std::unexpected{outcome.error()};
    }
    if (const auto* const failure = std::get_if<Failure>(&*outcome)) {
        const std::scoped_lock lock{m_control_mutex};
        m_audio = false;
        return to_error(*failure);
    }
    return {};
}

void RemoteEngine::stop_audio() {
    Ticket ticket;
    {
        const std::scoped_lock lock{m_control_mutex};
        m_audio = false;
        ticket = post(StopAudio{});
    }
    [[maybe_unused]] const auto stopped = await(ticket);
    drain_outputs();
}

void RemoteEngine::apply_input(std::span<const protocol::InputEvent> events) {
    const std::scoped_lock lock{m_control_mutex};
    while (!events.empty()) {
        const auto count = std::min(events.size(), k_max_input_events);
        const auto part = events.first(count);
        send(ApplyInput{.events = {part.begin(), part.end()}});
        events = events.subspan(count);
    }
}

void RemoteEngine::release_input() {
    const std::scoped_lock lock{m_control_mutex};
    send(ReleaseInput{});
}

void RemoteEngine::read_loop(const std::shared_ptr<PipeConnection>& connection) {
    const MmcssScope priority{L"Capture"}; // video frames pass through this thread
    std::vector<std::byte> message;
    while (true) {
        if (auto received = connection->receive(message); !received) {
            log::info("helper connection ended: {}", received.error().describe());
            break;
        }
        auto event = decode_event(message);
        if (!event) {
            log::error("helper connection dropped: {}", event.error().describe());
            connection->close();
            break;
        }
        deliver(*event);
    }
    {
        const std::scoped_lock lock{m_reply_mutex};
        m_live = nullptr;
    }
    m_replied.notify_all();
}

void RemoteEngine::deliver_reply(Reply& reply) {
    {
        const std::scoped_lock lock{m_reply_mutex};
        const auto waiting = m_waiting.find(reply.request_id);
        if (waiting == m_waiting.end()) {
            return; // answers a command nobody waits for
        }
        waiting->second = std::move(reply.outcome);
    }
    m_replied.notify_all();
}

void RemoteEngine::deliver(AgentEvent& event) {
    if (auto* const reply = std::get_if<Reply>(&event)) {
        deliver_reply(*reply);
        return;
    }
    const std::scoped_lock lock{m_output_mutex};
    if (auto* const frame = std::get_if<VideoFrame>(&event)) {
        frame->info.frame_number = m_next_frame++;
        if (m_outputs.frame) {
            m_outputs.frame(frame->info, frame->data);
        }
    } else if (const auto* const audio = std::get_if<AudioPayload>(&event)) {
        if (m_outputs.audio) {
            m_outputs.audio(audio->data);
        }
    } else if (const auto* const pointer = std::get_if<PointerChanged>(&event)) {
        if (m_outputs.pointer) {
            m_outputs.pointer(pointer->update);
        }
    }
}

} // namespace viewport::host::ipc

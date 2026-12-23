#include "host/agent/agent_main.hpp"

#include <windows.h>

#include <combaseapi.h>

#include <wil/resource.h>

#include <cerrno>
#include <cwchar>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

#include "common/error.hpp"
#include "common/log.hpp"
#include "common/version.hpp"
#include "host/agent/agent_server.hpp"
#include "host/engine/local_engine.hpp"
#include "host/ipc/peer.hpp"
#include "host/ipc/pipe.hpp"
#include "ui/controls.hpp"

namespace viewport::host::agent {

namespace {

void start_logging() {
    auto directory = log::default_log_directory();
    if (!directory) {
        return;
    }
    if (auto started = log::start_file_logging(*directory, L"agent"); !started) {
        log::warning("file logging unavailable: {}", started.error().describe());
    }
}

[[nodiscard]] Status serve_window(const AgentArguments& arguments) {
    auto connection = ipc::connect_pipe(arguments.pipe_name);
    if (!connection) {
        return std::unexpected{std::move(connection.error())};
    }
    if (auto verified = ipc::verify_peer(
            **connection,
            ipc::PeerRole::Server,
            {.process_id = arguments.window_process, .image = {}}
        );
        !verified) {
        return verified;
    }
    LocalEngine engine;
    return serve(**connection, engine);
}

} // namespace

std::optional<AgentArguments> parse_agent_arguments(std::span<const wchar_t* const> arguments) {
    if (arguments.size() != 3 || std::wstring_view{arguments.front()} != L"--agent") {
        return std::nullopt;
    }
    const wchar_t* const name = arguments.subspan(1).front();
    if (std::wstring_view{name}.empty()) {
        return std::nullopt;
    }
    const std::wstring_view number{arguments.back()};
    if (number.empty() || number.find_first_not_of(L"0123456789") != std::wstring_view::npos) {
        return std::nullopt;
    }
    errno = 0;
    const unsigned long long process = std::wcstoull(arguments.back(), nullptr, 10);
    if (errno != 0 || process == 0 || process > std::numeric_limits<DWORD>::max()) {
        return std::nullopt;
    }
    return AgentArguments{
        .pipe_name = name,
        .window_process = static_cast<DWORD>(process),
    };
}

int run_agent(const AgentArguments& arguments) {
    ui::harden_process();
    start_logging();
    log::info("Viewport Host {} agent starting", k_version);

    const auto com = wil::CoInitializeEx_failfast(COINIT_MULTITHREADED);
    const Status served = serve_window(arguments);
    if (!served) {
        log::error("agent stopped: {}", served.error().describe());
    }
    log::info("agent stopped");
    log::stop_file_logging();
    return served ? 0 : 1;
}

} // namespace viewport::host::agent

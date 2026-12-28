#include "host/drop/measurer.hpp"

#include <windows.h>

#include <exception>
#include <filesystem>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

#include "common/log.hpp"
#include "host/drop/tile_items.hpp"

namespace viewport::host::drop {

void Measurer::start(HWND window, UINT message) {
    m_window = window;
    m_message = message;
    m_thread = std::jthread{[this](const std::stop_token& stop) { run(stop); }};
}

void Measurer::add(std::filesystem::path path) {
    {
        const std::scoped_lock lock{m_mutex};
        m_waiting.push_back(std::move(path));
    }
    m_arrived.notify_all();
}

Measurer::Results Measurer::take() {
    const std::scoped_lock lock{m_mutex};
    return std::exchange(m_results, {});
}

void Measurer::run(const std::stop_token& stop) try {
    while (true) {
        std::filesystem::path path;
        {
            std::unique_lock lock{m_mutex};
            if (!m_arrived.wait(lock, stop, [this] { return !m_waiting.empty(); })) {
                return;
            }
            path = std::move(m_waiting.front());
            m_waiting.pop_front();
        }
        const ItemSize size = measure(path, stop);
        bool tell = false;
        {
            const std::scoped_lock lock{m_mutex};
            tell = m_results.empty(); // else a message is on its way already
            m_results.emplace_back(std::move(path), size);
        }
        if (tell) {
            PostMessageW(m_window, m_message, 0, 0);
        }
    }
} catch (const std::exception& failure) {
    log::warning("counting files ended: {}", failure.what());
}

} // namespace viewport::host::drop

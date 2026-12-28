// Measures the window's items on a thread of its own: a big folder takes a while.

#pragma once

#include <windows.h>

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include "host/drop/tile_items.hpp"

namespace viewport::host::drop {

/// Thread-safe.
class Measurer {
public:
    using Results = std::vector<std::pair<std::filesystem::path, ItemSize>>;

    /// `window` is posted `message` when there are results to take().
    void start(HWND window, UINT message);
    void add(std::filesystem::path path);
    [[nodiscard]] Results take();

private:
    void run(const std::stop_token& stop);

    HWND m_window = nullptr;
    UINT m_message = 0;
    std::mutex m_mutex; ///< Guards everything down to m_results.
    std::condition_variable_any m_arrived;
    std::deque<std::filesystem::path> m_waiting;
    Results m_results;
    std::jthread m_thread; ///< Last: it stops before what it uses is destroyed.
};

} // namespace viewport::host::drop

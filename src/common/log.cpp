#include "common/log.hpp"

#include <windows.h>

#include <knownfolders.h>
#include <shlobj.h>

#include <wil/resource.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <format>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "common/error.hpp"
#include "common/text.hpp"

namespace viewport::log {

namespace {

#ifdef NDEBUG
constexpr Level k_default_level = Level::Info;
#else
constexpr Level k_default_level = Level::Debug;
#endif

constexpr std::wstring_view k_invalid_stem_characters = L"\\/:*?\"<>|";
constexpr unsigned char k_first_printable = 0x20; // ASCII space
constexpr unsigned char k_delete = 0x7F;          // ASCII DEL

[[nodiscard]] bool is_control(char character) noexcept {
    const auto value = static_cast<unsigned char>(character);
    return (value < k_first_printable && character != '\t') || value == k_delete;
}

/// Last resort when logging itself fails: tell an attached debugger, which needs no allocation.
void report_logging_failure(const std::exception& failure) noexcept {
    OutputDebugStringW(L"Viewport: a log message was lost: ");
    OutputDebugStringA(failure.what());
    OutputDebugStringW(L"\n");
}

/// "2026-11-22 14:03:05.123 [INFO ] [1234] message\n" with control characters replaced.
[[nodiscard]] std::string format_line(Level level, std::string_view message) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::string line = std::format(
        "{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} [{}] [{}] ",
        now.wYear,
        now.wMonth,
        now.wDay,
        now.wHour,
        now.wMinute,
        now.wSecond,
        now.wMilliseconds,
        to_string(level),
        GetCurrentThreadId()
    );
    line.reserve(line.size() + message.size() + 1);
    std::ranges::transform(message, std::back_inserter(line), [](char character) {
        return is_control(character) ? ' ' : character;
    });
    line.push_back('\n');
    return line;
}

/// Moves an oversized log aside so a single file cannot grow without bound.
void rotate_if_large(const std::filesystem::path& path, const std::filesystem::path& old_path) {
    std::error_code size_error;
    const auto size = std::filesystem::file_size(path, size_error);
    if (!size_error && size > k_rotation_size) {
        // Best effort: if another process holds the file, keep appending to it.
        MoveFileExW(path.c_str(), old_path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

class Logger {
public:
    Status start(const std::filesystem::path& directory, std::wstring_view stem) {
        if (stem.empty()
            || stem.find_first_of(k_invalid_stem_characters) != std::wstring_view::npos) {
            return make_unexpected(ErrorKind::InvalidArgument, "invalid log file name");
        }
        if constexpr (k_enabled) {
            return open(directory, stem);
        } else {
            return {}; // release builds never create a log
        }
    }

    void stop() noexcept {
        try {
            const std::scoped_lock lock{m_mutex};
            m_file.reset();
        } catch (const std::exception& failure) {
            // Locking only fails if the mutex is broken; the handle is then closed at exit.
            report_logging_failure(failure);
        }
    }

    void set_minimum(Level level) noexcept { m_minimum.store(level, std::memory_order_relaxed); }

    [[nodiscard]] bool enabled(Level level) const noexcept {
        return level >= m_minimum.load(std::memory_order_relaxed);
    }

    void write(Level level, std::string_view message) noexcept {
        if constexpr (k_enabled) {
            if (!enabled(level)) {
                return;
            }
            try {
                const std::string line = format_line(level, message);
                if (IsDebuggerPresent() != FALSE) {
                    if (const auto wide = to_wide(line)) {
                        OutputDebugStringW(wide->c_str());
                    }
                }
                write_to_file(line);
            } catch (const std::exception& failure) {
                // Logging must never take the process down.
                report_logging_failure(failure);
            }
        }
    }

private:
    /// Opens "<directory>\<stem>.log" for appending (debug builds only).
    Status open(const std::filesystem::path& directory, std::wstring_view stem) {
        std::error_code directory_error;
        std::filesystem::create_directories(directory, directory_error);
        if (directory_error) {
            const auto code = static_cast<std::uint32_t>(directory_error.value());
            return std::unexpected{win32_error("Creating the log directory", code)};
        }

        const std::wstring stem_text{stem};
        const auto path = directory / (stem_text + L".log");
        rotate_if_large(path, directory / (stem_text + L".old.log"));

        wil::unique_hfile file{CreateFileW(
            path.c_str(),
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        )};
        if (!file) {
            return std::unexpected{last_win32_error("Opening the log file")};
        }

        const std::scoped_lock lock{m_mutex};
        m_file = std::move(file);
        return {};
    }

    void write_to_file(std::string_view line) {
        const auto length = static_cast<DWORD>(std::min<std::size_t>(line.size(), MAXDWORD));
        const std::scoped_lock lock{m_mutex};
        if (m_file) {
            DWORD written = 0;
            WriteFile(m_file.get(), line.data(), length, &written, nullptr);
        }
    }

    std::mutex m_mutex;
    wil::unique_hfile m_file;
    std::atomic<Level> m_minimum{k_default_level};
};

[[nodiscard]] Logger& logger() noexcept {
    static Logger instance;
    return instance;
}

} // namespace

Status start_file_logging(const std::filesystem::path& directory, std::wstring_view file_stem) {
    return logger().start(directory, file_stem);
}

void stop_file_logging() noexcept {
    logger().stop();
}

Result<std::filesystem::path> default_log_directory() {
    wil::unique_cotaskmem_string local_app_data;
    const HRESULT result =
        SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, local_app_data.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Locating %LOCALAPPDATA%", result)};
    }
    return std::filesystem::path{local_app_data.get()} / L"Viewport" / L"logs";
}

void set_minimum_level(Level level) noexcept {
    logger().set_minimum(level);
}

bool is_enabled(Level level) noexcept {
    return logger().enabled(level);
}

std::string_view to_string(Level level) noexcept {
    switch (level) {
        case Level::Debug:
            return "DEBUG";
        case Level::Info:
            return "INFO ";
        case Level::Warning:
            return "WARN ";
        case Level::Error:
            return "ERROR";
    }
    return "?????";
}

void write(Level level, std::string_view message) noexcept {
    logger().write(level, message);
}

} // namespace viewport::log

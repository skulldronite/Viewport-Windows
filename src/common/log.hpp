// Process-wide, thread-safe logging.
//
// Lines go to "<directory>\<file stem>.log" once start_file_logging() succeeds, and to an
// attached debugger at all times. Logging never throws and never terminates the process.
// Control characters in messages are replaced, so peer-supplied text cannot forge log lines.
// Never log secrets (PINs, keys, clipboard contents).

#pragma once

#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <string_view>
#include <utility>

#include "common/error.hpp"

namespace viewport::log {

enum class Level : std::uint8_t {
    Debug,
    Info,
    Warning,
    Error,
};

/// Files larger than this are moved to "<stem>.old.log" when logging starts.
inline constexpr std::uintmax_t k_rotation_size = 4ULL * 1024 * 1024;

/// Opens (creating if needed) "<directory>\<file_stem>.log" for appending. The stem must be a
/// plain file name without path separators. Several processes may append to the same file.
[[nodiscard]] Status
start_file_logging(const std::filesystem::path& directory, std::wstring_view file_stem);

/// Closes the log file; later messages only reach the debugger.
void stop_file_logging() noexcept;

/// "%LOCALAPPDATA%\Viewport\logs" for the current user.
[[nodiscard]] Result<std::filesystem::path> default_log_directory();

/// Messages below this level are discarded. Defaults to Debug in debug builds, Info otherwise.
void set_minimum_level(Level level) noexcept;
[[nodiscard]] bool is_enabled(Level level) noexcept;

[[nodiscard]] std::string_view to_string(Level level) noexcept;

/// Writes one already-formatted message.
void write(Level level, std::string_view message) noexcept;

template <typename... Args>
void write_formatted(Level level, std::format_string<Args...> format, Args&&... args) noexcept {
    if (!is_enabled(level)) {
        return;
    }
    try {
        write(level, std::format(format, std::forward<Args>(args)...));
    } catch (const std::exception&) {
        write(level, "<log message could not be formatted>");
    }
}

template <typename... Args>
void debug(std::format_string<Args...> format, Args&&... args) noexcept {
    write_formatted(Level::Debug, format, std::forward<Args>(args)...);
}

template <typename... Args>
void info(std::format_string<Args...> format, Args&&... args) noexcept {
    write_formatted(Level::Info, format, std::forward<Args>(args)...);
}

template <typename... Args>
void warning(std::format_string<Args...> format, Args&&... args) noexcept {
    write_formatted(Level::Warning, format, std::forward<Args>(args)...);
}

template <typename... Args>
void error(std::format_string<Args...> format, Args&&... args) noexcept {
    write_formatted(Level::Error, format, std::forward<Args>(args)...);
}

} // namespace viewport::log

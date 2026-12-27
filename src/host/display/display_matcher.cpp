#include "host/display/display_matcher.hpp"

#include <windows.h>

#include <shlobj.h>

#include <wil/resource.h>

#include <algorithm>
#include <charconv>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <system_error>
#include <utility>

#include "common/log.hpp"
#include "host/display/display_mode.hpp"
#include "host/display/display_scale.hpp"

namespace viewport::host {

namespace {

constexpr std::string_view k_scale_key = "scale=";

[[nodiscard]] std::optional<std::uint16_t> read_note(const std::filesystem::path& note) {
    std::ifstream file{note, std::ios::binary};
    if (!file) {
        return std::nullopt;
    }
    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    return parse_restore_note(text);
}

[[nodiscard]] bool write_note(const std::filesystem::path& note, std::uint16_t scale) {
    std::error_code error;
    std::filesystem::create_directories(note.parent_path(), error);
    std::ofstream file{note};
    file << format_restore_note(scale);
    file.flush();
    return static_cast<bool>(file);
}

} // namespace

std::string format_restore_note(std::uint16_t scale_percent) {
    return std::format("{}{}\n", k_scale_key, scale_percent);
}

std::optional<std::uint16_t> parse_restore_note(std::string_view text) noexcept {
    if (!text.starts_with(k_scale_key)) {
        return std::nullopt;
    }
    text.remove_prefix(k_scale_key.size());
    std::uint16_t scale = 0;
    const char* const end = std::to_address(text.end());
    const auto [stopped, error] = std::from_chars(std::to_address(text.begin()), end, scale);
    if (error != std::errc{}
        || std::ranges::find(k_scale_percents, scale) == k_scale_percents.end()) {
        return std::nullopt;
    }
    return scale;
}

DisplayMatcher::DisplayMatcher(std::filesystem::path note) : m_note{std::move(note)} {
    restore();
}

DisplayMatcher::~DisplayMatcher() {
    try {
        restore();
    } catch (const std::exception& failure) {
        // The note stays, so the next start tries again.
        log::error("screen not restored: {}", failure.what());
    }
}

Status DisplayMatcher::apply(std::uint16_t width, std::uint16_t height, std::uint16_t scale) {
    const auto device = primary_display_name();
    if (!device) {
        return std::unexpected{device.error()};
    }
    // A note already there holds the zoom from before the first change: keep it.
    std::error_code error;
    if (!std::filesystem::exists(m_note, error)) {
        const auto old_scale = read_scale(*device);
        if (!old_scale) {
            log::warning("the zoom will not be changed: {}", old_scale.error().describe());
            auto changed = set_display_mode(*device, width, height);
            m_mode_changed = m_mode_changed || changed.has_value(); // no note: remember it here
            return changed;
        }
        if (!write_note(m_note, *old_scale)) {
            return make_unexpected(
                ErrorKind::Internal, "The old screen settings could not be written down."
            );
        }
    }
    if (auto changed = set_display_mode(*device, width, height); !changed) {
        restore();
        return changed;
    }
    m_mode_changed = true;
    // After the mode: the levels Windows offers depend on the resolution.
    if (auto zoomed = write_scale(*device, scale); !zoomed) {
        log::warning("the zoom was not changed: {}", zoomed.error().describe());
    }
    log::info("screen set to {} x {} at {} %", width, height, scale);
    return {};
}

void DisplayMatcher::restore() {
    std::error_code error;
    const bool noted = std::filesystem::exists(m_note, error);
    if (!noted && !m_mode_changed) {
        return;
    }
    const auto device = primary_display_name();
    if (!device) {
        log::warning("screen not restored: {}", device.error().describe());
        return;
    }
    if (auto restored = restore_display_mode(*device); !restored) {
        log::warning("screen not restored: {}", restored.error().describe());
        return; // the note stays, for the next try
    }
    m_mode_changed = false;
    if (const auto scale = read_note(m_note)) {
        if (auto zoomed = write_scale(*device, *scale); !zoomed) {
            log::warning("zoom not restored: {}", zoomed.error().describe());
            return;
        }
    }
    std::filesystem::remove(m_note, error);
    log::info("screen settings restored");
}

Result<std::filesystem::path> default_restore_note() {
    wil::unique_cotaskmem_string local;
    const HRESULT result =
        SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, local.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Locating %LOCALAPPDATA%", result)};
    }
    return std::filesystem::path{local.get()} / L"Viewport" / L"display-restore.ini";
}

} // namespace viewport::host

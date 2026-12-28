#include "client/settings.hpp"

#include <windows.h>

#include <shlobj.h>

#include <wil/resource.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"
#include "net/endpoint.hpp"

namespace viewport::client {

namespace {

constexpr std::string_view k_keep_awake = "keep_awake";
constexpr std::string_view k_audio = "audio";
constexpr std::string_view k_clipboard = "clipboard";
constexpr std::string_view k_send_at_once = "send_copies_at_once";
constexpr std::string_view k_never_enlarge = "never_enlarge";
constexpr std::string_view k_picture_size = "picture_size";
constexpr std::string_view k_bitrate = "bitrate_mbps";
constexpr std::string_view k_match_display = "match_display";
constexpr std::string_view k_full_colour = "full_colour";
constexpr std::string_view k_encoder_effort = "encoder_effort";
constexpr std::string_view k_video_format = "video_format";
constexpr std::string_view k_tile_own_icon = "tile_own_icon";
constexpr std::string_view k_pc = "pc"; // address, a space, the name; one line each
/// A settings file is a few lines; anything far larger is not ours.
constexpr std::uintmax_t k_max_file_size = std::uintmax_t{64} * 1024;

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    constexpr std::string_view k_blank = " \t\r\n";
    const auto first = text.find_first_not_of(k_blank);
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(k_blank);
    return text.substr(first, last - first + 1);
}

[[nodiscard]] std::optional<bool> parse_flag(std::string_view value) noexcept {
    if (value == "1") {
        return true;
    }
    if (value == "0") {
        return false;
    }
    return std::nullopt;
}

/// 0 and 1 are also what the earlier on/off setting wrote: off, and text and images.
[[nodiscard]] std::optional<protocol::ClipboardMode>
parse_clipboard(std::string_view value) noexcept {
    if (value == "0") {
        return protocol::ClipboardMode::Off;
    }
    if (value == "1") {
        return protocol::ClipboardMode::TextAndImages;
    }
    if (value == "2") {
        return protocol::ClipboardMode::Everything;
    }
    return std::nullopt;
}

void parse_pc(std::string_view value, std::vector<SavedPc>& pcs) {
    const auto space = value.find(' ');
    const std::string_view address = value.substr(0, space);
    if (pcs.size() >= k_max_saved_pcs || !net::parse_ipv4(address)) {
        return;
    }
    pcs.push_back({
        .address = std::string{address},
        .name = std::string{space == std::string_view::npos ? "" : trim(value.substr(space))},
    });
}

[[nodiscard]] Result<std::filesystem::path> settings_path() {
    wil::unique_cotaskmem_string roaming;
    const HRESULT result =
        SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, roaming.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Locating %APPDATA%", result)};
    }
    return std::filesystem::path{roaming.get()} / L"Viewport" / L"client.ini";
}

} // namespace

ClientSettings parse_settings(std::string_view text) {
    ClientSettings settings;
    while (!text.empty()) {
        const auto end = text.find('\n');
        const std::string_view line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);

        const auto equals = line.find('=');
        if (equals == std::string_view::npos) {
            continue;
        }
        const std::string_view name = trim(line.substr(0, equals));
        const std::string_view value = trim(line.substr(equals + 1));
        if (name == k_keep_awake) {
            settings.keep_awake = parse_flag(value).value_or(settings.keep_awake);
        } else if (name == k_audio) {
            settings.audio = parse_flag(value).value_or(settings.audio);
        } else if (name == k_pc) {
            parse_pc(value, settings.pcs);
        } else if (name == k_clipboard) {
            settings.clipboard = parse_clipboard(value).value_or(settings.clipboard);
        } else if (name == k_send_at_once) {
            settings.send_copies_at_once = parse_flag(value).value_or(settings.send_copies_at_once);
        } else if (name == k_never_enlarge) {
            settings.never_enlarge = parse_flag(value).value_or(settings.never_enlarge);
        } else if (name == k_picture_size) {
            settings.quality.picture_size =
                parse_picture_size(value).value_or(settings.quality.picture_size);
        } else if (name == k_bitrate) {
            settings.quality.bitrate_mbps =
                parse_bitrate_mbps(value).value_or(settings.quality.bitrate_mbps);
        } else if (name == k_match_display) {
            settings.quality.match_display =
                parse_flag(value).value_or(settings.quality.match_display);
        } else if (name == k_full_colour) {
            settings.quality.full_colour = parse_flag(value).value_or(settings.quality.full_colour);
        } else if (name == k_encoder_effort) {
            settings.quality.encoder_effort =
                parse_encoder_effort(value).value_or(settings.quality.encoder_effort);
        } else if (name == k_video_format) {
            settings.quality.h264_only = value == "h264";
        } else if (name == k_tile_own_icon) {
            settings.separate_tile_icon = parse_flag(value).value_or(settings.separate_tile_icon);
        }
    }
    return settings;
}

std::string format_settings(const ClientSettings& settings) {
    std::string text = std::format(
        "{}={}\n{}={}\n{}={}\n{}={}\n{}={}\n{}={}\n{}={}\n{}={}\n{}={}\n",
        k_keep_awake,
        settings.keep_awake ? 1 : 0,
        k_audio,
        settings.audio ? 1 : 0,
        k_clipboard,
        std::to_underlying(settings.clipboard),
        k_never_enlarge,
        settings.never_enlarge ? 1 : 0,
        k_picture_size,
        picture_size_name(settings.quality.picture_size),
        k_bitrate,
        settings.quality.bitrate_mbps,
        k_match_display,
        settings.quality.match_display ? 1 : 0,
        k_full_colour,
        settings.quality.full_colour ? 1 : 0,
        k_encoder_effort,
        settings.quality.encoder_effort
    );
    std::format_to(
        std::back_inserter(text),
        "{}={}\n{}={}\n{}={}\n",
        k_send_at_once,
        settings.send_copies_at_once ? 1 : 0,
        k_video_format,
        settings.quality.h264_only ? "h264" : "auto",
        k_tile_own_icon,
        settings.separate_tile_icon ? 1 : 0
    );
    for (const SavedPc& pc : settings.pcs) {
        std::format_to(std::back_inserter(text), "{}={} {}\n", k_pc, pc.address, pc.name);
    }
    return text;
}

ClientSettings load_settings() {
    const auto path = settings_path();
    if (!path) {
        log::warning("settings unavailable: {}", path.error().describe());
        return {};
    }
    std::error_code error;
    const auto size = std::filesystem::file_size(*path, error);
    if (error || size > k_max_file_size) {
        return {}; // not saved yet (or not ours): the defaults
    }
    std::ifstream file{*path, std::ios::binary};
    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    return parse_settings(text);
}

void save_settings(const ClientSettings& settings) {
    const auto path = settings_path();
    if (!path) {
        log::warning("settings not saved: {}", path.error().describe());
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(path->parent_path(), error);
    std::ofstream file{*path}; // replaces the old file
    file << format_settings(settings);
    if (!file) {
        log::warning("settings not saved to {}", path->string());
    }
}

} // namespace viewport::client

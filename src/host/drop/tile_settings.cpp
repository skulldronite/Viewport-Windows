#include "host/drop/tile_settings.hpp"

#include <windows.h>

#include <shlobj.h>

#include <wil/resource.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "common/log.hpp"

namespace viewport::host::drop {

namespace {

constexpr const char* k_at_once = "send_dragged_at_once=1";

} // namespace

std::filesystem::path tile_settings_path() {
    wil::unique_cotaskmem_string roaming;
    if (FAILED(
            SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, roaming.put())
        )) {
        return {};
    }
    return std::filesystem::path{roaming.get()} / L"Viewport" / L"droptile.ini";
}

TileSettings load_tile_settings(const std::filesystem::path& file) {
    TileSettings settings;
    std::ifstream in{file};
    for (std::string line; std::getline(in, line);) {
        if (line == k_at_once) {
            settings.send_dragged_at_once = true;
        }
    }
    return settings;
}

void save_tile_settings(const std::filesystem::path& file, const TileSettings& settings) {
    if (file.empty()) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::ofstream out{file, std::ios::trunc};
    if (settings.send_dragged_at_once) {
        out << k_at_once << '\n';
    }
    if (!out) {
        log::warning("the Send To PC settings could not be saved");
    }
}

} // namespace viewport::host::drop

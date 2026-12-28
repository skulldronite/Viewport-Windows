#include "host/drop/drop_destination.hpp"

#include <windows.h>

#include <comdef.h>
#include <ocidl.h>

#include <exdisp.h>
#include <shlguid.h>
#include <shlobj.h>
#include <uiautomation.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>

#include "host/drop/shell_user.hpp"

namespace viewport::host::drop {

namespace {

[[nodiscard]] std::filesystem::path known_folder(const KNOWNFOLDERID& id) {
    const auto token = shell_user_token();
    wil::unique_cotaskmem_string path;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, token.get(), &path))) {
        return {};
    }
    return path.get();
}

/// The folder the Explorer window `window` shows; empty for one that is no folder on disk.
[[nodiscard]] std::filesystem::path shown_folder(HWND window) {
    const auto shell = wil::CoCreateInstanceNoThrow<IShellWindows>(CLSID_ShellWindows, CLSCTX_ALL);
    long count = 0;
    if (!shell || FAILED(shell->get_Count(&count))) {
        return {};
    }
    for (long index = 0; index < count; ++index) {
        const _variant_t item{index};
        wil::com_ptr_nothrow<IDispatch> dispatch;
        if (shell->Item(item, &dispatch) != S_OK || !dispatch) {
            continue;
        }
        const auto app = dispatch.try_query<IWebBrowserApp>();
        SHANDLE_PTR handle = 0;
        if (!app || FAILED(app->get_HWND(&handle)) || std::bit_cast<HWND>(handle) != window) {
            continue;
        }
        const auto provider = app.try_query<IServiceProvider>();
        wil::com_ptr_nothrow<IShellBrowser> browser;
        wil::com_ptr_nothrow<IShellView> view;
        if (!provider
            || FAILED(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser)))
            || FAILED(browser->QueryActiveShellView(&view))) {
            return {};
        }
        const auto folder_view = view.try_query<IFolderView>();
        wil::com_ptr_nothrow<IPersistFolder2> folder;
        wil::unique_cotaskmem_ptr<ITEMIDLIST> id;
        if (!folder_view || FAILED(folder_view->GetFolder(IID_PPV_ARGS(&folder)))) {
            return {};
        }
        // A statement of its own: out_param fills `id` only when the whole statement ends.
        if (FAILED(folder->GetCurFolder(wil::out_param(id)))) {
            return {};
        }
        wil::unique_cotaskmem_string path;
        if (FAILED(SHGetNameFromIDList(id.get(), SIGDN_FILESYSPATH, &path))) {
            return {};
        }
        return path.get();
    }
    return {};
}

/// The name of the list item (an icon or a row) at `point`; empty if there is none.
[[nodiscard]] std::filesystem::path item_at(POINT point) {
    const auto automation =
        wil::CoCreateInstanceNoThrow<IUIAutomation>(CLSID_CUIAutomation, CLSCTX_INPROC_SERVER);
    wil::com_ptr_nothrow<IUIAutomationElement> element;
    wil::com_ptr_nothrow<IUIAutomationTreeWalker> walker;
    if (!automation || FAILED(automation->ElementFromPoint(point, &element))
        || FAILED(automation->get_ControlViewWalker(&walker))) {
        return {};
    }
    constexpr int k_levels = 3; // the text or picture inside an item is what is hit
    for (int level = 0; element && level < k_levels; ++level) {
        CONTROLTYPEID type = 0;
        if (SUCCEEDED(element->get_CurrentControlType(&type))
            && type == UIA_ListItemControlTypeId) {
            wil::unique_bstr name;
            if (FAILED(element->get_CurrentName(&name)) || !name) {
                return {};
            }
            return std::wstring_view{name.get()};
        }
        wil::com_ptr_nothrow<IUIAutomationElement> parent;
        if (FAILED(walker->GetParentElement(element.get(), &parent))) {
            break;
        }
        element = std::move(parent);
    }
    return {};
}

} // namespace

POINT pointed_pixel(const RECT& monitor, std::uint16_t x, std::uint16_t y) noexcept {
    constexpr int k_full = 65'535;
    return {
        .x = monitor.left + MulDiv(x, monitor.right - monitor.left - 1, k_full),
        .y = monitor.top + MulDiv(y, monitor.bottom - monitor.top - 1, k_full),
    };
}

std::filesystem::path
into_item(const std::filesystem::path& folder, const std::filesystem::path& item) {
    // A name only: nothing that leads anywhere else.
    if (item.empty() || item != item.filename() || item == L"." || item == L"..") {
        return folder;
    }
    std::error_code error;
    const auto inside = folder / item;
    return std::filesystem::is_directory(inside, error) ? inside : folder;
}

std::filesystem::path drop_destination(std::uint16_t x, std::uint16_t y) {
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint({.x = 0, .y = 0}, MONITOR_DEFAULTTOPRIMARY), &monitor)
        == FALSE) {
        return known_folder(FOLDERID_Downloads);
    }
    const POINT point = pointed_pixel(monitor.rcMonitor, x, y);
    auto* const window = GetAncestor(WindowFromPoint(point), GA_ROOT);
    std::array<wchar_t, 64> name{};
    GetClassNameW(window, name.data(), static_cast<int>(name.size()));
    const std::wstring_view kind{name.data()};
    std::filesystem::path folder;
    if (kind == L"Progman" || kind == L"WorkerW") {
        folder = known_folder(FOLDERID_Desktop);
    } else if (kind == L"CabinetWClass") {
        folder = shown_folder(window);
    }
    if (folder.empty()) {
        return known_folder(FOLDERID_Downloads);
    }
    return into_item(folder, item_at(point));
}

} // namespace viewport::host::drop

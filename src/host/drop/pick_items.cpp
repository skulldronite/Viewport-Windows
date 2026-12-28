#include "host/drop/pick_items.hpp"

#include <windows.h>

#include <shobjidl.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <filesystem>
#include <vector>

namespace viewport::host::drop {

std::vector<std::filesystem::path> pick_items(HWND owner, Pick what) {
    std::vector<std::filesystem::path> picked;
    wil::com_ptr_nothrow<IFileOpenDialog> dialog;
    FILEOPENDIALOGOPTIONS options = 0;
    if (FAILED(CoCreateInstance(
            CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)
        ))
        || FAILED(dialog->GetOptions(&options))) {
        return picked;
    }
    options |= DWORD{FOS_ALLOWMULTISELECT} | DWORD{FOS_FORCEFILESYSTEM} | DWORD{FOS_NOCHANGEDIR};
    if (what == Pick::Folders) {
        options |= DWORD{FOS_PICKFOLDERS};
    }
    wil::com_ptr_nothrow<IShellItemArray> results;
    DWORD count = 0;
    if (FAILED(dialog->SetOptions(options)) || FAILED(dialog->Show(owner))
        || FAILED(dialog->GetResults(&results)) || FAILED(results->GetCount(&count))) {
        return picked;
    }
    for (DWORD index = 0; index < count; ++index) {
        wil::com_ptr_nothrow<IShellItem> item;
        wil::unique_cotaskmem_string path;
        if (SUCCEEDED(results->GetItemAt(index, &item))
            && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            picked.emplace_back(path.get());
        }
    }
    return picked;
}

} // namespace viewport::host::drop

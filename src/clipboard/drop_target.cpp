#include "clipboard/drop_target.hpp"

#include <windows.h>

#include <ole2.h>
#include <shellapi.h>

#include <wil/com.h>
#include <wil/resource.h>
#include <wrl/implements.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

[[nodiscard]] FORMATETC dropped_files_format() noexcept {
    return {
        .cfFormat = CF_HDROP,
        .ptd = nullptr,
        .dwAspect = DVASPECT_CONTENT,
        .lindex = -1,
        .tymed = TYMED_HGLOBAL,
    };
}

/// The medium's global block, read without naming the union it sits in.
[[nodiscard]] HDROP dropped_block(const STGMEDIUM& medium) noexcept {
    const auto bytes = std::as_bytes(std::span{&medium, 1}).subspan(offsetof(STGMEDIUM, hGlobal));
    std::array<std::byte, sizeof(std::uintptr_t)> raw{};
    std::ranges::copy(bytes.first(raw.size()), raw.begin());
    return std::bit_cast<HDROP>(raw);
}

[[nodiscard]] std::vector<std::filesystem::path> paths_of(IDataObject& data) {
    FORMATETC format = dropped_files_format();
    wil::unique_stg_medium medium;
    std::vector<std::filesystem::path> files;
    if (FAILED(data.GetData(&format, &medium)) || medium.tymed != TYMED_HGLOBAL) {
        return files;
    }
    auto* const drop = dropped_block(medium);
    constexpr UINT k_count_them = 0xFFFFFFFF;
    const UINT count = DragQueryFileW(drop, k_count_them, nullptr, 0);
    for (UINT index = 0; index < count && index <= protocol::k_max_offered_files; ++index) {
        std::wstring name(DragQueryFileW(drop, index, nullptr, 0), L'\0');
        DragQueryFileW(drop, index, name.data(), static_cast<UINT>(name.size() + 1));
        files.emplace_back(std::move(name));
    }
    return files;
}

class FileDropTarget final
    : public Microsoft::WRL::
          RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IDropTarget> {
public:
    FileDropTarget(Dropped dropped, Hovering hovering) noexcept
        : m_dropped{std::move(dropped)}, m_hovering{std::move(hovering)} {}

    HRESULT STDMETHODCALLTYPE DragEnter(
        IDataObject* data, DWORD /*keys*/, POINTL /*point*/, DWORD* effect
    ) noexcept override {
        if (data == nullptr || effect == nullptr) {
            return E_INVALIDARG;
        }
        FORMATETC format = dropped_files_format();
        m_has_files = data->QueryGetData(&format) == S_OK;
        choose(*effect);
        hover(*effect != DROPEFFECT_NONE);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE
    DragOver(DWORD /*keys*/, POINTL /*point*/, DWORD* effect) noexcept override {
        if (effect == nullptr) {
            return E_INVALIDARG;
        }
        choose(*effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() noexcept override {
        m_has_files = false;
        hover(false);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE
    Drop(IDataObject* data, DWORD /*keys*/, POINTL point, DWORD* effect) noexcept override {
        if (data == nullptr || effect == nullptr) {
            return E_INVALIDARG;
        }
        hover(false);
        try {
            auto files = paths_of(*data);
            m_has_files = !files.empty();
            choose(*effect);
            if (*effect != DROPEFFECT_NONE) {
                m_dropped(std::move(files), POINT{.x = point.x, .y = point.y});
            }
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
        return S_OK;
    }

private: /// Only ever a copy: the source must not delete what it dragged.
    void choose(DWORD& effect) const noexcept {
        const bool possible = m_has_files && (effect & DROPEFFECT_COPY) != 0;
        effect = possible ? DWORD{DROPEFFECT_COPY} : DWORD{DROPEFFECT_NONE};
    }

    void hover(bool over) const noexcept {
        if (m_hovering) {
            m_hovering(over);
        }
    }

    Dropped m_dropped;
    Hovering m_hovering;
    bool m_has_files = false;
};

} // namespace

wil::com_ptr_nothrow<IDropTarget> make_drop_target(Dropped dropped, Hovering hovering) {
    auto target = Microsoft::WRL::Make<FileDropTarget>(std::move(dropped), std::move(hovering));
    wil::com_ptr_nothrow<IDropTarget> result;
    result.attach(target.Detach()); // the reference passes to the caller
    return result;
}

Status DropRegistration::accept(HWND window, Dropped dropped, Hovering hovering) {
    revoke();
    const auto target = make_drop_target(std::move(dropped), std::move(hovering));
    const HRESULT registered = RegisterDragDrop(window, target.get());
    if (FAILED(registered)) {
        return make_unexpected(ErrorKind::HResult, "the window cannot accept dropped files");
    }
    m_window = window;
    return {};
}

void DropRegistration::revoke() noexcept {
    if (m_window != nullptr) {
        RevokeDragDrop(m_window);
        m_window = nullptr;
    }
}

} // namespace viewport::clipboard

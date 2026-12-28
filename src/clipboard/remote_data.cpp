#include "clipboard/remote_data.hpp"

#include <windows.h>

#include <objidl.h>
#include <shlobj.h>
#include <wil/com.h>
#include <wrl/implements.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "clipboard/fetcher.hpp"
#include "clipboard/remote_stream.hpp"
#include "clipboard/win32_clipboard.hpp"
#include "common/text.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

[[nodiscard]] CLIPFORMAT registered(const wchar_t* name) noexcept {
    return static_cast<CLIPFORMAT>(RegisterClipboardFormatW(name));
}

/// Hands `bytes`, and `zeros` further zero bytes, to the caller as a global memory block.
[[nodiscard]] HRESULT
give(std::span<const std::byte> bytes, std::size_t zeros, STGMEDIUM& medium) noexcept {
    wil::unique_hglobal memory{GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes.size() + zeros)};
    if (!memory) {
        return E_OUTOFMEMORY;
    }
    if (!bytes.empty()) {
        const GlobalView view{memory.get()};
        if (view.data() == nullptr) {
            return E_OUTOFMEMORY;
        }
        std::memcpy(view.data(), bytes.data(), bytes.size());
    }
    medium = STGMEDIUM{.tymed = TYMED_HGLOBAL, .hGlobal = memory.release(), .pUnkForRelease = {}};
    return S_OK;
}

[[nodiscard]] HRESULT give_value(DWORD value, STGMEDIUM& medium) noexcept {
    return give(std::as_bytes(std::span{&value, 1}), 0, medium);
}

[[nodiscard]] FILEDESCRIPTORW describe(const protocol::OfferedFile& file) {
    FILEDESCRIPTORW description{};
    description.dwFlags = static_cast<DWORD>(FD_ATTRIBUTES) | static_cast<DWORD>(FD_WRITESTIME)
                          | static_cast<DWORD>(FD_PROGRESSUI);
    description.dwFileAttributes =
        file.directory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    constexpr unsigned k_half = 32;
    description.ftLastWriteTime.dwLowDateTime = static_cast<DWORD>(file.modified);
    description.ftLastWriteTime.dwHighDateTime = static_cast<DWORD>(file.modified >> k_half);
    if (!file.directory) {
        description.dwFlags |= static_cast<DWORD>(FD_FILESIZE);
        description.nFileSizeLow = static_cast<DWORD>(file.size);
        description.nFileSizeHigh = static_cast<DWORD>(file.size >> k_half);
    }
    // The name was checked when the offer was decoded, its length included.
    const std::wstring name = to_wide(file.path).value_or(std::wstring{});
    const std::span target{description.cFileName};
    name.copy(target.data(), target.size() - 1);
    return description;
}

class RemoteData final : public Microsoft::WRL::RuntimeClass<
                             Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                             IDataObject,
                             IDataObjectAsyncCapability> {
public:
    RemoteData(
        protocol::ClipboardOffer offer,
        std::shared_ptr<Fetcher> fetcher,
        std::shared_ptr<CopyAhead> ahead
    );

    IFACEMETHODIMP GetData(FORMATETC* wanted, STGMEDIUM* medium) noexcept override;
    IFACEMETHODIMP QueryGetData(FORMATETC* wanted) noexcept override;
    IFACEMETHODIMP EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) noexcept override;

    IFACEMETHODIMP GetDataHere(FORMATETC* /*format*/, STGMEDIUM* /*medium*/) noexcept override {
        return E_NOTIMPL;
    }
    IFACEMETHODIMP GetCanonicalFormatEtc(FORMATETC* /*in*/, FORMATETC* out) noexcept override {
        if (out != nullptr) {
            out->ptd = nullptr;
        }
        return E_NOTIMPL;
    }
    IFACEMETHODIMP
    SetData(FORMATETC* /*format*/, STGMEDIUM* /*medium*/, BOOL /*release*/) noexcept override {
        return E_NOTIMPL;
    }
    IFACEMETHODIMP DAdvise(
        FORMATETC* /*format*/, DWORD /*flags*/, IAdviseSink* /*sink*/, DWORD* /*id*/
    ) noexcept override {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    IFACEMETHODIMP DUnadvise(DWORD /*id*/) noexcept override { return OLE_E_ADVISENOTSUPPORTED; }
    IFACEMETHODIMP EnumDAdvise(IEnumSTATDATA** /*out*/) noexcept override {
        return OLE_E_ADVISENOTSUPPORTED;
    }

    // Explorer asks for these to copy on a thread of its own, keeping its window responsive.
    IFACEMETHODIMP SetAsyncMode(BOOL async) noexcept override {
        m_async = async;
        return S_OK;
    }
    IFACEMETHODIMP GetAsyncMode(BOOL* async) noexcept override {
        *async = m_async;
        return S_OK;
    }
    IFACEMETHODIMP StartOperation(IBindCtx* /*context*/) noexcept override {
        m_in_operation = TRUE;
        return S_OK;
    }
    IFACEMETHODIMP InOperation(BOOL* busy) noexcept override {
        *busy = m_in_operation;
        return S_OK;
    }
    IFACEMETHODIMP
    EndOperation(HRESULT /*result*/, IBindCtx* /*context*/, DWORD /*effect*/) noexcept override {
        m_in_operation = FALSE;
        return S_OK;
    }

private:
    [[nodiscard]] std::vector<FORMATETC> offered() const;
    [[nodiscard]] HRESULT give_descriptors(STGMEDIUM& medium) const;
    [[nodiscard]] HRESULT give_contents(LONG index, STGMEDIUM& medium) const;
    [[nodiscard]] HRESULT give_format(protocol::ClipboardFormat format, STGMEDIUM& medium);

    protocol::ClipboardOffer m_offer;
    std::shared_ptr<Fetcher> m_fetcher;
    std::shared_ptr<CopyAhead> m_ahead;
    std::array<std::optional<std::vector<std::byte>>, protocol::k_clipboard_format_count> m_cache;
    CLIPFORMAT m_descriptor = registered(CFSTR_FILEDESCRIPTORW);
    CLIPFORMAT m_contents = registered(CFSTR_FILECONTENTS);
    CLIPFORMAT m_effect = registered(CFSTR_PREFERREDDROPEFFECT);
    // Formats that keep this content out of clipboard histories and the cloud clipboard,
    // which would otherwise fetch all of it the moment it is offered.
    CLIPFORMAT m_no_monitor = registered(L"ExcludeClipboardContentFromMonitorProcessing");
    CLIPFORMAT m_no_history = registered(L"CanIncludeInClipboardHistory");
    CLIPFORMAT m_no_cloud = registered(L"CanUploadToCloudClipboard");
    BOOL m_async = TRUE;
    BOOL m_in_operation = FALSE;
};

RemoteData::RemoteData(
    protocol::ClipboardOffer offer,
    std::shared_ptr<Fetcher> fetcher,
    std::shared_ptr<CopyAhead> ahead
)
    : m_offer{std::move(offer)}, m_fetcher{std::move(fetcher)}, m_ahead{std::move(ahead)} {}

std::vector<FORMATETC> RemoteData::offered() const {
    std::vector<FORMATETC> formats;
    const auto add = [&formats](CLIPFORMAT format, DWORD tymed) {
        formats.push_back({
            .cfFormat = format,
            .ptd = nullptr,
            .dwAspect = DVASPECT_CONTENT,
            .lindex = -1,
            .tymed = tymed,
        });
    };
    if (!m_offer.files.empty()) {
        add(m_descriptor, TYMED_HGLOBAL);
        add(m_contents, TYMED_ISTREAM);
        add(m_effect, TYMED_HGLOBAL);
    }
    for (std::uint8_t index = 0; index < protocol::k_clipboard_format_count; ++index) {
        const auto format = static_cast<protocol::ClipboardFormat>(index);
        if ((m_offer.formats & protocol::format_bit(format)) != 0) {
            add(static_cast<CLIPFORMAT>(win32_format(format)), TYMED_HGLOBAL);
        }
    }
    add(m_no_monitor, TYMED_HGLOBAL);
    add(m_no_history, TYMED_HGLOBAL);
    add(m_no_cloud, TYMED_HGLOBAL);
    return formats;
}

IFACEMETHODIMP RemoteData::QueryGetData(FORMATETC* wanted) noexcept try {
    if (wanted == nullptr) {
        return E_INVALIDARG;
    }
    const auto formats = offered();
    const bool known = std::ranges::any_of(formats, [wanted](const FORMATETC& format) {
        return format.cfFormat == wanted->cfFormat && (format.tymed & wanted->tymed) != 0;
    });
    return known ? S_OK : DV_E_FORMATETC;
} catch (...) {
    return E_OUTOFMEMORY;
}

IFACEMETHODIMP RemoteData::EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) noexcept try {
    if (direction != DATADIR_GET) {
        return E_NOTIMPL;
    }
    const auto formats = offered();
    return SHCreateStdEnumFmtEtc(static_cast<UINT>(formats.size()), formats.data(), out);
} catch (...) {
    return E_OUTOFMEMORY;
}

IFACEMETHODIMP RemoteData::GetData(FORMATETC* wanted, STGMEDIUM* medium) noexcept try {
    if (wanted == nullptr || medium == nullptr) {
        return E_INVALIDARG;
    }
    *medium = {};
    if (const HRESULT known = QueryGetData(wanted); known != S_OK) {
        return known;
    }
    const CLIPFORMAT format = wanted->cfFormat;
    if (format == m_descriptor) {
        return give_descriptors(*medium);
    }
    if (format == m_contents) {
        return give_contents(wanted->lindex, *medium);
    }
    if (format == m_effect) {
        return give_value(DROPEFFECT_COPY, *medium);
    }
    if (format == m_no_monitor || format == m_no_history || format == m_no_cloud) {
        return give_value(0, *medium);
    }
    for (std::uint8_t index = 0; index < protocol::k_clipboard_format_count; ++index) {
        const auto kind = static_cast<protocol::ClipboardFormat>(index);
        if (format == win32_format(kind)) {
            return give_format(kind, *medium);
        }
    }
    return DV_E_FORMATETC;
} catch (...) {
    return E_OUTOFMEMORY;
}

HRESULT RemoteData::give_descriptors(STGMEDIUM& medium) const {
    const auto count = static_cast<UINT>(m_offer.files.size());
    std::vector<std::byte> group(sizeof(count));
    std::memcpy(group.data(), &count, sizeof(count));
    for (const protocol::OfferedFile& file : m_offer.files) {
        const FILEDESCRIPTORW description = describe(file);
        const auto bytes = std::as_bytes(std::span{&description, 1});
        group.insert(group.end(), bytes.begin(), bytes.end());
    }
    return give(group, 0, medium);
}

HRESULT RemoteData::give_contents(LONG index, STGMEDIUM& medium) const {
    if (index < 0 || static_cast<std::size_t>(index) >= m_offer.files.size()) {
        return DV_E_LINDEX;
    }
    const protocol::OfferedFile& file = m_offer.files.at(static_cast<std::size_t>(index));
    if (file.directory) {
        return DV_E_LINDEX;
    }
    const auto slash = file.path.rfind('\\');
    const auto name = file.path.substr(slash == std::string::npos ? 0 : slash + 1);
    PieceSource source;
    if (m_ahead) {
        source = [ahead = m_ahead](const protocol::ClipboardFetch& fetch) {
            return ahead->read(fetch.index, fetch.offset, fetch.length);
        };
    } else {
        source = [fetcher = m_fetcher](const protocol::ClipboardFetch& fetch) {
            return fetcher->fetch(fetch);
        };
    }
    auto stream = make_remote_stream(
        {
            .offer = m_offer.id,
            .index = static_cast<std::uint32_t>(index),
            .size = file.size,
            .name = to_wide(name).value_or(std::wstring{}),
        },
        std::move(source)
    );
    if (!stream) {
        return E_OUTOFMEMORY;
    }
    medium = STGMEDIUM{.tymed = TYMED_ISTREAM, .pstm = stream.detach(), .pUnkForRelease = {}};
    return S_OK;
}

HRESULT RemoteData::give_format(protocol::ClipboardFormat format, STGMEDIUM& medium) {
    auto& cached = m_cache.at(static_cast<std::size_t>(format));
    if (!cached) {
        std::vector<std::byte> whole;
        for (std::uint64_t total = 1; whole.size() < total;) {
            auto data = m_fetcher->fetch({
                .request = 0,
                .offer = m_offer.id,
                .kind = protocol::FetchKind::Format,
                .index = static_cast<std::uint32_t>(format),
                .offset = whole.size(),
                .length = protocol::k_max_bulk_read,
            });
            if (!data || data->total > protocol::k_max_offered_format_size
                || (data->bytes.empty() && whole.size() < data->total)) {
                return E_FAIL;
            }
            total = data->total;
            whole.insert(whole.end(), data->bytes.begin(), data->bytes.end());
        }
        cached = std::move(whole);
    }
    // The text formats end with a zero, which was not sent.
    std::size_t zeros = 0;
    if (format == protocol::ClipboardFormat::Text) {
        zeros = sizeof(wchar_t);
    } else if (
        format == protocol::ClipboardFormat::Html || format == protocol::ClipboardFormat::Rtf
    ) {
        zeros = 1;
    }
    return give(*cached, zeros, medium);
}

} // namespace

wil::com_ptr_nothrow<IDataObject> make_remote_data(
    protocol::ClipboardOffer offer,
    std::shared_ptr<Fetcher> fetcher,
    std::shared_ptr<CopyAhead> ahead
) {
    if (offer.formats == 0 && offer.files.empty()) {
        return nullptr;
    }
    const auto data =
        Microsoft::WRL::Make<RemoteData>(std::move(offer), std::move(fetcher), std::move(ahead));
    return wil::com_ptr_nothrow<IDataObject>{data.Get()};
}

} // namespace viewport::clipboard

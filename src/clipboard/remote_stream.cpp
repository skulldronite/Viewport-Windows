#include "clipboard/remote_stream.hpp"

#include <windows.h>

#include <objidl.h>
#include <wil/com.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "clipboard/fetcher.hpp"
#include "protocol/bulk_messages.hpp"

namespace viewport::clipboard {

namespace {

class RemoteStream final : public Microsoft::WRL::RuntimeClass<
                               Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                               IStream,
                               ISequentialStream> {
public:
    RemoteStream(RemoteFile file, std::shared_ptr<Fetcher> fetcher) noexcept
        : m_file{std::move(file)}, m_fetcher{std::move(fetcher)} {}

    IFACEMETHODIMP Read(void* buffer, ULONG wanted, ULONG* read) noexcept override;
    IFACEMETHODIMP Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* now) noexcept override;
    IFACEMETHODIMP Stat(STATSTG* out, DWORD flags) noexcept override;
    IFACEMETHODIMP CopyTo(
        IStream* target, ULARGE_INTEGER bytes, ULARGE_INTEGER* read, ULARGE_INTEGER* written
    ) noexcept override;

    IFACEMETHODIMP
    Write(const void* /*data*/, ULONG /*size*/, ULONG* /*written*/) noexcept override {
        return STG_E_ACCESSDENIED;
    }
    IFACEMETHODIMP SetSize(ULARGE_INTEGER /*size*/) noexcept override { return STG_E_ACCESSDENIED; }
    IFACEMETHODIMP Commit(DWORD /*flags*/) noexcept override { return S_OK; }
    IFACEMETHODIMP Revert() noexcept override { return S_OK; }
    IFACEMETHODIMP
    LockRegion(ULARGE_INTEGER /*at*/, ULARGE_INTEGER /*size*/, DWORD /*type*/) noexcept override {
        return STG_E_INVALIDFUNCTION;
    }
    IFACEMETHODIMP
    UnlockRegion(ULARGE_INTEGER /*at*/, ULARGE_INTEGER /*size*/, DWORD /*type*/) noexcept override {
        return STG_E_INVALIDFUNCTION;
    }
    IFACEMETHODIMP Clone(IStream** /*out*/) noexcept override { return E_NOTIMPL; }

private:
    /// Makes m_piece cover m_position; false if it cannot be fetched.
    [[nodiscard]] bool fill();

    RemoteFile m_file;
    std::shared_ptr<Fetcher> m_fetcher;
    std::vector<std::byte> m_piece; ///< Read ahead, so small reads do not each cross the network.
    std::uint64_t m_piece_at = 0;
    std::uint64_t m_position = 0;
};

bool RemoteStream::fill() {
    if (m_position >= m_piece_at && m_position - m_piece_at < m_piece.size()) {
        return true;
    }
    auto data = m_fetcher->fetch({
        .request = 0,
        .offer = m_file.offer,
        .kind = protocol::FetchKind::File,
        .index = m_file.index,
        .offset = m_position,
        .length = protocol::k_max_bulk_read,
    });
    if (!data || data->total != m_file.size || data->bytes.empty()) {
        return false;
    }
    m_piece = std::move(data->bytes);
    m_piece_at = m_position;
    return true;
}

IFACEMETHODIMP RemoteStream::Read(void* buffer, ULONG wanted, ULONG* read) noexcept try {
    std::span target{static_cast<std::byte*>(buffer), wanted};
    ULONG done = 0;
    HRESULT result = S_OK;
    while (!target.empty() && m_position < m_file.size) {
        if (!fill()) {
            result = STG_E_READFAULT; // the copy fails; it does not come out short
            break;
        }
        const auto rest =
            std::span{m_piece}.subspan(static_cast<std::size_t>(m_position - m_piece_at));
        const std::size_t count = std::min(rest.size(), target.size());
        std::memcpy(target.data(), rest.data(), count);
        target = target.subspan(count);
        m_position += count;
        done += static_cast<ULONG>(count);
    }
    if (read != nullptr) {
        *read = done;
    }
    if (FAILED(result)) {
        return result;
    }
    return done == wanted ? S_OK : S_FALSE;
} catch (...) {
    return E_OUTOFMEMORY;
}

IFACEMETHODIMP
RemoteStream::Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* now) noexcept {
    std::uint64_t base = 0;
    if (origin == STREAM_SEEK_CUR) {
        base = m_position;
    } else if (origin == STREAM_SEEK_END) {
        base = m_file.size;
    } else if (origin != STREAM_SEEK_SET) {
        return STG_E_INVALIDFUNCTION;
    }
    const std::int64_t offset = move.QuadPart;
    const auto distance = static_cast<std::uint64_t>(offset < 0 ? -(offset + 1) : offset);
    if (offset < 0 && distance >= base) {
        return STG_E_INVALIDFUNCTION; // before the start
    }
    m_position = offset < 0 ? base - distance - 1 : base + distance;
    if (now != nullptr) {
        now->QuadPart = m_position;
    }
    return S_OK;
}

IFACEMETHODIMP RemoteStream::Stat(STATSTG* out, DWORD flags) noexcept {
    if (out == nullptr) {
        return STG_E_INVALIDPOINTER;
    }
    *out = {};
    out->type = STGTY_STREAM;
    out->cbSize.QuadPart = m_file.size;
    out->grfMode = STGM_READ;
    if ((flags & static_cast<DWORD>(STATFLAG_NONAME)) == 0) {
        const std::size_t bytes = (m_file.name.size() + 1) * sizeof(wchar_t);
        out->pwcsName = static_cast<wchar_t*>(CoTaskMemAlloc(bytes));
        if (out->pwcsName == nullptr) {
            return E_OUTOFMEMORY;
        }
        std::memcpy(out->pwcsName, m_file.name.c_str(), bytes);
    }
    return S_OK;
}

IFACEMETHODIMP RemoteStream::CopyTo(
    IStream* target, ULARGE_INTEGER bytes, ULARGE_INTEGER* read, ULARGE_INTEGER* written
) noexcept try {
    if (target == nullptr) {
        return STG_E_INVALIDPOINTER;
    }
    std::vector<std::byte> buffer(protocol::k_max_bulk_read);
    std::uint64_t taken = 0;
    std::uint64_t given = 0;
    HRESULT result = S_OK;
    while (SUCCEEDED(result) && taken < bytes.QuadPart) {
        const auto wanted =
            static_cast<ULONG>(std::min<std::uint64_t>(bytes.QuadPart - taken, buffer.size()));
        ULONG got = 0;
        result = Read(buffer.data(), wanted, &got);
        if (FAILED(result) || got == 0) {
            break;
        }
        taken += got;
        ULONG put = 0;
        result = target->Write(buffer.data(), got, &put);
        given += put;
    }
    if (read != nullptr) {
        read->QuadPart = taken;
    }
    if (written != nullptr) {
        written->QuadPart = given;
    }
    return FAILED(result) ? result : S_OK;
} catch (...) {
    return E_OUTOFMEMORY;
}

} // namespace

wil::com_ptr_nothrow<IStream>
make_remote_stream(RemoteFile file, std::shared_ptr<Fetcher> fetcher) {
    const auto stream = Microsoft::WRL::Make<RemoteStream>(std::move(file), std::move(fetcher));
    return wil::com_ptr_nothrow<IStream>{stream.Get()};
}

} // namespace viewport::clipboard

// The oneVPL pieces of the Intel encoder (QsvEncoder): a session on Intel hardware, and the
// encoder parameters for Viewport's low-latency settings (see video_encoder.hpp).

#pragma once

#include <vpl/mfx.h>

#include <array>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

#include "common/error.hpp"
#include "host/video/video_encoder.hpp"

namespace viewport::host {

/// "Quick Sync error -3 (unsupported)": a status code with its name, for logs and errors.
[[nodiscard]] std::string describe_status(mfxStatus status);

/// Releases a oneVPL loader.
struct LoaderDeleter {
    void operator()(mfxLoader loader) const noexcept { MFXUnload(loader); }
};
using UniqueLoader = std::unique_ptr<std::remove_pointer_t<mfxLoader>, LoaderDeleter>;

/// A oneVPL session on Intel hardware (whichever runtime the driver installed).
class VplSession {
public:
    /// Opens a hardware session through whichever Intel runtime the driver installed.
    [[nodiscard]] static Result<std::unique_ptr<VplSession>> open();

    VplSession(const VplSession&) = delete;
    VplSession& operator=(const VplSession&) = delete;
    VplSession(VplSession&&) = delete;
    VplSession& operator=(VplSession&&) = delete;
    ~VplSession() { MFXClose(m_session); }

    [[nodiscard]] mfxSession get() const noexcept { return m_session; }

    /// "Quick Sync runtime: Media SDK, API 1.35" (or "oneVPL, API 2.9"), for the log.
    [[nodiscard]] std::string runtime_description() const;

private:
    VplSession(UniqueLoader loader, mfxSession session) noexcept
        : m_loader{std::move(loader)}, m_session{session} {}

    /// Adds a filter: only runtimes whose `property` equals `value`.
    [[nodiscard]] static bool require(mfxLoader loader, const char* property, mfxU32 value);

    UniqueLoader m_loader; ///< Outlives the session (declared first, destroyed last).
    mfxSession m_session;
};

/// Encoder parameters plus the extension buffers they point to (so: not copyable).
struct QsvParameters {
    mfxVideoParam video{};
    mfxExtVideoSignalInfo signal{};
    mfxExtCodingOption option{};
    std::array<mfxExtBuffer*, 2> extensions{};

    explicit QsvParameters(const EncoderSettings& settings);

    QsvParameters(const QsvParameters&) = delete;
    QsvParameters& operator=(const QsvParameters&) = delete;
    QsvParameters(QsvParameters&&) = delete;
    QsvParameters& operator=(QsvParameters&&) = delete;
    ~QsvParameters() = default;
};

} // namespace viewport::host

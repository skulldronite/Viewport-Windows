// What video this PC can decode and encode with its graphics hardware, for the About window:
// the same questions the client and the host ask before they stream.

#pragma once

#include <string_view>

namespace viewport::about {

struct Codecs {
    bool h264 = false;
    bool h265 = false;

    bool operator==(const Codecs&) const = default;
};

struct Capabilities {
    Codecs decode;
    Codecs encode;
};

/// Asks every graphics chip. Takes a moment; a chip that cannot be asked offers nothing.
[[nodiscard]] Capabilities probe_capabilities();

/// "H.264 and H.265", one of them, or "none".
[[nodiscard]] std::string_view describe(const Codecs& codecs);

} // namespace viewport::about

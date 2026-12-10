// Opus encoding (host) and decoding (client) in Viewport's one audio format: 48 kHz stereo,
// 10 ms frames, 256 kbps constant bitrate, lowest-delay mode (see protocol/constants.hpp).
//
// Samples are 32-bit floats, interleaved left/right, nominally in -1..1. One frame is
// k_frame_values of them.

#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>

#include "common/error.hpp"
#include "protocol/constants.hpp"

struct OpusEncoder;
struct OpusDecoder;

namespace viewport::audio {

/// Floats in one 10 ms frame (both channels).
inline constexpr std::size_t k_frame_values =
    std::size_t{protocol::k_audio_frame_samples} * protocol::k_audio_channels;

class AudioEncoder {
public:
    [[nodiscard]] static Result<AudioEncoder> create();

    /// Encodes one frame (exactly k_frame_values samples). The result borrows the encoder's
    /// buffer: it is valid until the next call.
    [[nodiscard]] Result<std::span<const std::byte>> encode(std::span<const float> frame);

    /// Forgets the previous sound, before a new burst starts (the client's decoder does the
    /// same, so both start from the same state).
    void reset() noexcept;

private:
    struct Deleter {
        void operator()(OpusEncoder* encoder) const noexcept;
    };

    explicit AudioEncoder(std::unique_ptr<OpusEncoder, Deleter> encoder) noexcept
        : m_encoder{std::move(encoder)} {}

    std::unique_ptr<OpusEncoder, Deleter> m_encoder;
    std::array<std::byte, protocol::k_max_audio_frame_size> m_buffer{};
};

class AudioDecoder {
public:
    [[nodiscard]] static Result<AudioDecoder> create();

    /// Decodes one frame into `output` (exactly k_frame_values samples).
    [[nodiscard]] Status decode(std::span<const std::byte> frame, std::span<float> output);

    /// Makes up the next frame when its packet was lost (Opus loss concealment), so the sound
    /// fades smoothly instead of clicking.
    [[nodiscard]] Status conceal(std::span<float> output);

    /// Forgets the previous sound, before a new burst starts.
    void reset() noexcept;

private:
    struct Deleter {
        void operator()(OpusDecoder* decoder) const noexcept;
    };

    explicit AudioDecoder(std::unique_ptr<OpusDecoder, Deleter> decoder) noexcept
        : m_decoder{std::move(decoder)} {}

    std::unique_ptr<OpusDecoder, Deleter> m_decoder;
};

} // namespace viewport::audio

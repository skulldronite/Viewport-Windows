#include "audio/opus_codec.hpp"

#include <opus.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <utility>

#include "common/error.hpp"
#include "protocol/constants.hpp"

namespace viewport::audio {

namespace {

constexpr auto k_sample_rate = static_cast<opus_int32>(protocol::k_audio_sample_rate);
constexpr int k_channels = protocol::k_audio_channels;
constexpr int k_frame_samples = protocol::k_audio_frame_samples;
constexpr int k_complexity = 10; // highest quality; 10 ms of stereo costs well under 1 ms

[[nodiscard]] Error opus_error(std::string_view context, int code) {
    return Error{
        ErrorKind::Internal, std::format("{} failed: {}", context, opus_strerror(code)), code
    };
}

} // namespace

void AudioEncoder::Deleter::operator()(OpusEncoder* encoder) const noexcept {
    opus_encoder_destroy(encoder);
}

void AudioDecoder::Deleter::operator()(OpusDecoder* decoder) const noexcept {
    opus_decoder_destroy(decoder);
}

Result<AudioEncoder> AudioEncoder::create() {
    int code = OPUS_OK;
    std::unique_ptr<OpusEncoder, Deleter> encoder{
        opus_encoder_create(k_sample_rate, k_channels, OPUS_APPLICATION_RESTRICTED_LOWDELAY, &code)
    };
    if (code != OPUS_OK || !encoder) {
        return std::unexpected{opus_error("opus_encoder_create", code)};
    }
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,hicpp-vararg): Opus' control interface.
    const std::array results{
        opus_encoder_ctl(
            encoder.get(), OPUS_SET_BITRATE(static_cast<opus_int32>(protocol::k_audio_bitrate_bps))
        ),
        opus_encoder_ctl(encoder.get(), OPUS_SET_VBR(0)),
        opus_encoder_ctl(encoder.get(), OPUS_SET_COMPLEXITY(k_complexity)),
        opus_encoder_ctl(encoder.get(), OPUS_SET_SIGNAL(OPUS_SIGNAL_MUSIC)),
    };
    // NOLINTEND(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
    const auto failed = std::ranges::find_if(results, [](int result) { return result != OPUS_OK; });
    if (failed != results.end()) {
        return std::unexpected{opus_error("opus_encoder_ctl", *failed)};
    }
    return AudioEncoder{std::move(encoder)};
}

Result<std::span<const std::byte>> AudioEncoder::encode(std::span<const float> frame) {
    if (frame.size() != k_frame_values) {
        return make_unexpected(ErrorKind::InvalidArgument, "audio frame has the wrong length");
    }
    const opus_int32 size = opus_encode_float(
        m_encoder.get(),
        frame.data(),
        k_frame_samples,
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): Opus writes bytes.
        reinterpret_cast<unsigned char*>(m_buffer.data()),
        static_cast<opus_int32>(m_buffer.size())
    );
    if (size <= 0) {
        return std::unexpected{opus_error("opus_encode_float", size)};
    }
    return std::span<const std::byte>{m_buffer}.first(static_cast<std::size_t>(size));
}

void AudioEncoder::reset() noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): Opus' control interface.
    opus_encoder_ctl(m_encoder.get(), OPUS_RESET_STATE);
}

Result<AudioDecoder> AudioDecoder::create() {
    int code = OPUS_OK;
    std::unique_ptr<OpusDecoder, Deleter> decoder{
        opus_decoder_create(k_sample_rate, k_channels, &code)
    };
    if (code != OPUS_OK || !decoder) {
        return std::unexpected{opus_error("opus_decoder_create", code)};
    }
    return AudioDecoder{std::move(decoder)};
}

Status AudioDecoder::decode(std::span<const std::byte> frame, std::span<float> output) {
    if (output.size() != k_frame_values || frame.empty()) {
        return make_unexpected(ErrorKind::InvalidArgument, "audio frame has the wrong length");
    }
    const int samples = opus_decode_float(
        m_decoder.get(),
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): Opus reads bytes.
        reinterpret_cast<const unsigned char*>(frame.data()),
        static_cast<opus_int32>(frame.size()),
        output.data(),
        k_frame_samples,
        0
    );
    if (samples != k_frame_samples) {
        return std::unexpected{opus_error("opus_decode_float", samples < 0 ? samples : 0)};
    }
    return {};
}

Status AudioDecoder::conceal(std::span<float> output) {
    if (output.size() != k_frame_values) {
        return make_unexpected(ErrorKind::InvalidArgument, "audio frame has the wrong length");
    }
    const int samples =
        opus_decode_float(m_decoder.get(), nullptr, 0, output.data(), k_frame_samples, 0);
    if (samples != k_frame_samples) {
        return std::unexpected{opus_error("opus_decode_float", samples < 0 ? samples : 0)};
    }
    return {};
}

void AudioDecoder::reset() noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): Opus' control interface.
    opus_decoder_ctl(m_decoder.get(), OPUS_RESET_STATE);
}

} // namespace viewport::audio

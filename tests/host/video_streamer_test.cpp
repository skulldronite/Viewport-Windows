// GPU test: runs the real capture -> convert -> encode loop against the live desktop.
// Skips itself if the primary monitor's chip cannot encode HEVC.

#include "host/video/video_streamer.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <span>
#include <vector>

#include "host/broker/stream_config.hpp"
#include "host/video/encoder_choice.hpp"
#include "host/video/gpu_device.hpp"
#include "protocol/control_messages.hpp"
#include "protocol/video_framing.hpp"

namespace viewport::host {
namespace {

using namespace std::chrono_literals;

/// Collects frames from the streamer thread.
class FrameLog {
public:
    void add(const protocol::FrameInfo& info, std::span<const std::byte> data) {
        {
            const std::scoped_lock lock{m_mutex};
            m_frames.push_back(info);
            m_sizes.push_back(data.size());
        }
        m_changed.notify_all();
    }

    /// Waits until at least `count` frames have arrived.
    [[nodiscard]] bool wait_for(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock{m_mutex};
        return m_changed.wait_for(lock, timeout, [&] { return m_frames.size() >= count; });
    }

    [[nodiscard]] std::vector<protocol::FrameInfo> frames() {
        const std::scoped_lock lock{m_mutex};
        return m_frames;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::vector<protocol::FrameInfo> m_frames;
    std::vector<std::size_t> m_sizes;
};

TEST(VideoStreamerTest, StreamsTheDesktopStartingWithAKeyframe) {
    const auto gpu = create_device_for_primary_output();
    if (!gpu || !probe_encoder(*gpu).support.hevc) {
        GTEST_SKIP() << "the primary chip has no HEVC encoder";
    }
    const protocol::StreamRequest request{
        .preference = protocol::CodecPreference::Hevc,
        .decodes_h264 = true,
        .decodes_hevc = true,
        .width = 1280,
        .height = 720,
        .frame_rate = 60,
        .bitrate_kbps = 10'000,
    };
    constexpr SourceSize k_desktop{.width = 2560, .height = 1440};
    FrameLog log;
    auto streamer = VideoStreamer::start(request, k_desktop, [&log](const auto& info, auto data) {
        log.add(info, data);
    });
    ASSERT_TRUE(streamer.has_value()) << streamer.error().describe();
    // The chip offers HEVC, so the client's preference is met; 2560 x 1440 fits 1280 x 720.
    EXPECT_EQ((*streamer)->stream().codec, protocol::Codec::Hevc);
    EXPECT_EQ((*streamer)->stream().width, 1280);
    EXPECT_EQ((*streamer)->stream().height, 720);

    ASSERT_TRUE(log.wait_for(1, 3s));
    const auto first = log.frames().front();
    EXPECT_TRUE(first.keyframe);
    EXPECT_EQ(first.frame_number, 0U);
    EXPECT_GT(first.capture_time_us, 0U);

    // Even with an unchanged desktop, a keyframe request produces a keyframe promptly.
    const std::size_t before = log.frames().size();
    (*streamer)->request_keyframe();
    ASSERT_TRUE(log.wait_for(before + 1, 2s));
    bool keyframe_after_request = false;
    const auto frames = log.frames();
    for (std::size_t index = before; index < frames.size(); ++index) {
        keyframe_after_request = keyframe_after_request || frames.at(index).keyframe;
    }
    EXPECT_TRUE(keyframe_after_request);

    for (std::size_t index = 1; index < frames.size(); ++index) {
        EXPECT_EQ(frames.at(index).frame_number, frames.at(index - 1).frame_number + 1);
    }
}

} // namespace
} // namespace viewport::host

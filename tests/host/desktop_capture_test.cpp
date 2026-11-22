// GPU tests: they need a real display and graphics adapter, so they skip themselves when the
// desktop cannot be captured (e.g. on a headless build machine).

#include <windows.h>

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <utility>

#include "host/video/desktop_duplicator.hpp"
#include "host/video/gpu_device.hpp"

namespace viewport::host {
namespace {

using namespace std::chrono_literals;

TEST(DesktopCaptureTest, CapturesThePrimaryMonitorAtItsNativeSize) {
    auto gpu = create_device_for_primary_output();
    if (!gpu) {
        GTEST_SKIP() << "no capturable display: " << gpu.error().describe();
    }
    auto duplicator = DesktopDuplicator::create(*gpu);
    if (!duplicator) {
        GTEST_SKIP() << "desktop duplication unavailable: " << duplicator.error().describe();
    }

    EXPECT_EQ(duplicator->size().width, GetSystemMetrics(SM_CXSCREEN));
    EXPECT_EQ(duplicator->size().height, GetSystemMetrics(SM_CYSCREEN));

    // The first acquire after starting duplication delivers the current desktop at once.
    std::optional<bool> captured;
    for (int attempt = 0; attempt < 5 && captured != true; ++attempt) {
        auto result = duplicator->acquire(500ms);
        ASSERT_TRUE(result.has_value()) << result.error().describe();
        captured = *result;
    }
    EXPECT_EQ(captured, true);
    EXPECT_NE(duplicator->image(), nullptr);
}

} // namespace
} // namespace viewport::host

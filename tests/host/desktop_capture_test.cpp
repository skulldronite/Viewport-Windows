// GPU tests: they need a real display and graphics adapter, so they skip themselves when the
// desktop cannot be captured (e.g. on a headless build machine).

#include <windows.h>

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <utility>

#include "host/video/desktop_duplicator.hpp"
#include "host/video/gpu_device.hpp"
#include "host/video/rotation.hpp"

namespace viewport::host {
namespace {

using namespace std::chrono_literals;

TEST(DesktopCaptureTest, CapturesThePrimaryMonitorAtItsNativeSize) {
    // Like the host's manifest: without it a scaled monitor reports a smaller desktop. Fails
    // harmlessly if this process has already been made aware.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto gpu = create_device_for_primary_output();
    if (!gpu) {
        GTEST_SKIP() << "no capturable display: " << gpu.error().describe();
    }
    auto duplicator = DesktopDuplicator::create(*gpu);
    if (!duplicator) {
        GTEST_SKIP() << "desktop duplication unavailable: " << duplicator.error().describe();
    }

    // size() is the image as delivered: a turned panel's is the desktop turned.
    const SourceSize desktop = desktop_size(duplicator->size(), duplicator->rotation());
    EXPECT_EQ(desktop.width, GetSystemMetrics(SM_CXSCREEN));
    EXPECT_EQ(desktop.height, GetSystemMetrics(SM_CYSCREEN));

    // The current desktop arrives promptly after duplication starts, though frames that only
    // move the mouse pointer (no new image) may come first: wait by time, not by attempts.
    std::optional<bool> captured;
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (captured != true && std::chrono::steady_clock::now() < deadline) {
        auto result = duplicator->acquire(500ms);
        ASSERT_TRUE(result.has_value()) << result.error().describe();
        captured = *result;
    }
    EXPECT_EQ(captured, true);
    EXPECT_NE(duplicator->image(), nullptr);
}

} // namespace
} // namespace viewport::host

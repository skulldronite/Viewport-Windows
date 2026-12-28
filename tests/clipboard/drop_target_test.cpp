#include "clipboard/drop_target.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <ole2.h>
#include <shlobj.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <filesystem>
#include <vector>

#include "offer_fixture.hpp"

namespace viewport::clipboard {
namespace {

/// Uses the clipboard to get the data object a drag of these files would carry.
class DropTargetTest : public OfferTest {
protected:
    void SetUp() override {
        OfferTest::SetUp();
        ASSERT_TRUE(SUCCEEDED(OleInitialize(nullptr)));
        m_target = make_drop_target([this](auto files, POINT screen) {
            m_files = std::move(files);
            m_point = screen;
        });
    }
    void TearDown() override {
        m_target.reset();
        OleUninitialize();
        OfferTest::TearDown();
    }

    /// Drags and drops what is on the clipboard; the effect the target answered with.
    [[nodiscard]] DWORD drop(DWORD allowed) {
        wil::com_ptr_nothrow<IDataObject> data;
        EXPECT_TRUE(SUCCEEDED(OleGetClipboard(&data)));
        DWORD effect = allowed;
        EXPECT_EQ(m_target->DragEnter(data.get(), 0, {.x = 3, .y = 4}, &effect), S_OK);
        effect = allowed;
        EXPECT_EQ(m_target->Drop(data.get(), 0, {.x = 3, .y = 4}, &effect), S_OK);
        return effect;
    }

    wil::com_ptr_nothrow<IDropTarget> m_target;
    std::vector<std::filesystem::path> m_files;
    POINT m_point{};
};

TEST_F(DropTargetTest, TakesDroppedFilesAsACopy) {
    const auto file = write_file(L"a.txt", "a");
    copy_files({file, m_folder});

    EXPECT_EQ(drop(DROPEFFECT_COPY | DROPEFFECT_MOVE), DWORD{DROPEFFECT_COPY});

    EXPECT_EQ(m_files, (std::vector{file, m_folder}));
    EXPECT_EQ(m_point.x, 3);
    EXPECT_EQ(m_point.y, 4);
}

TEST_F(DropTargetTest, RefusesWhatIsNotFiles) {
    copy_text(L"just text");

    EXPECT_EQ(drop(DROPEFFECT_COPY), DWORD{DROPEFFECT_NONE});
    EXPECT_TRUE(m_files.empty());
}

TEST_F(DropTargetTest, NeverMoves) {
    copy_files({write_file(L"a.txt", "a")});

    EXPECT_EQ(drop(DROPEFFECT_MOVE), DWORD{DROPEFFECT_NONE});
    EXPECT_TRUE(m_files.empty());
}

} // namespace
} // namespace viewport::clipboard

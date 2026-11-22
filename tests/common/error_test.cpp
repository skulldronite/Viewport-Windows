#include "common/error.hpp"

#include <windows.h>

#include <gtest/gtest.h>

#include <string>

namespace viewport {
namespace {

TEST(ErrorTest, StoresKindMessageAndCode) {
    const Error error{ErrorKind::Protocol, "bad header", 7};
    EXPECT_EQ(error.kind(), ErrorKind::Protocol);
    EXPECT_EQ(error.message(), "bad header");
    EXPECT_EQ(error.native_code(), 7);
}

TEST(ErrorTest, DescribeWithoutCodeIsJustTheMessage) {
    EXPECT_EQ(Error(ErrorKind::Timeout, "no reply").describe(), "no reply");
}

TEST(ErrorTest, DescribeAppendsGenericCode) {
    EXPECT_EQ(Error(ErrorKind::Protocol, "bad type", 42).describe(), "bad type (code 42)");
}

TEST(ErrorTest, Win32ErrorIncludesContextAndCode) {
    const Error error = win32_error("CreateFileW", ERROR_ACCESS_DENIED);
    EXPECT_EQ(error.kind(), ErrorKind::Win32);
    EXPECT_EQ(error.native_code(), ERROR_ACCESS_DENIED);
    EXPECT_TRUE(error.message().starts_with("CreateFileW failed: ")) << error.message();
    EXPECT_TRUE(error.describe().ends_with("(Win32 error 5)")) << error.describe();
}

TEST(ErrorTest, LastWin32ErrorReadsTheThreadErrorCode) {
    SetLastError(ERROR_FILE_NOT_FOUND);
    EXPECT_EQ(last_win32_error("OpenThing").native_code(), ERROR_FILE_NOT_FOUND);
}

TEST(ErrorTest, HResultIsDescribedInHex) {
    const Error error = hresult_error("D3D11CreateDevice", E_INVALIDARG);
    EXPECT_EQ(error.kind(), ErrorKind::HResult);
    EXPECT_EQ(error.native_code(), E_INVALIDARG);
    EXPECT_TRUE(error.describe().ends_with("(HRESULT 0x80070057)")) << error.describe();
}

TEST(ErrorTest, SystemMessageHasNoTrailingPunctuation) {
    const std::string message = system_message(ERROR_ACCESS_DENIED);
    ASSERT_FALSE(message.empty());
    EXPECT_NE(message.back(), '.');
    EXPECT_NE(message.back(), '\n');
    EXPECT_NE(message.back(), ' ');
}

TEST(ErrorTest, UnknownCodeFallsBackToGenericText) {
    EXPECT_EQ(system_message(0xDEADBEEF), "Unknown error");
}

TEST(ErrorTest, MakeUnexpectedCarriesTheError) {
    const Result<int> result = make_unexpected(ErrorKind::Closed, "peer left");
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().kind(), ErrorKind::Closed);
    EXPECT_EQ(result.error().message(), "peer left");
}

TEST(ErrorTest, EveryKindHasAName) {
    for (const ErrorKind kind : {
             ErrorKind::Internal,
             ErrorKind::InvalidArgument,
             ErrorKind::Win32,
             ErrorKind::HResult,
             ErrorKind::Protocol,
             ErrorKind::Authentication,
             ErrorKind::Unsupported,
             ErrorKind::Timeout,
             ErrorKind::Closed,
         }) {
        EXPECT_NE(to_string(kind), "unknown error kind");
    }
}

} // namespace
} // namespace viewport

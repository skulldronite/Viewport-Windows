#include "host/ipc/pipe.hpp"

#include <windows.h>

#include <aclapi.h>
#include <sddl.h>

#include <gtest/gtest.h>

#include <wil/resource.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "host/ipc/peer.hpp"

namespace viewport::host::ipc {
namespace {

using namespace std::chrono_literals;

struct Ends {
    std::unique_ptr<PipeConnection> server;
    std::unique_ptr<PipeConnection> client;
};

/// A connected pair; both ends are this process.
[[nodiscard]] Ends connected_pair() {
    const auto name = random_pipe_name();
    EXPECT_TRUE(name.has_value());
    auto server = PipeServer::create(*name, PipeAccess::CurrentUser);
    EXPECT_TRUE(server.has_value()) << server.error().describe();
    auto client = connect_pipe(*name);
    EXPECT_TRUE(client.has_value()) << client.error().describe();
    auto accepted = server->accept(5s);
    EXPECT_TRUE(accepted.has_value()) << accepted.error().describe();
    return Ends{.server = std::move(*accepted), .client = std::move(*client)};
}

TEST(AgentPipeTest, NamesAreNotRepeated) {
    const auto first = random_pipe_name();
    const auto second = random_pipe_name();
    ASSERT_TRUE(first && second);
    EXPECT_NE(*first, *second);
}

TEST(AgentPipeTest, CarriesWholeMessagesBothWays) {
    const Ends ends = connected_pair();
    // Larger than the pipe's buffers, so it takes several reads and writes.
    const std::vector<std::byte> large(std::size_t{3} * 1024 * 1024, std::byte{0x33});
    const std::vector<std::byte> little{std::byte{1}, std::byte{2}};
    const std::jthread sender{[&] {
        EXPECT_TRUE(ends.server->send(large).has_value());
        EXPECT_TRUE(ends.server->send(little).has_value());
    }};
    std::vector<std::byte> received;
    ASSERT_TRUE(ends.client->receive(received).has_value());
    EXPECT_EQ(received, large);
    ASSERT_TRUE(ends.client->receive(received).has_value());
    EXPECT_EQ(received, little);

    ASSERT_TRUE(ends.client->send(little).has_value());
    ASSERT_TRUE(ends.server->receive(received).has_value());
    EXPECT_EQ(received, little);
}

TEST(AgentPipeTest, SendingWorksWhileTheSameEndWaitsToReceive) {
    const Ends ends = connected_pair();
    auto waiting = std::async(std::launch::async, [&] {
        std::vector<std::byte> received;
        return ends.client->receive(received).has_value();
    });
    std::this_thread::sleep_for(50ms);
    const std::vector<std::byte> message{std::byte{9}};
    ASSERT_TRUE(ends.client->send(message).has_value());
    std::vector<std::byte> received;
    ASSERT_TRUE(ends.server->receive(received).has_value());
    ASSERT_TRUE(ends.server->send(message).has_value());
    EXPECT_TRUE(waiting.get());
}

TEST(AgentPipeTest, CloseWakesAWaitingReceiver) {
    const Ends ends = connected_pair();
    auto waiting = std::async(std::launch::async, [&] {
        std::vector<std::byte> received;
        return ends.client->receive(received);
    });
    std::this_thread::sleep_for(50ms);
    ends.client->close();
    const auto result = waiting.get();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().kind(), ErrorKind::Closed);
}

TEST(AgentPipeTest, ThePeerGoingAwayEndsTheConnection) {
    Ends ends = connected_pair();
    ends.server.reset();
    std::vector<std::byte> received;
    const auto result = ends.client->receive(received);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().kind(), ErrorKind::Closed);
}

TEST(AgentPipeTest, RefusesAnEmptyMessage) {
    const Ends ends = connected_pair();
    const auto sent = ends.client->send({});
    ASSERT_FALSE(sent.has_value());
    EXPECT_EQ(sent.error().kind(), ErrorKind::InvalidArgument);
}

TEST(AgentPipeTest, ANameCannotBeTakenTwice) {
    const auto name = random_pipe_name();
    ASSERT_TRUE(name.has_value());
    const auto first = PipeServer::create(*name, PipeAccess::CurrentUser);
    ASSERT_TRUE(first.has_value());
    EXPECT_FALSE(PipeServer::create(*name, PipeAccess::CurrentUser).has_value());
}

TEST(AgentPipeTest, WaitingForNoClientTimesOutOrIsCancelled) {
    const auto name = random_pipe_name();
    ASSERT_TRUE(name.has_value());
    auto server = PipeServer::create(*name, PipeAccess::CurrentUser);
    ASSERT_TRUE(server.has_value());
    const auto late = server->accept(10ms);
    ASSERT_FALSE(late.has_value());
    EXPECT_EQ(late.error().kind(), ErrorKind::Timeout);

    wil::unique_event_nothrow cancel;
    ASSERT_TRUE(SUCCEEDED(cancel.create(wil::EventOptions::ManualReset)));
    cancel.SetEvent();
    const auto cancelled = server->accept(5s, cancel.get());
    ASSERT_FALSE(cancelled.has_value());
    EXPECT_EQ(cancelled.error().kind(), ErrorKind::Closed);
}

TEST(AgentPipeTest, TheAdministratorsPipeGrantsOnlySystemAndAdministrators) {
    const auto name = random_pipe_name();
    ASSERT_TRUE(name.has_value());
    const auto server = PipeServer::create(*name, PipeAccess::CurrentUser);
    ASSERT_TRUE(server.has_value());
    const auto client = connect_pipe(*name);
    ASSERT_TRUE(client.has_value());

    wil::unique_hlocal_security_descriptor descriptor;
    ASSERT_EQ(
        GetSecurityInfo(
            (*client)->handle(),
            SE_KERNEL_OBJECT,
            DACL_SECURITY_INFORMATION,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            &descriptor
        ),
        static_cast<DWORD>(ERROR_SUCCESS)
    );
    wil::unique_hlocal_string text;
    ASSERT_NE(
        ConvertSecurityDescriptorToStringSecurityDescriptorW(
            descriptor.get(), SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &text, nullptr
        ),
        FALSE
    );
    const std::wstring dacl{text.get()};
    EXPECT_TRUE(dacl.starts_with(L"D:P")) << "nothing may be inherited";
    EXPECT_NE(dacl.find(L";;;SY)"), std::wstring::npos);
    EXPECT_NE(dacl.find(L";;;BA)"), std::wstring::npos);
    EXPECT_EQ(dacl.find(L";;;WD)"), std::wstring::npos) << "not Everyone";
}

TEST(AgentPeerTest, AcceptsOnlyTheExpectedProcess) {
    const Ends ends = connected_pair();
    const DWORD self = GetCurrentProcessId();
    const auto image = process_image(self);
    ASSERT_TRUE(image.has_value());
    for (const auto role : {PeerRole::Client, PeerRole::Server}) {
        const PipeConnection& holder = role == PeerRole::Client ? *ends.server : *ends.client;
        EXPECT_TRUE(verify_peer(holder, role, {.process_id = self, .image = *image}).has_value());
        const auto wrong_process = verify_peer(holder, role, {.process_id = self + 4, .image = {}});
        ASSERT_FALSE(wrong_process.has_value());
        EXPECT_EQ(wrong_process.error().kind(), ErrorKind::Authentication);
        const auto wrong_program = verify_peer(
            holder, role, {.process_id = {}, .image = image->parent_path() / L"another.exe"}
        );
        EXPECT_FALSE(wrong_program.has_value());
        EXPECT_FALSE(verify_peer(holder, role, {}).has_value());
    }
}

} // namespace
} // namespace viewport::host::ipc

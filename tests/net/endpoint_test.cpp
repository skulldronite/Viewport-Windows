#include "net/endpoint.hpp"

#include <gtest/gtest.h>

#include <string_view>

#include "net/winsock.hpp"

namespace viewport::net {
namespace {

TEST(EndpointTest, ParsesDottedDecimal) {
    const auto address = parse_ipv4("192.168.1.20");
    ASSERT_TRUE(address.has_value());
    EXPECT_EQ(*address, (Ipv4Address{.octets = {192, 168, 1, 20}}));
    EXPECT_EQ(parse_ipv4("  10.0.0.1 "), (Ipv4Address{.octets = {10, 0, 0, 1}}));
    EXPECT_EQ(parse_ipv4("0.0.0.0"), (Ipv4Address{.octets = {0, 0, 0, 0}}));
    EXPECT_EQ(parse_ipv4("255.255.255.255"), (Ipv4Address{.octets = {255, 255, 255, 255}}));
}

TEST(EndpointTest, RejectsMalformedAddresses) {
    for (const std::string_view text : {
             "",
             "192.168.1",
             "192.168.1.20.5",
             "192.168.1.256",
             "192.168.01.20",
             "192.168..20",
             "192.168.1.",
             ".192.168.1",
             "192.168.1.x",
             "192. 168.1.20",
             "1234.1.1.1",
             "-1.2.3.4",
             "localhost",
         }) {
        EXPECT_FALSE(parse_ipv4(text).has_value()) << text;
    }
}

TEST(EndpointTest, FormatsAddressesAndEndpoints) {
    const Ipv4Address address{.octets = {192, 168, 0, 7}};
    EXPECT_EQ(to_string(address), "192.168.0.7");
    EXPECT_EQ(to_string(Endpoint{.address = address, .port = 45710}), "192.168.0.7:45710");
}

TEST(EndpointTest, LoopbackIsRecognised) {
    EXPECT_TRUE(Ipv4Address::loopback().is_loopback());
    EXPECT_TRUE(parse_ipv4("127.5.5.5")->is_loopback());
    EXPECT_FALSE(parse_ipv4("192.168.1.1")->is_loopback());
}

TEST(EndpointTest, LocalAddressesExcludeLoopback) {
    const auto winsock = WinsockSession::start();
    ASSERT_TRUE(winsock.has_value()) << winsock.error().describe();
    const auto addresses = local_ipv4_addresses();
    ASSERT_TRUE(addresses.has_value()) << addresses.error().describe();
    for (const auto& local : *addresses) {
        EXPECT_FALSE(local.address.is_loopback()) << to_string(local.address);
        EXPECT_FALSE(local.adapter_name.empty());
    }
}

} // namespace
} // namespace viewport::net

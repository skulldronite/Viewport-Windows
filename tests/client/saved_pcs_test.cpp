#include "client/saved_pcs.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

#include "client/settings.hpp"
#include "protocol/control_messages.hpp"

namespace viewport::client {
namespace {

[[nodiscard]] SavedPc pc(const std::string& address, const std::string& name) {
    return SavedPc{.address = address, .name = name};
}

TEST(SavedPcsTest, TheLastUsedComesFirstAndNeverTwice) {
    std::vector<SavedPc> pcs;
    remember_pc(pcs, pc("192.168.1.10", "OFFICE"));
    remember_pc(pcs, pc("192.168.1.11", "DEN"));
    remember_pc(pcs, pc("192.168.1.10", "OFFICE"));
    EXPECT_EQ(pcs, (std::vector{pc("192.168.1.10", "OFFICE"), pc("192.168.1.11", "DEN")}));
}

TEST(SavedPcsTest, APcWhoseAddressChangedReplacesItsOldEntry) {
    std::vector<SavedPc> pcs{pc("192.168.1.10", "OFFICE")};
    remember_pc(pcs, pc("192.168.1.77", "OFFICE"));
    EXPECT_EQ(pcs, std::vector{pc("192.168.1.77", "OFFICE")});
    remember_pc(pcs, pc("192.168.1.78", ""));
    remember_pc(pcs, pc("192.168.1.79", "")); // unnamed PCs are told apart by address
    EXPECT_EQ(pcs.size(), 3U);
}

TEST(SavedPcsTest, TheListIsLimited) {
    std::vector<SavedPc> pcs;
    for (std::size_t index = 0; index < k_max_saved_pcs + 3; ++index) {
        remember_pc(pcs, pc("10.0.0." + std::to_string(index), ""));
    }
    ASSERT_EQ(pcs.size(), k_max_saved_pcs);
    EXPECT_EQ(pcs.front().address, "10.0.0.12");
}

TEST(SavedPcsTest, ANameFromTheNetworkCannotAddLines) {
    ClientSettings settings;
    remember_pc(settings.pcs, pc("192.168.1.10", "EVIL\r\nkeep_awake=0\x01"));
    EXPECT_EQ(settings.pcs.front().name, "EVILkeep_awake=0");
    EXPECT_TRUE(parse_settings(format_settings(settings)).keep_awake);

    remember_pc(settings.pcs, pc("192.168.1.11", std::string(1000, 'x')));
    EXPECT_EQ(settings.pcs.front().name.size(), protocol::k_max_computer_name_bytes);
}

TEST(SavedPcsTest, EntriesCanBeRemoved) {
    std::vector<SavedPc> pcs{pc("192.168.1.10", "OFFICE")};
    EXPECT_FALSE(forget_pc(pcs, "192.168.1.11"));
    EXPECT_TRUE(forget_pc(pcs, "192.168.1.10"));
    EXPECT_TRUE(pcs.empty());
}

TEST(SavedPcsTest, TheAddressIsFoundInAListedOrATypedEntry) {
    EXPECT_EQ(pc_label(pc("192.168.1.10", "OFFICE")), "OFFICE  (192.168.1.10)");
    EXPECT_EQ(pc_label(pc("192.168.1.10", "")), "192.168.1.10");
    EXPECT_EQ(address_in("OFFICE  (192.168.1.10)"), "192.168.1.10");
    EXPECT_EQ(address_in("My (old) PC  (10.0.0.1)"), "10.0.0.1");
    EXPECT_EQ(address_in("  192.168.1.10 "), "192.168.1.10");
    EXPECT_EQ(address_in("   "), "");
}

TEST(SavedPcsTest, TheSettingsFileKeepsThemInOrder) {
    const ClientSettings settings{
        .pcs = {pc("192.168.1.11", "LIVING ROOM PC"), pc("192.168.1.10", "")},
    };
    EXPECT_EQ(parse_settings(format_settings(settings)), settings);
    EXPECT_TRUE(parse_settings("pc=not-an-address X\npc=\n").pcs.empty());
}

} // namespace
} // namespace viewport::client

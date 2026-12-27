#include "host/broker/firewall.hpp"

#include <windows.h>

#include <netfw.h>
#include <oleauto.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include "common/error.hpp"
#include "common/log.hpp"

namespace viewport::host {

namespace {

struct RuleSpec {
    std::wstring_view name;
    NET_FW_IP_PROTOCOL protocol;
};

constexpr std::array k_rules{
    RuleSpec{.name = L"Viewport Host (TCP)", .protocol = NET_FW_IP_PROTOCOL_TCP},
    RuleSpec{.name = L"Viewport Host (UDP)", .protocol = NET_FW_IP_PROTOCOL_UDP},
};
constexpr std::wstring_view k_grouping = L"Viewport";
constexpr std::wstring_view k_description =
    L"Temporary rule added by Viewport Host while it runs; removed when it closes.";
constexpr std::wstring_view k_remote_addresses = L"LocalSubnet";
/// Safety bound when removing duplicate rules that share a name.
constexpr int k_max_duplicate_rules = 16;

[[nodiscard]] Result<wil::unique_bstr> bstr(std::wstring_view text) {
    wil::unique_bstr value{SysAllocStringLen(text.data(), static_cast<UINT>(text.size()))};
    if (!value) {
        return make_unexpected(ErrorKind::Internal, "out of memory allocating a BSTR");
    }
    return value;
}

[[nodiscard]] Result<wil::com_ptr_nothrow<INetFwRules>> firewall_rules() {
    wil::com_ptr_nothrow<INetFwPolicy2> policy;
    HRESULT result = CoCreateInstance(
        __uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(policy.put())
    );
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Opening Windows Firewall", result)};
    }
    wil::com_ptr_nothrow<INetFwRules> rules;
    result = policy->get_Rules(rules.put());
    if (FAILED(result)) {
        return std::unexpected{hresult_error("Reading the firewall rules", result)};
    }
    return rules;
}

/// Removes every rule called `name`. Removing a rule that does not exist is not an error.
[[nodiscard]] Status remove_named(INetFwRules& rules, std::wstring_view name) {
    auto value = bstr(name);
    if (!value) {
        return std::unexpected{std::move(value.error())};
    }
    for (int round = 0; round < k_max_duplicate_rules; ++round) {
        wil::com_ptr_nothrow<INetFwRule> existing;
        if (FAILED(rules.Item(value->get(), existing.put()))) {
            return {}; // none left
        }
        if (const HRESULT result = rules.Remove(value->get()); FAILED(result)) {
            return std::unexpected{hresult_error("Removing a firewall rule", result)};
        }
    }
    return {};
}

/// Sets one BSTR property, e.g. put_Name.
template <typename Setter>
[[nodiscard]] Status put_text(Setter setter, std::wstring_view text, std::string_view what) {
    auto value = bstr(text);
    if (!value) {
        return std::unexpected{std::move(value.error())};
    }
    if (const HRESULT result = setter(value->get()); FAILED(result)) {
        return std::unexpected{hresult_error(what, result)};
    }
    return {};
}

[[nodiscard]] Status add_rule(
    INetFwRules& rules,
    const RuleSpec& spec,
    const std::filesystem::path& program,
    std::uint16_t port
) {
    wil::com_ptr_nothrow<INetFwRule> rule;
    const HRESULT created = CoCreateInstance(
        __uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(rule.put())
    );
    if (FAILED(created)) {
        return std::unexpected{hresult_error("Creating a firewall rule", created)};
    }

    // The protocol must be set before the ports, or put_LocalPorts is rejected.
    if (const HRESULT result = rule->put_Protocol(spec.protocol); FAILED(result)) {
        return std::unexpected{hresult_error("Setting the rule's protocol", result)};
    }
    const std::wstring port_text = std::to_wstring(port);
    const std::array texts{
        put_text([&](BSTR v) { return rule->put_Name(v); }, spec.name, "Naming the rule"),
        put_text(
            [&](BSTR v) { return rule->put_Description(v); }, k_description, "Describing the rule"
        ),
        put_text([&](BSTR v) { return rule->put_Grouping(v); }, k_grouping, "Grouping the rule"),
        put_text(
            [&](BSTR v) { return rule->put_ApplicationName(v); },
            program.native(),
            "Setting the program"
        ),
        put_text([&](BSTR v) { return rule->put_LocalPorts(v); }, port_text, "Setting the port"),
        put_text(
            [&](BSTR v) { return rule->put_RemoteAddresses(v); },
            k_remote_addresses,
            "Limiting to the LAN"
        ),
    };
    const auto unset =
        std::ranges::find_if(texts, [](const auto& status) { return !status.has_value(); });
    if (unset != texts.end()) {
        return *unset;
    }

    const std::array settings{
        rule->put_Direction(NET_FW_RULE_DIR_IN),
        rule->put_Action(NET_FW_ACTION_ALLOW),
        rule->put_Profiles(NET_FW_PROFILE2_ALL),
        rule->put_Enabled(VARIANT_TRUE),
    };
    const auto refused =
        std::ranges::find_if(settings, [](HRESULT result) { return FAILED(result); });
    if (refused != settings.end()) {
        return std::unexpected{hresult_error("Configuring the firewall rule", *refused)};
    }
    if (const HRESULT result = rules.Add(rule.get()); FAILED(result)) {
        return std::unexpected{hresult_error("Adding the firewall rule", result)};
    }
    return {};
}

} // namespace

Result<FirewallRule> FirewallRule::add(const std::filesystem::path& program, std::uint16_t port) {
    auto rules = firewall_rules();
    if (!rules) {
        return std::unexpected{std::move(rules.error())};
    }
    for (const auto& spec : k_rules) {
        if (auto removed = remove_named(**rules, spec.name); !removed) {
            return std::unexpected{std::move(removed.error())};
        }
    }

    FirewallRule rule;
    rule.m_active = true; // from here on, the destructor cleans up even a partial add
    for (const auto& spec : k_rules) {
        if (auto added = add_rule(**rules, spec, program, port); !added) {
            return std::unexpected{std::move(added.error())};
        }
    }
    log::info("firewall rules added for port {}", port);
    return rule;
}

Status FirewallRule::remove_all() {
    auto rules = firewall_rules();
    if (!rules) {
        return std::unexpected{std::move(rules.error())};
    }
    for (const auto& spec : k_rules) {
        if (auto removed = remove_named(**rules, spec.name); !removed) {
            return removed;
        }
    }
    return {};
}

namespace {

/// Cleanup for destructors: never throws, logs any failure.
void remove_all_quietly() noexcept {
    try {
        if (auto removed = FirewallRule::remove_all(); !removed) {
            log::error("could not remove firewall rules: {}", removed.error().describe());
        } else {
            log::info("firewall rules removed");
        }
    } catch (const std::exception& failure) {
        log::error("could not remove firewall rules: {}", failure.what());
    }
}

} // namespace

FirewallRule& FirewallRule::operator=(FirewallRule&& other) noexcept {
    if (this != &other) {
        if (m_active) {
            remove_all_quietly();
        }
        m_active = std::exchange(other.m_active, false);
    }
    return *this;
}

FirewallRule::~FirewallRule() {
    if (m_active) {
        remove_all_quietly();
    }
}

} // namespace viewport::host

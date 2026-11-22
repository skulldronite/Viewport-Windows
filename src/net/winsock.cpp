#include "net/winsock.hpp"

#include <winsock2.h>

#include <cstdint>
#include <utility>

#include "common/error.hpp"

namespace viewport::net {

Result<WinsockSession> WinsockSession::start() {
    constexpr WORD k_version = MAKEWORD(2, 2);
    WSADATA data{};
    const int result = WSAStartup(k_version, &data);
    if (result != 0) {
        return std::unexpected{win32_error("WSAStartup", static_cast<std::uint32_t>(result))};
    }
    WinsockSession session;
    session.m_active = true;
    return session;
}

WinsockSession& WinsockSession::operator=(WinsockSession&& other) noexcept {
    if (this != &other) {
        if (m_active) {
            WSACleanup();
        }
        m_active = std::exchange(other.m_active, false);
    }
    return *this;
}

WinsockSession::~WinsockSession() {
    if (m_active) {
        WSACleanup();
    }
}

} // namespace viewport::net

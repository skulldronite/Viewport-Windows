// Winsock initialisation as an RAII object: keep one alive while any socket is in use.

#pragma once

#include <utility>

#include "common/error.hpp"

namespace viewport::net {

class WinsockSession {
public:
    /// Initialises Winsock 2.2.
    [[nodiscard]] static Result<WinsockSession> start();

    WinsockSession(const WinsockSession&) = delete;
    WinsockSession& operator=(const WinsockSession&) = delete;
    WinsockSession(WinsockSession&& other) noexcept
        : m_active{std::exchange(other.m_active, false)} {}
    WinsockSession& operator=(WinsockSession&& other) noexcept;
    ~WinsockSession();

private:
    WinsockSession() noexcept = default;

    bool m_active = false;
};

} // namespace viewport::net

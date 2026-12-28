// Accepting files and folders dragged onto a window.

#pragma once

#include <windows.h>

#include <oleidl.h>

#include <wil/com.h>

#include <filesystem>
#include <functional>
#include <vector>

#include "common/error.hpp"

namespace viewport::clipboard {

/// What was dropped, and where on the screen (physical pixels). Called on the window's thread.
using Dropped = std::function<void(std::vector<std::filesystem::path>, POINT screen)>;

/// Told when a drag that can be dropped comes over the window (true) and when it has gone or
/// been dropped (false). Called on the window's thread; must not throw.
using Hovering = std::function<void(bool)>;

/// A drop target that takes files and folders, as copies.
[[nodiscard]] wil::com_ptr_nothrow<IDropTarget>
make_drop_target(Dropped dropped, Hovering hovering = {});

/// A window's registration as a drop target, ended with this object. The thread must have
/// called OleInitialize().
class DropRegistration {
public:
    DropRegistration() = default;
    DropRegistration(const DropRegistration&) = delete;
    DropRegistration& operator=(const DropRegistration&) = delete;
    DropRegistration(DropRegistration&&) = delete;
    DropRegistration& operator=(DropRegistration&&) = delete;
    ~DropRegistration() { revoke(); }

    [[nodiscard]] Status accept(HWND window, Dropped dropped, Hovering hovering = {});
    void revoke() noexcept;

private:
    HWND m_window = nullptr;
};

} // namespace viewport::clipboard

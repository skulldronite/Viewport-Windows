// A question asked before something is lost: two buttons, of which the one that keeps things as
// they are is the default. It follows the app theme, which a system message box does not.

#pragma once

#include <windows.h>

#include <string>

namespace viewport::ui {

struct Question {
    std::wstring headline;
    std::wstring body;
    std::wstring keep;  ///< The default; also what Escape and the title bar's X do.
    std::wstring close; ///< The button that goes ahead.
};

/// Asks over `owner`, which takes no input meanwhile. True if the user chose to go ahead.
[[nodiscard]] bool confirm(HWND owner, const std::wstring& title, const Question& question);

} // namespace viewport::ui

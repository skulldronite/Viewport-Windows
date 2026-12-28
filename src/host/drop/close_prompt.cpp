#include "host/drop/close_prompt.hpp"

#include <cstddef>
#include <format>
#include <optional>
#include <string>

namespace viewport::host::drop {

namespace {

/// "1 item has not been sent" or "3 items have not been sent", with "other" if asked.
[[nodiscard]] std::wstring not_sent(std::size_t count, const wchar_t* other) {
    return std::format(
        L"{} {}{} not been sent", count, other, count == 1 ? L"item has" : L"items have"
    );
}

} // namespace

std::optional<ui::Question> tile_close_prompt(bool sending, std::size_t unsent) {
    if (sending) {
        ui::Question question{
            .headline = L"A transfer is in progress.",
            .body = L"Closing this window will stop it. Unfinished items will not reach the other "
                    L"PC.",
            .keep = L"Keep sending",
            .close = L"Close and stop",
        };
        if (unsent != 0) {
            question.body += L"\n\n" + not_sent(unsent, L"other ") + L" and will stay in the list.";
        }
        return question;
    }
    if (unsent == 0) {
        return std::nullopt;
    }
    return ui::Question{
        .headline = not_sent(unsent, L"") + L".",
        .body = std::wstring{unsent == 1 ? L"It" : L"They"}
                + L" will stay in the list for when you open this window again. The list is "
                  L"cleared when Viewport Host closes.",
        .keep = L"Keep open",
        .close = L"Close",
    };
}

std::optional<ui::Question> host_close_prompt(bool sending, std::size_t unsent) {
    if (sending) {
        ui::Question question{
            .headline = L"A transfer is in progress.",
            .body = L"Closing Viewport Host will stop it. Unfinished items will not reach the "
                    L"other PC, and the list in the Send To PC window is lost.",
            .keep = L"Keep open",
            .close = L"Close and stop",
        };
        if (unsent != 0) {
            question.body += L"\n\n" + not_sent(unsent, L"other ")
                             + (unsent == 1 ? L" and is lost from the list too."
                                            : L" and are lost from the list too.");
        }
        return question;
    }
    if (unsent == 0) {
        return std::nullopt;
    }
    return ui::Question{
        .headline = not_sent(unsent, L"") + L".",
        .body = L"Closing Viewport Host clears the list in the Send To PC window.",
        .keep = L"Keep open",
        .close = L"Close",
    };
}

} // namespace viewport::host::drop

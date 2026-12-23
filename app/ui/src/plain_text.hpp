// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the models do with text that was typed, or that is searched and sorted.

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace evenflow::app {

// Without the spaces and tabs around it.
[[nodiscard]] inline std::string_view trimmed(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

// In small letters, as far as ASCII goes.
[[nodiscard]] inline std::string lower(std::string_view text)
{
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

} // namespace evenflow::app

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Paths as UTF-8 text, the same on every platform. (path::string() on Windows
// is in the ANSI code page and can fail for names outside it.) Internal.

#include <filesystem>
#include <string>
#include <string_view>

namespace evenflow::engine::detail {

inline std::string utf8_from_path(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

inline std::filesystem::path path_from_utf8(std::string_view text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

} // namespace evenflow::engine::detail

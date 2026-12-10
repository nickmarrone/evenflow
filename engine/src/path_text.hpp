// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Paths as UTF-8 text, the same on every platform. (path::string() on Windows
// is in the ANSI code page and can fail for names outside it.) Internal.

#include <filesystem>
#include <string>
#include <string_view>

namespace evenflow::engine {

// A path as UTF-8 text, whatever the platform's own encoding; for names shown
// to the user.
inline std::string utf8(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

namespace detail {

inline std::string utf8_from_path(const std::filesystem::path& path)
{
    return utf8(path);
}

inline std::filesystem::path path_from_utf8(std::string_view text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

} // namespace detail

} // namespace evenflow::engine

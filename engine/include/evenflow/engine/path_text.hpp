// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Paths as UTF-8 text, the same on every platform. Use these and never
// path::string(): on Windows that is in the ANSI code page, and throws for
// names outside it.

#include <filesystem>
#include <string>
#include <string_view>

namespace evenflow::engine {

// A path as UTF-8 text with the platform's own separators; for names shown to
// the user and for passing a path to another program.
[[nodiscard]] inline std::string utf8(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

// The same with '/' between names on every platform, as the Project's document
// writes a media reference.
[[nodiscard]] inline std::string utf8_generic(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

[[nodiscard]] inline std::filesystem::path path_from_utf8(std::string_view text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

} // namespace evenflow::engine

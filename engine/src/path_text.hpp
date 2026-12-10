// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string>

namespace evenflow::engine {

// A path as UTF-8 text, whatever the platform's own encoding; for names shown
// to the user. (path::string() can fail on Windows for characters outside the
// system code page.)
inline std::string utf8(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

} // namespace evenflow::engine

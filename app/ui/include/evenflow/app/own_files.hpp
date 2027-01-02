// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The files that the user keeps for every Project, such as presets and tunings, renamed and
// taken away (DEV-10).

#include <filesystem>
#include <functional>
#include <string>

namespace evenflow::app {

// Moves a file or a folder where the user can get it back from. False if it could not.
using Trash = std::function<bool(const std::filesystem::path&)>;

// Each returns why it did not work, or nothing. None is ever written over.
[[nodiscard]] std::string rename_own_file(const std::filesystem::path& from,
                                          const std::filesystem::path& to);
[[nodiscard]] std::string remove_own_file(const std::filesystem::path& file, const Trash& trash);

} // namespace evenflow::app

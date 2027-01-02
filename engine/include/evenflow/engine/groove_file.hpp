// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/groove.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::engine {

// Grooves in files of the user's, for this Project or any other (GRV-2): each a document with
// its name in one folder, that of a small Project with nothing in it but the groove. So the
// checks of a Project's document go for it, and the message for a newer one, as for presets.

// Writes it in place of one with its name, whole or not at all. Throws std::invalid_argument
// for a name that preset_name_refused(), std::filesystem::filesystem_error or std::runtime_error.
void write_groove_file(const std::filesystem::path& grooves, const Groove& groove);

// Deletes the one of that name, if it is there. Throws std::filesystem::filesystem_error if it
// cannot be.
void remove_groove_file(const std::filesystem::path& grooves, const std::string& name);

// Those in the folder that can be read, by name. Never throws for what is in it; without one,
// there are none.
[[nodiscard]] std::vector<Groove> grooves_in(const std::filesystem::path& grooves);

} // namespace evenflow::engine

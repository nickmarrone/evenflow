// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace evenflow::test::ui {

// Writes a PNG of 8-bit RGB pixels, rows from the top, without compressing them.
// Throws support::HarnessError if the file cannot be written.
void write_png(const std::filesystem::path& file, int width, int height,
               const std::vector<std::uint8_t>& rgb);

} // namespace evenflow::test::ui

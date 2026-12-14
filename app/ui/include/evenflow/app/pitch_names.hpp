// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace evenflow::app {

// What a MIDI note number is called: 60 is "C4", 61 "C#4".
[[nodiscard]] std::string pitch_name(int pitch);

// The number of a note called by its name, in any case, with # or b: nothing for
// other text, or for a note beyond MIDI's 0 to 127.
[[nodiscard]] std::optional<int> pitch_named(std::string_view name);

} // namespace evenflow::app

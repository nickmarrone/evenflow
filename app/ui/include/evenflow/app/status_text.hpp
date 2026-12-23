// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace evenflow::app {

// The short texts of the status bar (UI-57) and of the transport bar (UI-56).

// When the Project was last saved: "just now", "2 min ago", "never".
[[nodiscard]] std::string saved_text(std::optional<std::chrono::seconds> ago);

// The clock sent to MIDI outputs (SYNC-1): "off" while none has Sync on, else whether it
// runs.
[[nodiscard]] std::string clock_sent_text(bool any_output, bool playing);

// The position as bar.beat.sixteenth, each counted from 1.
[[nodiscard]] std::string position_text(engine::Tick tick, const engine::Meter& meter);

// How long until something happens, as whole bars, beats and sixteenths: "0.2.2".
// The tick of a position typed as "33", "33.2" or "33.2.3"; none if it is no such text, and
// tick 0 for one before the start.
[[nodiscard]] std::optional<engine::Tick> position_from_text(std::string_view text,
                                                             const engine::Meter& meter);

[[nodiscard]] std::string time_left(engine::Tick ticks, const engine::TimeSignature& signature);

} // namespace evenflow::app

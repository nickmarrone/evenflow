// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/window_frame.hpp>

#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace evenflow::app {

// A mixer strip is made of parts: its level (the volume, the meter and the clip light),
// Mute and Solo, under them Cue and the sides of the crossfader (UI-160), and a row for each
// other thing it has (UI-75). What the parts are does not
// depend on how they are laid out: as a column under the Grid, or as a row beside a lane of
// the Timeline (UI-76). In points.
struct StripRow {
    enum class Kind { pan, send, input, taken_at, output, delay, macro };
    Kind kind = Kind::pan;
    std::size_t place = 0; // among the Sends or the Macros
    friend bool operator==(const StripRow&, const StripRow&) = default;
};

// What there is to show on any of the strips. They all have the same rows, so that each
// row says the same all the way across; a strip leaves those empty that it has no use for.
struct StripContent {
    std::size_t sends = 0;
    bool input = false; // there is an Audio Track
    bool tap = false;   // and one that takes something in
    std::size_t macros = 0;
    bool cue = false; // there is a cue output, and Cue stands beside A and B
    friend bool operator==(const StripContent&, const StripContent&) = default;
};

// The rows from top to bottom. `hidden` holds the names of FrameChoices::hidden_rows:
// inputs, outputs, sends, delays, macros, and crossfader, which is none of these rows: it
// does not scroll.
[[nodiscard]] std::vector<StripRow> strip_rows(const StripContent& content,
                                               const std::set<std::string>& hidden);

inline constexpr int strip_row_height = 26;
inline constexpr int strip_buttons_height = 30; // Mute and Solo, with what is around them
inline constexpr int strip_sides_height = 26;   // Cue, A and B
inline constexpr int strip_sides_height_in_perform = 34;
inline constexpr int strip_least_height = 112;  // level, Mute and Solo
inline constexpr int strip_height_in_perform = 134; // the same, with a longer fader (UI-100)
inline constexpr std::size_t strip_least_rows = 4;

// How a strip of some height is divided. The rows' height is that of those in sight: where
// it is less than they need, they scroll.
struct StripPlan {
    int level_height = 0;
    int sides_height = 0; // none where they are hidden
    int rows_height = 0;
    [[nodiscard]] int sides_y() const { return level_height + strip_buttons_height; }
    [[nodiscard]] int rows_y() const { return sides_y() + sides_height; }
    friend bool operator==(const StripPlan&, const StripPlan&) = default;
};
[[nodiscard]] int strip_height_for(std::size_t rows, int sides_height = 0);
[[nodiscard]] StripPlan strip_plan(int height, std::size_t rows, int sides_height = 0);

// Where the parts stand, from the strip's own corner. A column has all the rows, those out
// of sight too, below each other; a row has as many as there is room for. The arm button of a
// track that can be armed is as wide as it is high.
struct StripPlaces {
    FrameArea level;
    FrameArea mute;
    FrameArea solo;
    FrameArea arm;
    FrameArea cue;    // empty without a cue output
    FrameArea side_a; // which stands against B
    FrameArea side_b;
    std::vector<FrameArea> rows;
};
[[nodiscard]] StripPlaces strip_as_column(int width, const StripPlan& plan, std::size_t rows,
                                          bool arm = false, bool cue = false);
[[nodiscard]] StripPlaces strip_as_row(int width, int height, std::size_t rows);

} // namespace evenflow::app

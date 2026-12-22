// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_layout.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace evenflow::app::grid_layout {

// Where the parts of the Grid stand across it, which are also those of the strips under
// it: the Scenes at the left, the tracks, which scroll, the Scenes' scroll bar, and at the
// right the Returns and Main, which do not scroll with the tracks (UI-71). In points, from
// the left edge of the Grid.
struct GridPlan {
    int scenes_x = 0;
    int scenes_width = 0;
    int tracks_x = 0;
    int tracks_width = 0; // what is in sight of them
    int bar_x = 0;
    int pinned_x = 0;
    int pinned_width = 0;
    int pinned_column = 0;        // how wide a Return and Main are,
    std::size_t returns_seen = 0; // and how many Returns there is room for
    int column = 0;               // the least width of a track

    // Where the Returns that are in sight and Main stand; Main is the last.
    [[nodiscard]] int pinned_column_x(std::size_t place) const;
    friend bool operator==(const GridPlan&, const GridPlan&) = default;
};

inline constexpr int scenes_column_width = 124;
inline constexpr int track_gap = 2;
inline constexpr int group_extra_width = 18; // for its triangle
inline constexpr int next_change_width = 262; // the panel under the names of the Returns

inline constexpr int column_as_drawn = 86;
// Until the strips are as narrow as that (#364).
inline constexpr int column_for_now = 128;

[[nodiscard]] GridPlan grid_plan(int width, std::size_t returns,
                                 int least_column = column_as_drawn);

// The columns of the tracks, a Group's wider than the others. As many as fit are widened a
// little to fill the room, the same wherever the tracks are scrolled to. There is a gap
// before the first and after the last, for the line around what is selected.
class TrackColumns {
public:
    TrackColumns() = default;
    TrackColumns(const std::vector<bool>& groups, const GridPlan& plan);

    [[nodiscard]] std::size_t count() const { return widths_.size(); }
    [[nodiscard]] int x(std::size_t column) const; // for the count, the end of the last
    [[nodiscard]] int width(std::size_t column) const { return widths_.at(column); }
    [[nodiscard]] int content_width() const;
    // The column under `offset`, unless it is in a gap.
    [[nodiscard]] std::optional<std::size_t> at(int offset) const;
    // As column_point(): a gap belongs to the column before it.
    [[nodiscard]] std::optional<ColumnPoint> point(int offset) const;
    // The first and the last column that are in sight by more than half.
    struct Span {
        std::size_t first = 0;
        std::size_t last = 0;
        friend bool operator==(const Span&, const Span&) = default;
    };
    [[nodiscard]] std::optional<Span> in_sight(int scroll, int size) const;
    friend bool operator==(const TrackColumns&, const TrackColumns&) = default;

private:
    std::vector<int> widths_;
    std::vector<int> starts_;
};

// The strip of all tracks (UI-72): a block for each, side by side from its left edge, as
// wide as there is room for and no wider than this.
inline constexpr double overview_widest = 64.0;
[[nodiscard]] double overview_block_width(int width, std::size_t tracks);
[[nodiscard]] std::optional<std::size_t> overview_track_at(int offset, int width,
                                                           std::size_t tracks);

} // namespace evenflow::app::grid_layout

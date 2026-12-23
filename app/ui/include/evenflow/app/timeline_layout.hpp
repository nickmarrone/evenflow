// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app::timeline_layout {

// How the Timeline stands on the screen: time from left to right (UI-124, UI-125), and its
// rows from top to bottom (UI-121). In points; none of it needs a window.

inline constexpr double most_zoom = 400.0;    // points for a quarter note
inline constexpr double least_zoom = 0.02;
inline constexpr double first_zoom = 6.0;     // a bar of 4/4 is 24 points wide
inline constexpr int least_clip_width = 3;    // UI-122

// The part of the time that is in sight.
struct Sight {
    double first = 0.0;       // the tick at the left edge, from 0 on
    double zoom = first_zoom; // points for a quarter note

    [[nodiscard]] double x_of(double tick) const noexcept;
    [[nodiscard]] double tick_at(double x) const noexcept;
    [[nodiscard]] double ticks_in(double points) const noexcept;
    friend bool operator==(const Sight&, const Sight&) = default;
};

// Zoomed by `factor`, with what is at `x` staying there as far as tick 0 lets it.
[[nodiscard]] Sight zoomed(const Sight& sight, double factor, double x) noexcept;
[[nodiscard]] Sight scrolled(const Sight& sight, double points) noexcept;
// From `from` to `to`, with a little room at both sides of a view `width` wide.
[[nodiscard]] Sight showing(engine::Tick from, engine::Tick to, double width) noexcept;
// With `position` in sight, moving only if it is not: it then stands near the left edge.
[[nodiscard]] Sight following(const Sight& sight, engine::Tick position, double width) noexcept;

// A line of the ruler and of the rows under it.
struct Mark {
    double x = 0.0;
    std::string label; // none for the finer ones
    bool strong = false;
    friend bool operator==(const Mark&, const Mark&) = default;
};
// Bars and beats, no closer together than there is room for their numbers.
[[nodiscard]] std::vector<Mark> bar_marks(const Sight& sight, double width,
                                          const engine::TimeSignature& signature);
// The same for a song whose time signature can change (TMP-8).
[[nodiscard]] std::vector<Mark> song_marks(const Sight& sight, double width,
                                           const engine::TempoMap& song);
// Minutes and seconds.
[[nodiscard]] std::vector<Mark> time_marks(const Sight& sight, double width,
                                           const engine::TempoMap& song);

// How far apart the finest lines are that bar_marks() gives.
[[nodiscard]] engine::Tick finest_step(const Sight& sight,
                                       const engine::TimeSignature& signature) noexcept;
// `tick` moved to the nearest of the finest lines that bar_marks() gives (TED-2).
[[nodiscard]] engine::Tick snapped(engine::Tick tick, const Sight& sight,
                                   const engine::TimeSignature& signature) noexcept;
// The same in the song: to the line of the bar it is in, every `step` from its last change of
// the time signature on, or to the next change.
[[nodiscard]] engine::Tick to_line(engine::Tick tick, engine::Tick step,
                                   const engine::TempoMap& song) noexcept;

// "1:02.500": the time of a tick at `tempo`.
[[nodiscard]] std::string time_text(engine::Tick tick, engine::Tempo tempo);

// The sizes of the view, larger in Perform (UI-131).
struct Sizes {
    int head_width = 0;
    int row_height = 0; // until the user chooses another
    int loop_height = 24;
    int ruler_height = 24;
    [[nodiscard]] constexpr int rows_y() const noexcept { return loop_height + ruler_height; }
    friend bool operator==(const Sizes&, const Sizes&) = default;
};
inline constexpr Sizes build_sizes{.head_width = 318, .row_height = 48};
inline constexpr Sizes perform_sizes{.head_width = 384, .row_height = 74};
inline constexpr int least_row_height = 48; // the head's two lines
inline constexpr int most_row_height = 240;
inline constexpr int row_gap = 2;

// The rows, one under the other with a gap after each.
class Rows {
public:
    Rows() = default;
    // `under` each there is room for what else belongs to it, its Lanes; none for no row, or
    // one for each.
    explicit Rows(std::vector<int> heights, const std::vector<int>& under = {});

    [[nodiscard]] std::size_t count() const noexcept { return heights_.size(); }
    [[nodiscard]] int y(std::size_t row) const { return starts_.at(row); }
    [[nodiscard]] int height(std::size_t row) const { return heights_.at(row); }
    [[nodiscard]] int content_height() const noexcept { return starts_.empty() ? 0 : starts_.back(); }
    // The row under `offset`; a gap, and the room under a row, belong to the row before.
    [[nodiscard]] std::optional<std::size_t> at(int offset) const noexcept;
    friend bool operator==(const Rows&, const Rows&) = default;

private:
    std::vector<int> heights_;
    std::vector<int> starts_; // one more: the end
};

} // namespace evenflow::app::timeline_layout

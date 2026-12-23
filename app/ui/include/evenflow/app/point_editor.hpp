// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_range.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace evenflow::app {

// The points of a curve while they are edited (AUT-12, AUT-13): which are selected, and what
// each gesture and key makes of them. Without widgets, and without the Project: whoever shows
// the curve gives it the points, and keeps those it has after an edit.
//
// A place between the lowest and the highest value is a travel, from 0 to 1, as for the
// Destination's control.
class PointEditor {
public:
    using Tick = engine::Tick;
    using Points = engine::AutomationPoints;

    // The points there are now. Those of them that were selected stay so. Others than it has
    // end a drag. Where there are none the value is `level`, in the Destination's own units:
    // the first point is made there too, so that it changes nothing (AUT-10).
    void show(const Points& points, const engine::DestinationRange& range, double level);
    // As they would be if what is dragged were let go of now.
    [[nodiscard]] const Points& points() const noexcept { return points_; }
    [[nodiscard]] const engine::DestinationRange& range() const noexcept { return range_; }
    [[nodiscard]] double travel_of(std::size_t point) const;
    // Of the curve. At a jump, where it jumps to.
    [[nodiscard]] double travel_at(Tick tick) const;
    // Whether the way to the next point is level, as the value stays: with Hold, and always
    // where there are only so many values. True of the last one too.
    [[nodiscard]] bool holds(std::size_t point) const;

    // ---- Selecting -----------------------------------------------------------------------
    [[nodiscard]] const std::vector<std::size_t>& selected() const noexcept { return selected_; }
    [[nodiscard]] bool is_selected(std::size_t point) const;
    // Alone; or, `toggled`, to those selected or away from them.
    void select(std::size_t point, bool toggled = false);
    // With all between the first and last selected and this one.
    void select_up_to(std::size_t point);
    // Those in the rectangle; with `added`, to those selected.
    void select_within(Tick from, Tick to, double low, double high, bool added);
    void select_all();
    void clear_selection() { selected_.clear(); }
    // The one after or before those selected, or the first or last of all.
    void select_next(bool forward);

    // ---- Edits: false if nothing changed --------------------------------------------------
    // Adds a point and selects it. Beside one at the same tick it makes a jump; two there are
    // no more than there can be, and the later gives way.
    bool add(Tick tick, double travel);
    bool remove(std::size_t point);
    bool remove_selected();
    // All selected, together and no further than all can go. Those they are moved over, or
    // onto, give way.
    bool move_selected(Tick by, double travel_by);
    // Puts one where it was typed to be, its value in the Destination's own units.
    bool set(std::size_t point, Tick tick, double value);
    // Whether the value stays after those selected until the next.
    bool set_hold(bool hold);
    // The line from the point to the next is no longer bent.
    bool straighten(std::size_t point);

    // ---- Dragging ------------------------------------------------------------------------
    // Drags the points selected, this one among them: it is selected alone if it was not.
    void begin_move(std::size_t point);
    // Bends the line from the point to the next.
    void begin_bend(std::size_t point);
    [[nodiscard]] bool dragging() const noexcept { return before_.has_value(); }
    // To so far from where it began. A line's middle goes with the mouse, as far as it bends.
    void drag(Tick by, double travel_by);
    // True if that changed something.
    bool finish_drag();
    void cancel_drag();

private:
    struct Before {
        Points points;
        std::vector<std::size_t> selected;
        std::optional<std::size_t> bent{};
    };

    // points_ and selected_, from those before.
    void move(const Before& before, Tick by, double travel_by);

    Points points_;
    engine::DestinationRange range_;
    double level_ = 0.0;
    std::vector<std::size_t> selected_; // in order
    std::optional<Before> before_;      // the drag that goes on
};

} // namespace evenflow::app

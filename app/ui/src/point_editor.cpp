// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/point_editor.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numeric>
#include <utility>

namespace evenflow::app {

using engine::AutomationPoint;

void PointEditor::show(const Points& points, const engine::DestinationRange& range, double level)
{
    range_ = range;
    level_ = level;
    if (points == (before_ ? before_->points : points_)) {
        return;
    }
    before_.reset();
    std::vector<std::size_t> selected;
    for (const std::size_t old : selected_) {
        const auto same = std::ranges::find(points, points_[old]);
        if (same != points.end()) {
            selected.push_back(static_cast<std::size_t>(same - points.begin()));
        }
    }
    points_ = points;
    selected_ = std::move(selected);
    const auto twice = std::ranges::unique(selected_);
    selected_.erase(twice.begin(), twice.end());
}

double PointEditor::travel_of(std::size_t point) const
{
    return std::clamp(range_.travel_of_setting(points_.at(point).value), 0.0, 1.0);
}

bool PointEditor::holds(std::size_t point) const
{
    return point + 1 >= points_.size() || engine::holds_after(points_[point], range_);
}

double PointEditor::travel_at(Tick tick) const
{
    if (points_.empty()) {
        return std::clamp(range_.travel_of_setting(level_), 0.0, 1.0);
    }
    return engine::travel_at(points_, range_, tick);
}

// ---- Selecting ---------------------------------------------------------------------------

bool PointEditor::is_selected(std::size_t point) const
{
    return std::ranges::binary_search(selected_, point);
}

void PointEditor::select(std::size_t point, bool toggled)
{
    if (point >= points_.size()) {
        return;
    }
    if (!toggled) {
        selected_ = {point};
        return;
    }
    const auto at = std::ranges::lower_bound(selected_, point);
    if (at != selected_.end() && *at == point) {
        selected_.erase(at);
    } else {
        selected_.insert(at, point);
    }
}

void PointEditor::select_up_to(std::size_t point)
{
    if (point >= points_.size()) {
        return;
    }
    const std::size_t first = selected_.empty() ? point : std::min(selected_.front(), point);
    const std::size_t last = selected_.empty() ? point : std::max(selected_.back(), point);
    selected_.resize(last - first + 1);
    std::iota(selected_.begin(), selected_.end(), first);
}

void PointEditor::select_within(Tick from, Tick to, double low, double high, bool added)
{
    std::vector<std::size_t> selected;
    for (std::size_t n = 0; n < points_.size(); ++n) {
        const double travel = travel_of(n);
        const bool in = points_[n].tick >= from && points_[n].tick <= to && travel >= low
                        && travel <= high;
        if (in || (added && is_selected(n))) {
            selected.push_back(n);
        }
    }
    selected_ = std::move(selected);
}

void PointEditor::select_all()
{
    selected_.resize(points_.size());
    std::iota(selected_.begin(), selected_.end(), std::size_t{0});
}

void PointEditor::select_next(bool forward)
{
    if (points_.empty()) {
        return;
    }
    const std::size_t last = points_.size() - 1;
    if (selected_.empty()) {
        select(forward ? 0 : last);
    } else if (forward) {
        select(std::min(selected_.back() + 1, last));
    } else {
        select(selected_.front() == 0 ? 0 : selected_.front() - 1);
    }
}

// ---- Edits -------------------------------------------------------------------------------

bool PointEditor::add(Tick tick, double travel)
{
    tick = std::max<Tick>(tick, 0);
    const auto after = std::ranges::upper_bound(points_, tick, {}, &AutomationPoint::tick);
    auto at = static_cast<std::size_t>(after - points_.begin());
    AutomationPoint point{.tick = tick,
                          .value = points_.empty()
                                       ? level_
                                       : range_.setting_at(std::clamp(travel, 0.0, 1.0))};
    if (at > 0) {
        point.hold = points_[at - 1].hold; // what comes after goes on as it did
    }
    if (at > 1 && points_[at - 2].tick == tick) {
        --at;
        points_[at] = point;
    } else {
        points_.insert(points_.begin() + static_cast<std::ptrdiff_t>(at), point);
    }
    selected_ = {at};
    return true;
}

bool PointEditor::remove(std::size_t point)
{
    if (point >= points_.size()) {
        return false;
    }
    points_.erase(points_.begin() + static_cast<std::ptrdiff_t>(point));
    std::vector<std::size_t> selected;
    for (const std::size_t each : selected_) {
        if (each != point) {
            selected.push_back(each > point ? each - 1 : each);
        }
    }
    selected_ = std::move(selected);
    return true;
}

bool PointEditor::remove_selected()
{
    const bool any = !selected_.empty();
    while (!selected_.empty()) {
        remove(selected_.back());
    }
    return any;
}

void PointEditor::move(const Before& before, Tick by, double travel_by)
{
    const Points& from = before.points;
    if (before.selected.empty()) {
        return;
    }
    const auto travel = [&](std::size_t n) {
        return std::clamp(range_.travel_of_setting(from[n].value), 0.0, 1.0);
    };
    by = std::max(by, -from[before.selected.front()].tick);
    double lowest = 1.0;
    double highest = 0.0;
    for (const std::size_t n : before.selected) {
        lowest = std::min(lowest, travel(n));
        highest = std::max(highest, travel(n));
    }
    travel_by = std::clamp(travel_by, -lowest, 1.0 - highest);

    const auto moves = [&](std::size_t n) {
        return std::ranges::binary_search(before.selected, n);
    };
    const auto passed = [&](Tick tick) {
        return std::ranges::any_of(before.selected, [&](std::size_t n) {
            const Tick old = from[n].tick;
            return by > 0 ? tick > old && tick <= old + by : by < 0 && tick >= old + by && tick < old;
        });
    };
    struct Placed {
        AutomationPoint point;
        bool moved = false;
    };
    std::vector<Placed> placed;
    for (std::size_t n = 0; n < from.size(); ++n) {
        AutomationPoint point = from[n];
        const bool moved = moves(n);
        if (moved) {
            point.tick += by;
            if (travel_by != 0.0) { // else exactly as it was
                point.value = range_.setting_at(std::clamp(travel(n) + travel_by, 0.0, 1.0));
            }
        } else if (passed(point.tick)) {
            continue;
        }
        placed.push_back({point, moved});
    }
    std::ranges::stable_sort(placed, {}, [](const Placed& each) { return each.point.tick; });
    points_.clear();
    selected_.clear();
    for (const Placed& each : placed) {
        if (each.moved) {
            selected_.push_back(points_.size());
        }
        points_.push_back(each.point);
    }
}

bool PointEditor::move_selected(Tick by, double travel_by)
{
    const Before before{points_, selected_};
    move(before, by, travel_by);
    return points_ != before.points;
}

bool PointEditor::set(std::size_t point, Tick tick, double value)
{
    if (point >= points_.size()) {
        return false;
    }
    const Points before = points_;
    selected_ = {point};
    move({points_, selected_}, std::max<Tick>(tick, 0) - points_[point].tick, 0.0);
    points_[selected_.front()].value = value;
    return points_ != before;
}

bool PointEditor::set_hold(bool hold)
{
    bool changed = false;
    for (const std::size_t n : selected_) {
        changed |= std::exchange(points_[n].hold, hold) != hold;
    }
    return changed;
}

bool PointEditor::straighten(std::size_t point)
{
    return point < points_.size() && std::exchange(points_[point].curve, 0.0) != 0.0;
}

// ---- Dragging ----------------------------------------------------------------------------

void PointEditor::begin_move(std::size_t point)
{
    if (point >= points_.size()) {
        return;
    }
    if (!is_selected(point)) {
        select(point);
    }
    before_ = Before{points_, selected_};
}

void PointEditor::begin_bend(std::size_t point)
{
    if (!holds(point)) {
        before_ = Before{points_, selected_, point};
    }
}

void PointEditor::drag(Tick by, double travel_by)
{
    if (!before_) {
        return;
    }
    if (!before_->bent) {
        move(*before_, by, travel_by);
        return;
    }
    const std::size_t n = *before_->bent;
    // Of the way between its ends its middle is at 0.5 + 0.4 * curve (engine::bent()).
    const double high = 0.4 * (travel_of(n + 1) - travel_of(n));
    if (std::abs(high) > 1.0e-6) {
        points_[n].curve = std::clamp(before_->points[n].curve + travel_by / high,
                                      AutomationPoint::min_curve, AutomationPoint::max_curve);
    }
}

bool PointEditor::finish_drag()
{
    const auto before = std::exchange(before_, std::nullopt);
    return before && before->points != points_;
}

void PointEditor::cancel_drag()
{
    if (auto before = std::exchange(before_, std::nullopt)) {
        points_ = std::move(before->points);
        selected_ = std::move(before->selected);
    }
}

} // namespace evenflow::app

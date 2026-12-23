// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/point_editor.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numeric>
#include <utility>

namespace evenflow::app {

using engine::AutomationPoint;

namespace {

// So close to the hand stays a line that was drawn, of the travel (AUT-14).
constexpr double drawn_tolerance = 0.01;

} // namespace

void PointEditor::show(const Points& points, const engine::DestinationRange& range, double level)
{
    range_ = range;
    level_ = level;
    if (points == (before_ ? before_->points : points_)) {
        return;
    }
    before_.reset();
    stroke_.reset();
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
    time_.reset(); // it is points that are selected now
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
    if (!points_.empty()) {
        select_time(points_.front().tick, points_.back().tick);
    }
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
    time_.reset();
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
    time_.reset();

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
    const Before before{.points = points_, .selected = selected_};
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
    move({.points = points_, .selected = selected_}, std::max<Tick>(tick, 0) - points_[point].tick, 0.0);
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
    before_ = Before{.points = points_, .selected = selected_, .time = time_};
}

void PointEditor::begin_bend(std::size_t point)
{
    if (!holds(point)) {
        before_ = Before{.points = points_, .selected = selected_, .bent = point, .time = time_};
    }
}

void PointEditor::drag(Tick by, double travel_by)
{
    if (!before_) {
        return;
    }
    if (before_->handle) {
        reshape(*before_, by, travel_by);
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
    const auto stroke = std::exchange(stroke_, std::nullopt);
    if (stroke && !stroke->step && !stroke->travels.empty()) {
        points_ = engine::simplified(points_, range_, drawn_tolerance,
                                     stroke->travels.begin()->first,
                                     stroke->travels.rbegin()->first);
    }
    return before && before->points != points_;
}

void PointEditor::cancel_drag()
{
    stroke_.reset();
    if (auto before = std::exchange(before_, std::nullopt)) {
        points_ = std::move(before->points);
        selected_ = std::move(before->selected);
        time_ = before->time;
    }
}

// ---- A stretch of time ---------------------------------------------------------------------

void PointEditor::select_time(Tick from, Tick to)
{
    from = std::max<Tick>(from, 0);
    time_ = from < to ? std::optional(Span{from, to}) : std::nullopt;
}

void PointEditor::select_in_time()
{
    if (time_) {
        select_within(time_->from, time_->to, 0.0, 1.0, false);
    }
}

std::optional<PointEditor::Frame> PointEditor::frame() const
{
    if (!time_ || points_.empty()) {
        return std::nullopt;
    }
    Frame frame{.time = *time_, .low = 1.0, .high = 0.0};
    for (const AutomationPoint& point :
         engine::part_of(points_, range_, time_->from, time_->to)) {
        const double travel = std::clamp(range_.travel_of_setting(point.value), 0.0, 1.0);
        frame.low = std::min(frame.low, travel);
        frame.high = std::max(frame.high, travel);
    }
    return frame;
}

void PointEditor::begin_frame(Handle handle)
{
    if (frame()) {
        before_ = Before{.points = points_, .selected = selected_, .time = time_, .handle = handle};
    }
}

void PointEditor::reshape(const Before& before, Tick by, double travel_by)
{
    points_ = before.points;
    time_ = before.time;
    const Frame old = *frame();
    const Tick lasted = old.time.to - old.time.from;
    Points part = engine::part_of(points_, range_, old.time.from, old.time.to);
    Span now = old.time;
    if (before.handle == Handle::start) {
        now.from = std::clamp<Tick>(now.from + by, 0, now.to - 1);
    } else if (before.handle == Handle::end) {
        now.to = std::max(now.to + by, now.from + 1);
    }
    const Tick lasts = now.to - now.from;
    const auto moved = [&](double travel, double place) {
        const double height = old.high - old.low;
        switch (*before.handle) {
        case Handle::start:
        case Handle::end: break;
        case Handle::top:
            return height > 0.0 ? travel + travel_by * (travel - old.low) / height
                                : travel + travel_by;
        case Handle::bottom:
            return height > 0.0 ? travel + travel_by * (old.high - travel) / height
                                : travel + travel_by;
        case Handle::start_corner: return travel + travel_by * (1.0 - place);
        case Handle::end_corner: return travel + travel_by * place;
        }
        return travel;
    };
    Points placed;
    for (AutomationPoint point : part) {
        const double place = static_cast<double>(point.tick) / static_cast<double>(lasted);
        if (lasts != lasted) {
            point.tick = std::llround(place * static_cast<double>(lasts));
        } else if (travel_by != 0.0) {
            const double travel = std::clamp(range_.travel_of_setting(point.value), 0.0, 1.0);
            point.value = range_.setting_at(std::clamp(moved(travel, place), 0.0, 1.0));
        }
        if (placed.size() > 1 && placed[placed.size() - 2].tick == point.tick) {
            placed.pop_back(); // squeezed together
        }
        placed.push_back(point);
    }
    // Where it was and is no more, the curve goes on from it without a jump.
    const Tick from = std::min(now.from, old.time.from);
    for (AutomationPoint& point : placed) {
        point.tick += now.from - from;
    }
    points_ = engine::with_part(points_, range_, level_, from, std::max(now.to, old.time.to),
                                placed);
    time_ = now;
    select_in_time();
}

bool PointEditor::insert_shape(engine::AutomationShape shape, int cycles)
{
    if (!time_) {
        return false;
    }
    double low = 1.0;
    double high = 0.0;
    for (const std::size_t n : selected_) {
        if (points_[n].tick >= time_->from && points_[n].tick <= time_->to) {
            low = std::min(low, travel_of(n));
            high = std::max(high, travel_of(n));
        }
    }
    if (low >= high) {
        low = 0.0;
        high = 1.0;
    }
    if (shape == engine::AutomationShape::line) {
        low = travel_at(time_->from);
        high = travel_at(time_->to);
    }
    const Points before = points_;
    points_ = engine::with_part(points_, range_, level_, time_->from, time_->to,
                                engine::shape_points(shape, cycles, time_->to - time_->from, low,
                                                     high, range_));
    select_in_time();
    return points_ != before;
}

bool PointEditor::simplify(double tolerance)
{
    if (points_.empty()) {
        return false;
    }
    const Points before = points_;
    points_ = engine::simplified(points_, range_, tolerance, time_ ? time_->from : 0,
                                 time_ ? time_->to : points_.back().tick);
    selected_.clear();
    select_in_time();
    return points_ != before;
}

// ---- Drawing -------------------------------------------------------------------------------

void PointEditor::begin_draw(std::optional<Tick> step)
{
    before_ = Before{.points = points_, .selected = selected_, .time = time_};
    stroke_ = Stroke{.step = step};
    clear_selection();
}

void PointEditor::draw(Tick tick, double travel)
{
    if (!stroke_ || !before_) {
        return;
    }
    tick = std::max<Tick>(tick, 0);
    travel = std::clamp(travel, 0.0, 1.0);
    const auto from = stroke_->last.value_or(std::pair(tick, travel));
    stroke_->last = {tick, travel};
    if (stroke_->step) {
        // Those the hand has jumped over too, on its way.
        const Tick step = std::max<Tick>(*stroke_->step, 1);
        const Tick first = from.first / step;
        const Tick last = tick / step;
        const Tick way = first <= last ? 1 : -1;
        for (Tick cell = first == last ? last : first + way;; cell += way) {
            const double part = first == last ? 1.0
                                              : static_cast<double>(cell - first)
                                                    / static_cast<double>(last - first);
            const AutomationPoint held{
                .tick = 0,
                .value = range_.setting_at(std::lerp(from.second, travel, part)),
                .hold = true};
            points_ = engine::with_part(points_, range_, level_, cell * step, (cell + 1) * step,
                                        {held});
            if (cell == last) {
                break;
            }
        }
        return;
    }
    auto& travels = stroke_->travels;
    const auto [first, last] = std::minmax(from.first, tick);
    travels.erase(travels.lower_bound(first), travels.upper_bound(last));
    travels[from.first] = from.second;
    travels[tick] = travel;
    const Tick start = travels.begin()->first;
    const Tick end = std::max(travels.rbegin()->first, start + 1);
    Points line;
    line.reserve(travels.size());
    for (const auto& [at, there] : travels) {
        line.push_back({.tick = at - start, .value = range_.setting_at(there)});
    }
    points_ = engine::with_part(before_->points, range_, level_, start, end, line);
}

// ---- Copying -------------------------------------------------------------------------------

std::optional<PointEditor::Copied> PointEditor::copied() const
{
    if (time_ && !points_.empty()) {
        return Copied{.points = engine::part_of(points_, range_, time_->from, time_->to),
                      .length = time_->to - time_->from,
                      .whole = true,
                      .range = range_};
    }
    if (selected_.empty()) {
        return std::nullopt;
    }
    Copied copied{.range = range_};
    for (const std::size_t n : selected_) {
        copied.points.push_back(points_[n]);
        copied.points.back().tick -= points_[selected_.front()].tick;
    }
    copied.length = copied.points.back().tick;
    return copied;
}

bool PointEditor::paste(const Copied& what, Tick at)
{
    if (what.points.empty()) {
        return false;
    }
    at = std::max<Tick>(at, 0);
    const Points before = points_;
    Points points = engine::converted(what.points, what.range, range_);
    const Tick to = at + what.length;
    if (what.whole) {
        points_ = engine::with_part(points_, range_, level_, at, to, points);
        select_time(at, to);
        select_in_time();
        return points_ != before;
    }
    std::erase_if(points_, [&](const AutomationPoint& point) {
        return point.tick >= at && point.tick <= to;
    });
    const auto after = std::ranges::lower_bound(points_, at, {}, &AutomationPoint::tick);
    const auto first = static_cast<std::size_t>(after - points_.begin());
    for (AutomationPoint& point : points) {
        point.tick += at;
    }
    points_.insert(after, points.begin(), points.end());
    time_.reset();
    selected_.resize(points.size());
    std::iota(selected_.begin(), selected_.end(), first);
    return points_ != before;
}

bool PointEditor::duplicate()
{
    const auto copy = copied();
    return copy && time_ && paste(*copy, time_->to);
}

} // namespace evenflow::app

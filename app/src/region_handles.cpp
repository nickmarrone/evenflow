// SPDX-License-Identifier: AGPL-3.0-or-later

#include "region_handles.hpp"

#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int row = RegionHandles::height / 2;
// How wide the flag of the start or the end is, and how near to an end of the loop it is taken.
constexpr int flag = 8;
constexpr int grab = 5;

constexpr std::array<std::pair<RegionHandles::Edge, const char*>, 5> names{{
    {clip_region::Edge::start, "Start handle"},
    {clip_region::Edge::end, "End handle"},
    {clip_region::Edge::loop_start, "Loop start handle"},
    {clip_region::Edge::loop_end, "Loop end handle"},
    {clip_region::Edge::loop, "Loop handle"},
}};

} // namespace

bool RegionHandles::place(const Places& places)
{
    return std::exchange(places_, places) != places;
}

juce::Rectangle<int> RegionHandles::area_of(Edge edge, juce::Rectangle<int> rows) const
{
    const auto upper = rows.withHeight(row);
    const auto lower = rows.withTrimmedTop(row);
    const int from = rows.getX() + places_.loop_start;
    const int to = rows.getX() + places_.loop_end;
    // The ends of the loop leave the middle a third of it.
    const int end = std::min(grab, std::max(1, (to - from) / 3));
    switch (edge) {
    case Edge::start: return upper.withX(rows.getX() + places_.start).withWidth(flag);
    case Edge::end: return upper.withX(rows.getX() + places_.end - flag).withWidth(flag);
    case Edge::loop_start: return lower.withX(from).withWidth(end);
    case Edge::loop_end: return lower.withX(to - end).withWidth(end);
    case Edge::loop: break;
    }
    return lower.withX(from + end).withWidth(std::max(0, to - from - 2 * end));
}

void RegionHandles::paint(juce::Graphics& g, juce::Rectangle<int> rows) const
{
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(rows);
    g.setColour(parts::to_juce(look::well));
    g.fillRect(rows);
    // A line between the flags, so that they are seen to belong together.
    g.setColour(parts::to_juce(look::muted));
    g.fillRect(rows.getX() + places_.start, rows.getY() + row / 2,
               std::max(0, places_.end - places_.start), 1);
    g.setColour(parts::to_juce(look::ink));
    const auto pennant = [&](juce::Rectangle<float> at, bool to_the_right) {
        juce::Path shape;
        const float foot = to_the_right ? at.getX() : at.getRight();
        const float tip = to_the_right ? at.getRight() : at.getX();
        shape.addTriangle(foot, at.getY(), foot, at.getBottom(), tip, at.getCentreY());
        g.fillPath(shape);
    };
    pennant(area_of(Edge::start, rows).toFloat().reduced(0.0F, 0.5F), true);
    pennant(area_of(Edge::end, rows).toFloat().reduced(0.0F, 0.5F), false);
    if (places_.loop) {
        g.fillRect(rows.getX() + places_.loop_start, rows.getY() + row + 2,
                   std::max(1, places_.loop_end - places_.loop_start), row - 4);
    }
}

void RegionHandles::add_parts(std::vector<PaintedPart>& parts, juce::Rectangle<int> rows) const
{
    for (const auto& [edge, name] : names) {
        const bool of_loop = edge != Edge::start && edge != Edge::end;
        const auto seen = area_of(edge, rows).getIntersection(rows);
        if (!seen.isEmpty() && (places_.loop || !of_loop)) {
            parts.push_back({.role = "handle", .name = name, .value = {}, .bounds = seen});
        }
    }
}

std::optional<RegionHandles::Edge> RegionHandles::edge_at(juce::Point<int> at,
                                                          juce::Rectangle<int> rows) const
{
    if (!rows.contains(at)) {
        return std::nullopt;
    }
    for (const auto& [edge, name] : names) {
        const bool of_loop = edge != Edge::start && edge != Edge::end;
        const bool middle = edge == Edge::loop;
        if ((places_.loop || !of_loop)
            && area_of(edge, rows).expanded(middle ? 0 : 2, 0).contains(at)) {
            return edge;
        }
    }
    return std::nullopt;
}

juce::MouseCursor RegionHandles::cursor_over(Edge edge)
{
    return edge == Edge::loop ? juce::MouseCursor::DraggingHandCursor
                              : juce::MouseCursor::LeftRightResizeCursor;
}

bool RegionHandles::press(const ClipModel& model, const ClipModel::Target& target,
                          juce::Point<int> point, juce::Rectangle<int> rows, std::int64_t at)
{
    drag_.reset();
    const auto edge = edge_at(point, rows);
    const auto region = model.region(target);
    if (!edge || !region) {
        return false;
    }
    drag_ = {.edge = *edge, .target = target, .from = *region, .at = at, .gesture = Gesture::start()};
    return true;
}

std::string RegionHandles::drag(ClipModel& model, std::int64_t at, std::int64_t step)
{
    if (!drag_) {
        return {};
    }
    // The loop is taken anywhere, and its start goes as far as the pointer does.
    std::int64_t to =
        drag_->edge == Edge::loop ? drag_->from.loop_begin() + at - drag_->at : at;
    if (step > 0) {
        to = std::max<std::int64_t>(to + step / 2, 0) / step * step;
    }
    return model.drag_edge(drag_->target, drag_->from, drag_->edge, to,
                           std::max<std::int64_t>(step, 1), drag_->gesture);
}

} // namespace evenflow::app

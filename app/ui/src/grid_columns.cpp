// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_columns.hpp>

#include <algorithm>

namespace evenflow::app::grid_layout {

namespace {

constexpr int edge = 6;
constexpr int bar_room = 24;
constexpr int wide_extra = 14;
constexpr int wide_from = 1956; // a window 2200 wide with the left panel open
constexpr int widened_most = 22;
constexpr int main_widened_most = 40;

} // namespace

int GridPlan::pinned_column_x(std::size_t place) const
{
    const int columns = static_cast<int>(returns_seen) + 1;
    const int all = columns * (pinned_column + track_gap) - track_gap;
    return pinned_x + pinned_width - all
           + static_cast<int>(place) * (pinned_column + track_gap);
}

GridPlan grid_plan(int width, std::size_t returns, const GridSizes& sizes)
{
    GridPlan plan;
    plan.scenes_x = edge;
    plan.scenes_width = sizes.scenes_width;
    plan.tracks_x = plan.scenes_x + plan.scenes_width + 4;
    plan.column = sizes.column + (width >= wide_from ? wide_extra : 0);

    // The Returns have at most a third, and the panel under their names its width.
    const int least = sizes.returns_column + (width >= wide_from ? wide_extra : 0);
    const int pitch = least + track_gap;
    const int third = (width - edge) / 3;
    const int wanted = static_cast<int>(returns + 1) * pitch - track_gap;
    const int room = std::max(sizes.next_change_width, std::min(third, wanted));
    const int fit = std::max(0, (room + track_gap) / pitch - 1);
    plan.returns_seen = std::min(returns, static_cast<std::size_t>(fit));
    const int seen = static_cast<int>(plan.returns_seen) + 1;
    plan.pinned_width = std::max(sizes.next_change_width, seen * pitch - track_gap);
    plan.pinned_column = std::min((plan.pinned_width - (seen - 1) * track_gap) / seen,
                                  least + main_widened_most);
    plan.pinned_x = width - edge - plan.pinned_width;
    plan.tracks_width = std::max(0, plan.pinned_x - bar_room - plan.tracks_x);
    plan.bar_x = plan.tracks_x + plan.tracks_width + 8;
    return plan;
}

TrackColumns::TrackColumns(const std::vector<bool>& groups, const GridPlan& plan)
{
    int all = 0;
    for (const bool group : groups) {
        widths_.push_back(plan.column + (group ? group_extra_width : 0));
        all += widths_.back() + track_gap;
    }
    if (!widths_.empty()) {
        const int room = plan.tracks_width + track_gap;
        const int pitch = plan.column + track_gap;
        // All of them, or as many as there is room for of those that are no Groups.
        const int count = all <= room ? static_cast<int>(widths_.size()) : std::max(1, room / pitch);
        const int spare = all <= room ? room - all : room - count * pitch;
        const int wider = std::clamp(spare / count, 0, widened_most);
        for (int& width : widths_) {
            width += wider;
        }
    }
    int x = track_gap;
    for (const int width : widths_) {
        starts_.push_back(x);
        x += width + track_gap;
    }
}

int TrackColumns::x(std::size_t column) const
{
    if (column < starts_.size()) {
        return starts_[column];
    }
    return starts_.empty() ? track_gap : starts_.back() + widths_.back() + track_gap;
}

int TrackColumns::content_width() const
{
    return starts_.empty() ? 0 : starts_.back() + widths_.back() + track_gap;
}

std::optional<std::size_t> TrackColumns::at(int offset) const
{
    const auto next = std::ranges::upper_bound(starts_, offset);
    if (next == starts_.begin()) {
        return std::nullopt;
    }
    const auto column = static_cast<std::size_t>(next - starts_.begin() - 1);
    return offset < starts_[column] + widths_[column] ? std::optional(column) : std::nullopt;
}

std::optional<ColumnPoint> TrackColumns::point(int offset) const
{
    if (offset >= x(count())) {
        return std::nullopt;
    }
    const auto next = std::ranges::upper_bound(starts_, std::max(offset, track_gap));
    const auto column = static_cast<std::size_t>(next - starts_.begin() - 1);
    const int within = offset - starts_[column];
    const int quarter = widths_[column] / 4;
    return ColumnPoint{column, within < quarter                      ? ColumnPart::left_edge
                               : within >= widths_[column] - quarter ? ColumnPart::right_edge
                                                                     : ColumnPart::middle};
}

std::optional<TrackColumns::Span> TrackColumns::in_sight(int scroll, int size) const
{
    std::optional<Span> span;
    for (std::size_t column = 0; column < count(); ++column) {
        const int begin = std::max(starts_[column], scroll);
        const int end = std::min(starts_[column] + widths_[column], scroll + size);
        if (2 * (end - begin) > widths_[column]) {
            span = Span{span ? span->first : column, column};
        }
    }
    return span;
}

double overview_block_width(int width, std::size_t tracks)
{
    return tracks == 0 ? 0.0
                       : std::min(overview_widest,
                                  static_cast<double>(width) / static_cast<double>(tracks));
}

std::optional<std::size_t> overview_track_at(int offset, int width, std::size_t tracks)
{
    const double block = overview_block_width(width, tracks);
    if (offset < 0 || block <= 0.0) {
        return std::nullopt;
    }
    const auto track = static_cast<std::size_t>(offset / block);
    return track < tracks ? std::optional(track) : std::nullopt;
}

} // namespace evenflow::app::grid_layout

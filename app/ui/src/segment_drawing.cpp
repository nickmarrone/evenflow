// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/segment_drawing.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace evenflow::app {

namespace {

using Segment = engine::Segments::Segment;

constexpr double reach = 9.0;
constexpr double least_shown = 0.1; // seconds, that the whole curve is drawn for at least

} // namespace

SegmentDrawing::SegmentDrawing(engine::Segments tool, const SecondsOf& seconds_of, double width,
                               double height, const std::optional<Scale>& scale)
    : tool_(std::move(tool)), width_(width), height_(height)
{
    std::vector<double> seconds;
    for (const Segment& segment : tool_.segments) {
        // How long it waits is not known; only its glide is.
        seconds.push_back(segment.kind == engine::SegmentKind::wait ? segment.glide_s
                          : segment.synced ? seconds_of(segment.length)
                                           : segment.time_s);
    }
    if (scale) {
        scale_ = *scale;
    } else {
        const double all = std::max(least_shown, std::reduce(seconds.begin(), seconds.end()));
        const double room = width - least_width * static_cast<double>(seconds.size());
        scale_.per_second = std::max(0.0, room) / all;
        const bool below = std::ranges::any_of(tool_.segments, [](const Segment& segment) {
            return segment.level < 0.0;
        });
        scale_.low = below ? -engine::Segments::max_volts : 0.0;
    }
    double at = 0.0;
    double from = 0.0;
    for (std::size_t n = 0; n < seconds.size(); ++n) {
        const double right = at + least_width + seconds[n] * scale_.per_second;
        const double to = tool_.segments[n].level;
        pieces_.push_back({.left = at, .right = right, .from = from, .to = to});
        at = right;
        from = to;
    }
}

double SegmentDrawing::y_of(double volts) const noexcept
{
    return height_ * (scale_.high - volts) / (scale_.high - scale_.low);
}

std::size_t SegmentDrawing::segment_at(double x) const noexcept
{
    const auto found = std::ranges::upper_bound(pieces_, x, {}, &Piece::right);
    return std::min(static_cast<std::size_t>(found - pieces_.begin()), pieces_.size() - 1);
}

double SegmentDrawing::volts_at(double x) const noexcept
{
    const std::size_t place = segment_at(x);
    const Piece& piece = pieces_[place];
    const Segment& segment = tool_.segments[place];
    const double along = std::clamp((x - piece.left) / (piece.right - piece.left), 0.0, 1.0);
    double part = 0.0;
    if (segment.kind == engine::SegmentKind::ramp) {
        part = engine::bent(along, segment.bend);
    } else {
        // It glides there first, and then stays.
        const double wide = piece.right - piece.left;
        const double glide = std::min(wide, segment.glide_s * scale_.per_second);
        part = glide <= 0.0 ? 1.0 : std::min(1.0, (x - piece.left) / glide);
    }
    return piece.from + (piece.to - piece.from) * part;
}

std::optional<std::size_t> SegmentDrawing::end_at(double x, double y) const noexcept
{
    std::optional<std::size_t> nearest;
    double best = reach;
    for (std::size_t n = 0; n < pieces_.size(); ++n) {
        const double away = std::hypot(pieces_[n].right - x, y_of(pieces_[n].to) - y);
        if (away <= best) {
            best = away;
            nearest = n;
        }
    }
    return nearest;
}

engine::Segments SegmentDrawing::with_end_at(std::size_t place, double x, double y) const
{
    engine::Segments changed = tool_;
    Segment& segment = changed.segments.at(place);
    const double volts =
        scale_.high - std::clamp(y / height_, 0.0, 1.0) * (scale_.high - scale_.low);
    segment.level = std::round(volts * 10.0) / 10.0;
    if (segment.kind != engine::SegmentKind::wait && !segment.synced && scale_.per_second > 0.0) {
        const double seconds = (x - pieces_[place].left - least_width) / scale_.per_second;
        segment.time_s = std::clamp(std::round(seconds * 1000.0) / 1000.0, 0.0,
                                    engine::Segments::max_seconds);
    }
    return changed;
}

} // namespace evenflow::app

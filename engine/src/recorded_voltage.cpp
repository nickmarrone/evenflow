// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/recorded_voltage.hpp>

#include "clip_passes.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/automation_span.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/recording.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace evenflow::engine {
namespace {

// Of the travel, or of the whole output. Beside that there is the rounding to ticks.
constexpr double voltage_tolerance = 0.0008;
// More corners than this, for each point of CV, and it moves faster than those (REC-42).
constexpr double most_corners = 1.5;
constexpr double some_corners = 32.0; // however short it is

double value_between(const TapedPoint& a, const TapedPoint& b, double frame)
{
    const auto whole = static_cast<double>(b.frame - a.frame);
    return whole > 0.0 ? std::lerp(a.value, b.value, (frame - static_cast<double>(a.frame)) / whole)
                       : b.value;
}

std::vector<VoltagePoint> merged(std::span<const VoltagePoint> points)
{
    std::vector<VoltagePoint> all;
    for (const VoltagePoint& point : points) {
        const std::size_t count = all.size();
        if (count >= 2 && all[count - 1].tick == point.tick && all[count - 2].tick == point.tick) {
            all.back() = point;
        } else if (count == 0 || all.back() != point) {
            all.push_back(point);
        }
    }
    return all;
}

// What of `points` lies from `from` up to `until`, with what the line is there, counted from it.
std::vector<VoltagePoint> between(std::span<const VoltagePoint> points, Tick from, Tick until)
{
    std::vector<VoltagePoint> part;
    const auto at = [&points](Tick tick, bool before) {
        // Of a jump there, what comes after it at the start of the part, and before it at its end.
        const auto next = before ? std::ranges::lower_bound(points, tick, {}, &VoltagePoint::tick)
                                 : std::ranges::upper_bound(points, tick, {}, &VoltagePoint::tick);
        if (next == points.begin()) {
            return next->value;
        }
        const VoltagePoint& was = *std::prev(next);
        if (next == points.end()) {
            return was.value;
        }
        return std::lerp(was.value, next->value,
                         static_cast<double>(tick - was.tick)
                             / static_cast<double>(next->tick - was.tick));
    };
    if (points.empty() || until <= from) {
        return part;
    }
    part.push_back({.tick = 0, .value = at(from, false)});
    for (const VoltagePoint& point : points) {
        if (point.tick > from && point.tick < until) {
            part.push_back({.tick = point.tick - from, .value = point.value});
        }
    }
    part.push_back({.tick = until - from, .value = at(until, true)});
    return part;
}

// The curve's -1 to 1 is all of the range of what puts it out.
AutomationPoints for_curve(const std::vector<VoltagePoint>& points, const CvRange& range)
{
    AutomationPoints all;
    for (const VoltagePoint& point : points) {
        const double part = (point.value - range.low) / (range.high - range.low);
        all.push_back({.tick = point.tick, .value = std::clamp(2.0 * part - 1.0, -1.0, 1.0)});
    }
    return all;
}

} // namespace

std::vector<VoltagePoint> thinned(std::span<const VoltagePoint> points, double tolerance)
{
    const std::vector<VoltagePoint> all = merged(points);
    if (all.size() < 3) {
        return all;
    }
    std::vector<VoltagePoint> kept{all.front()};
    // The slopes of the lines from the last kept that pass near enough to all since then.
    double low = -std::numeric_limits<double>::infinity();
    double high = std::numeric_limits<double>::infinity();
    const auto start_from = [&](const VoltagePoint& point) {
        kept.push_back(point);
        low = -std::numeric_limits<double>::infinity();
        high = std::numeric_limits<double>::infinity();
    };
    for (std::size_t n = 1; n < all.size(); ++n) {
        const VoltagePoint& point = all[n];
        if (point.tick == all[n - 1].tick) {
            if (std::abs(point.value - all[n - 1].value) <= tolerance) {
                continue; // no jump to speak of, and the next goes by where that came to
            }
            if (kept.back() != all[n - 1]) {
                start_from(all[n - 1]);
            }
            start_from(point);
            continue;
        }
        if (point.tick == kept.back().tick) {
            continue;
        }
        const auto slope = [&](double value) {
            return (value - kept.back().value)
                   / static_cast<double>(point.tick - kept.back().tick);
        };
        if (slope(point.value) < low || slope(point.value) > high) {
            // Not straight to here: as far as the one before.
            start_from(all[n - 1]);
            --n;
            continue;
        }
        low = std::max(low, slope(point.value - tolerance));
        high = std::min(high, slope(point.value + tolerance));
    }
    if (kept.back() != all.back()) {
        kept.push_back(all.back());
    }
    return merged(kept);
}

std::vector<VoltagePoint> Recording::ticks_of(const Stretch& stretch, Tick until,
                                              std::span<const TapedPoint> points) const
{
    const double first = frame_at(stretch, stretch.from, sample_rate_);
    const double last = frame_at(stretch, until, sample_rate_);
    std::vector<VoltagePoint> all;
    const auto put = [&](Tick tick, double value) {
        all.push_back({.tick = std::clamp(tick, stretch.from, until) - stretch.from,
                       .value = value});
    };
    const auto frame_of = [](const TapedPoint& point) { return static_cast<double>(point.frame); };
    auto next = std::ranges::upper_bound(points, first, {}, frame_of);
    if (next == points.begin()) {
        if (next == points.end()) {
            return all;
        }
        put(stretch.from, next->value);
    } else {
        put(stretch.from, next == points.end() ? std::prev(next)->value
                                               : value_between(*std::prev(next), *next, first));
    }
    for (; next != points.end() && frame_of(*next) < last; ++next) {
        // The marks say it to a frame, and the tape exactly, but for what is late where the
        // transport went elsewhere or the tempo changed.
        const double about = tick_at(stretch, frame_of(*next), sample_rate_);
        const double frame = tick_at(stretch, frame_of(*next) + 1.0, sample_rate_) - about;
        const double tick = std::abs(next->tick - about) <= 3.0 * frame ? next->tick : about;
        // Not after the frame that it is on.
        put(static_cast<Tick>(std::floor(tick + 1.0e-6)), next->value);
    }
    if (!all.empty()) {
        const double at_end = next == points.end()     ? all.back().value
                              : next == points.begin() ? next->value
                                                       : value_between(*std::prev(next), *next, last);
        put(until, at_end);
    }
    return all;
}

bool Recording::write_voltage(Project& project, const DestinationSurroundings& around,
                              const RecordedVoltage& voltage, Tick now, Written& written) const
{
    bool too_fast = false;
    const auto* const into_clips = std::get_if<RecordedVoltage::IntoClips>(&voltage.into);
    const auto* const lane = std::get_if<ModulationDestination>(&voltage.into);
    const Modulator* const source =
        into_clips != nullptr ? project.find_modulator(into_clips->source) : nullptr;
    const auto reach = lane != nullptr && project.has(*lane)
                           ? destination_reach(project, around, *lane)
                           : std::nullopt;
    if (!reach && source == nullptr) {
        return true;
    }
    const double whole = source != nullptr ? source->range().high - source->range().low : 1.0;
    bool any = false;
    for (std::size_t n = 0; n < stretches_.size(); ++n) {
        const Stretch& stretch = stretches_[n];
        const Tick until = stretch.until.value_or(now);
        if (until <= stretch.from) {
            continue;
        }
        const std::vector<VoltagePoint> points =
            thinned(ticks_of(stretch, until, voltage.points), voltage_tolerance * whole);
        if (points.empty()) {
            continue;
        }
        const double frames = frame_at(stretch, until, sample_rate_)
                              - frame_at(stretch, stretch.from, sample_rate_);
        if (static_cast<double>(points.size())
            > most_corners * frames / static_cast<double>(cv_point_frames) + some_corners) {
            too_fast = true;
            continue;
        }
        any = true;
        if (reach) {
            AutomationPoints part;
            for (const VoltagePoint& point : points) {
                part.push_back({.tick = point.tick, .value = reach->range.setting_at(point.value)});
            }
            put_automation(project, around, *lane, stretch.from, until, part);
        } else {
            write_into_clips(project, *source, n, until, points);
        }
    }
    if (!any) {
        return !too_fast;
    }
    const std::optional<TrackId> track =
        lane != nullptr ? project.track_of(*lane) : project.modulator_track(into_clips->source);
    if (std::ranges::find(written.tracks, track.value_or(main_track)) == written.tracks.end()) {
        written.tracks.push_back(track.value_or(main_track));
    }
    if (lane != nullptr) {
        std::vector<AmountId> cables;
        for (const ModulationAmount& amount : project.amounts()) {
            if (amount.destination == *lane) {
                cables.push_back(amount.id);
            }
        }
        for (const AmountId cable : cables) {
            project.remove_amount(cable);
        }
    }
    return !too_fast;
}

void Recording::write_into_clips(Project& project, const Modulator& source, std::size_t stretch,
                                 Tick until, std::span<const VoltagePoint> points) const
{
    const Tick begins = stretches_[stretch].from;
    const CvRange range = source.range();
    const ModulatorId id = source.id;
    const std::optional<TrackId> track = project.modulator_track(id);
    if (!track) {
        return;
    }
    // What the clip does from `from` up to `to`, being at `place` when that begins; the last time
    // round counts.
    const auto write = [&](ClipId clip, TimelineClip there, double place, Tick from, Tick to) {
        there.position = from;
        const ClipPath path = path_of(there, project.tempo_map());
        const auto lasts = static_cast<Tick>(
            std::llround(path.curve_at(static_cast<double>(to - from))));
        AutomationPoints curve;
        for (const ClipCurve& each : project.clip_curves(clip)) {
            if (each.source == id && !each.length) {
                curve = *each.points;
            }
        }
        for_each_pass(static_cast<Tick>(std::llround(place)), path.loops, path.loop_begin,
                      path.loop_end, lasts, [&](Tick at, Tick after, Tick length) {
                          const auto song = [&](Tick on) {
                              return from
                                     + static_cast<Tick>(
                                         std::llround(path.on_at(static_cast<double>(on))));
                          };
                          const Tick start = song(after);
                          std::vector<VoltagePoint> part =
                              between(points, start - begins, song(after + length) - begins);
                          for (VoltagePoint& point : part) {
                              point.tick = std::clamp<Tick>(
                                  static_cast<Tick>(std::llround(path.curve_at(
                                      static_cast<double>(start + point.tick - from))))
                                      - after,
                                  0, length);
                          }
                          curve = with_part(curve, ClipCurve::range, 0.0, at, at + length,
                                            for_curve(merged(part), range));
                      });
        project.set_clip_curve(clip, id, std::move(curve));
    };
    // In the Slots, for what the track played from the Grid.
    for (const Span& span : spans_) {
        if (span.stretch != stretch || span.track != *track) {
            continue;
        }
        for (const Piece& piece : span.pieces) {
            const Tick to = std::min(piece.until.value_or(until), until);
            if (to > piece.from && project.find_clip(piece.source)) {
                write(piece.source, piece.clip, piece.place, piece.from, to);
            }
        }
    }
    // And on the Timeline, where what the Grid played is by now as well.
    const auto& tracks = project.tracks();
    const auto on = std::ranges::find(tracks, *track, &Track::id);
    const std::vector<TimelineClip> clips = on != tracks.end() ? on->timeline
                                                               : std::vector<TimelineClip>();
    for (const TimelineClip& clip : clips) {
        const Tick from = std::max(clip.position, begins);
        const Tick to = std::min(clip.end(project.tempo_map()), until);
        if (to <= from || clip.clip.empty()) {
            continue;
        }
        const ClipPath path = path_of(clip, project.tempo_map());
        double place = static_cast<double>(path.start)
                       + path.curve_at(static_cast<double>(from - clip.position));
        if (const auto round = static_cast<double>(path.loop_end - path.loop_begin);
            path.loops && place >= static_cast<double>(path.loop_end) && round > 0.0) {
            place = static_cast<double>(path.loop_begin)
                    + std::fmod(place - static_cast<double>(path.loop_begin), round);
        }
        write(clip.clip->id, clip, place, from, to);
    }
}

} // namespace evenflow::engine

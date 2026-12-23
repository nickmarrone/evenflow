// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the edits of a Lane do to its points (AUT-14 to AUT-18, TED-16), worked out on values.
// Project has the edits themselves.
//
// Outside what is edited the value stays as it was at each tick: where that cuts through a
// line, a point is put at the cut, and the rest of the line keeps its bend exactly.
//
// All of it is along the travel of the Destination, whose range each function is given. None of
// it is for the audio thread.

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <functional>
#include <cstdint>

namespace evenflow::engine {

// What the value does from `from` up to `to`, with ticks counted from `from`. Its first point is
// at 0; none for no points.
[[nodiscard]] AutomationPoints part_of(const AutomationPoints& points,
                                       const DestinationRange& range, Tick from, Tick to);

// With `part` from `from` up to `to` instead of what is there; its ticks are counted from
// `from`, and those not from 0 to the length are left out. With an empty one a straight line goes
// from what comes in to what goes on. Where there are no points yet, the value around it
// is `level`, a setting.
[[nodiscard]] AutomationPoints with_part(const AutomationPoints& points,
                                         const DestinationRange& range, double level, Tick from,
                                         Tick to, const AutomationPoints& part);

// With `length` ticks more at `at`, in which the value stays what it came to (TED-16).
[[nodiscard]] AutomationPoints with_time_inserted(const AutomationPoints& points,
                                                  const DestinationRange& range, Tick at,
                                                  Tick length);

// Without what is from `from` up to `to`; what is after it comes sooner.
[[nodiscard]] AutomationPoints without_time(const AutomationPoints& points,
                                            const DestinationRange& range, Tick from, Tick to);

// Without the points that make little difference (AUT-17): at no tick is the value further than
// `tolerance`, of the travel, from where it was. Only points from `from` to `to` go.
[[nodiscard]] AutomationPoints simplified(const AutomationPoints& points,
                                          const DestinationRange& range, double tolerance,
                                          Tick from, Tick to);

// AUT-15. Each goes between two travels, but for the line, which goes from the one to the other.
enum class AutomationShape : std::uint8_t {
    line,
    sine, // from the middle, up first
    triangle, // from the bottom
    ramp_up,
    ramp_down,
    square, // the top first
};
// Over `length` ticks, for with_part(). As many cycles as given, at least one, but the line has
// none.
[[nodiscard]] AutomationPoints shape_points(AutomationShape shape, int cycles, Tick length,
                                            double low, double high,
                                            const DestinationRange& range);

// The points for a Destination with another range (AUT-18): the same values where the ranges are
// the same, else the same places on the travel.
[[nodiscard]] AutomationPoints converted(AutomationPoints points, const DestinationRange& from,
                                         const DestinationRange& to);

// Puts such a part after what `points` have before `at`, whose last value holds up to there.
void append_part(AutomationPoints& points, const AutomationPoints& part, Tick at);
// With each point at `to` of its tick, which keeps their order. Of several that come to one tick
// the first and the last stay; what comes before tick 0 is at 0.
[[nodiscard]] AutomationPoints with_ticks(AutomationPoints points,
                                          const std::function<Tick(Tick)>& to);
// Points that go round in `length` ticks, as they are from `by` ticks on: what was at `by` is
// at 0.
[[nodiscard]] AutomationPoints turned_by(const AutomationPoints& points,
                                         const DestinationRange& range, Tick length, Tick by);

} // namespace evenflow::engine

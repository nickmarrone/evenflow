// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Which part of a take its track uses (TAKE-9), worked out on values from what the two play:
// the same file, or the same notes, at the same time. Project has the edits of takes.

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <vector>

namespace evenflow::engine {

// From `from` up to `to`.
struct TickSpan {
    Tick from = 0;
    Tick to = 0;
    friend bool operator==(const TickSpan&, const TickSpan&) = default;
};

// Where the two play the same, in order. Sound counts as at the same time to within
// `same_sound` seconds. Where notes differ there is a gap for as long as they last; without a
// note that both have, two clips are the same only if neither has any.
inline constexpr double same_sound = 0.001;
[[nodiscard]] std::vector<TickSpan> same_in(const TimelineClip& a, const TimelineClip& b,
                                            const TempoMap& song);

// Where a clip of the track that is active and heard plays what the take has.
[[nodiscard]] std::vector<TickSpan> parts_in_use(const Track& track, const TimelineClip& take,
                                                 const TempoMap& song);

} // namespace evenflow::engine

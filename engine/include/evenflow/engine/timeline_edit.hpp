// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the edits of a Timeline do to one clip and to its neighbours (TED-3 to TED-8), worked
// out on values. Project has the edits themselves.
//
// What a clip plays stays where it is in time: a clip that is given another start or end plays
// at each tick that is left what it played there before, sample for sample.

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

#include <functional>
#include <optional>
#include <vector>

namespace evenflow::engine {

// How far the edges of a clip can go before what it plays runs out (TED-5): for one with a
// loop, back to tick 0 and as far on as there are ticks.
struct ClipReach {
    Tick first = 0;
    Tick last = 0;
    friend bool operator==(const ClipReach&, const ClipReach&) = default;
};
[[nodiscard]] ClipReach reach_of(const TimelineClip& clip, Tempo tempo);

// The clip from `start` to `end`, which are held to its reach; none if nothing would be left.
// An edge given as it is stays exactly where it is, also one between two ticks (TLN-3).
[[nodiscard]] std::optional<TimelineClip> with_edges(const TimelineClip& clip, Tick start,
                                                     Tick end, Tempo tempo);

// The clip where it is, with what it plays moved on by `by` ticks, or back (TED-6), as far as
// there is something to play.
[[nodiscard]] TimelineClip slipped(const TimelineClip& clip, Tick by, Tempo tempo);

// Takes what is from `from` up to `to` out of a Timeline (TED-4): a clip that is all in there
// goes, one that is partly in there is trimmed, and one that reaches past both ends becomes
// two, of which the second gets its id from `new_id`.
void clear_span(std::vector<TimelineClip>& timeline, Tick from, Tick to, Tempo tempo,
                const std::function<ClipId()>& new_id);

// Whether `next` goes on exactly where `clip` leaves off, so that they play as one (TLN-8).
[[nodiscard]] bool plays_on_into(const TimelineClip& clip, const TimelineClip& next, Tempo tempo);

} // namespace evenflow::engine

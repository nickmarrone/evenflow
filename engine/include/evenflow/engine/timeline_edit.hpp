// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the edits of a Timeline do to one clip and to its neighbours (TED-3 to TED-8), worked
// out on values. Project has the edits themselves.
//
// What a clip plays stays where it is in time: a clip that is given another start or end plays
// at each tick that is left what it played there before, sample for sample.

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {

// How far the edges of a clip can go before what it plays runs out (TED-5): for one with a
// loop, back to tick 0 and as far on as there are ticks.
struct ClipReach {
    Tick first = 0;
    Tick last = 0;
    friend bool operator==(const ClipReach&, const ClipReach&) = default;
};
[[nodiscard]] ClipReach reach_of(const TimelineClip& clip, const TempoMap& song);

// The clip from `start` to `end`, which are held to its reach; none if nothing would be left.
// An edge given as it is stays exactly where it is, also one between two ticks (TLN-3).
[[nodiscard]] std::optional<TimelineClip> with_edges(const TimelineClip& clip, Tick start,
                                                     Tick end, const TempoMap& song);

// The clip where it is, with what it plays moved on by `by` ticks, or back (TED-6), as far as
// there is something to play.
[[nodiscard]] TimelineClip slipped(const TimelineClip& clip, Tick by, const TempoMap& song);

// Takes what is from `from` up to `to` out of a Timeline (TED-4): a clip that is all in there
// goes, one that is partly in there is trimmed, and one that reaches past both ends becomes
// two, of which the second gets its id from `new_id`.
void clear_span(std::vector<TimelineClip>& timeline, Tick from, Tick to, const TempoMap& song,
                const std::function<ClipId()>& new_id);

// The clip cut in two at `at`, both where they were, the second with the same id. None if `at` is
// not inside it.
[[nodiscard]] std::optional<std::pair<TimelineClip, TimelineClip>>
cut_in_two(const TimelineClip& clip, Tick at, const TempoMap& song);

// Moves what a Timeline has from `at` on so much later (TED-16). A clip across it is cut in two,
// of which the second gets its id from `new_id`.
void open_span(std::vector<TimelineClip>& timeline, Tick at, Tick length, const TempoMap& song,
               const std::function<ClipId()>& new_id);
// Moves what is from `to` on to `from`, once clear_span() has made room there.
void close_span(std::vector<TimelineClip>& timeline, Tick from, Tick to);

// Whether `next` goes on exactly where `clip` leaves off, so that they play as one (TLN-8).
[[nodiscard]] bool plays_on_into(const TimelineClip& clip, const TimelineClip& next, const TempoMap& song);

// What an edge that was cut does without: its fade, and at the end the crossfade.
void cut_start(TimelineClip& clip) noexcept;
void cut_end(TimelineClip& clip) noexcept;

// Whether `next` begins where `clip` ends, to the sample.
[[nodiscard]] bool clips_touch(const TimelineClip& clip, const TimelineClip& next, const TempoMap& song);

// How far the crossfade from `clips[n]` into the one after it goes to either side of the cut
// (TED-13): half its length, or less where there is no more audio or another clip would be
// reached. 0 for none.
[[nodiscard]] Tick crossfade_reach(std::span<const TimelineClip> clips, std::size_t n,
                                   const TempoMap& song);

// What a clip plays over its length: from `start` up to its end, or round its loop. In the ticks
// of ClipAutomation, but for the two below.
struct ClipPath {
    Tick start = 0;
    bool loops = false;
    Tick loop_begin = 0;
    Tick loop_end = 0;
    double per_tick = 1.0; // of those in a tick of the Timeline, where the tempo stays
    Tick lasts = 0;        // ticks of the Timeline
    // Those of the curves at so many ticks of the Timeline from its position, and back.
    [[nodiscard]] double curve_at(double on) const;
    [[nodiscard]] double on_at(double curve) const;

    // For a clip that plays at its own speed while the tempo changes.
    std::optional<TempoMap> song{};
    Tick position = 0;
};
[[nodiscard]] ClipPath path_of(const TimelineClip& clip, const TempoMap& song);

// The tempo changes of `song` with those of the clip over its length (TMP-13), so that it plays
// at its own speed: one from each of its Anchors to the next, and again each time it loops. What
// is before it and after it stays as it was. Or why there are none.
struct TakenTempo {
    std::vector<TempoChange> changes;
    std::string refusal;
};
[[nodiscard]] TakenTempo tempo_taken_from(const TimelineClip& clip, const TempoMap& song);

} // namespace evenflow::engine

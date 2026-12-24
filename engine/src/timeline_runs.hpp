// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A track's Timeline as compiled: what sounds from which tick to which.

#include "clip_player.hpp"

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

// The clips of a Timeline that sound, in order, with those that go on exactly where the one
// before leaves off made one with it (TLN-8), which keeps the id of the first. What the
// Timeline has is thus the same to the engine whether or not it is cut into pieces. A clip
// that is not active or has no file is left out (TLN-9). Whether clips that are not
// stretched touch is up to the tempo.
[[nodiscard]] std::vector<TimelineClip> joined_clips(std::span<const TimelineClip> clips,
                                                     const TempoMap& song);

// Those, with what is heard of them in their crossfades (TED-13): each begins where the
// crossfade into it does, and the one before goes on to where that ends.
struct CrossfadedClip {
    TimelineClip clip;
    Tick over = 0; // how long the crossfade into it is, or 0 for none
    Crossfade::Shape shape = Crossfade::Shape::equal_power;
    bool gives_way = false; // there is one out of it
};
[[nodiscard]] std::vector<CrossfadedClip> with_crossfades(std::vector<TimelineClip> clips,
                                                          const TempoMap& song);

// The clips of `timeline` that `joined` is made of, of which `placed` is what is heard, with
// crossfades. None if they have no curve (CLM-1).
[[nodiscard]] std::vector<ClipPiece> pieces_of(std::span<const TimelineClip> timeline,
                                               const TimelineClip& joined,
                                               const TimelineClip& placed, const TempoMap& song);

// One of those, to be played from `start`.
struct TimelineRun {
    static constexpr Tick by_itself = std::numeric_limits<Tick>::max();

    ClipNode clip;
    Tick start = 0;
    // Where it ends: no later than the next begins (TLN-5), or by_itself for an audio clip
    // that is not stretched, which does once its frames have been played (TLN-3).
    Tick end = by_itself;
    // Over how long the one before gives way to it, from `start` on (TED-13), or 0.
    Tick crossfade = 0;
    Crossfade::Shape shape = Crossfade::Shape::equal_power;
};

class TimelineRuns {
public:
    // In order of `start`, which no two share.
    void add(TimelineRun run) { runs_.push_back(std::move(run)); }
    // Once all are there.
    void finish();

    [[nodiscard]] std::span<const TimelineRun> all() const noexcept EVENFLOW_REALTIME
    {
        return runs_;
    }
    // The one that sounds at `tick`, by its ticks: null if none does.
    [[nodiscard]] const TimelineRun* at(Tick tick) const noexcept EVENFLOW_REALTIME;
    // The position of the first that starts at `tick` or later.
    [[nodiscard]] std::size_t first_from(Tick tick) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] const ClipNode* find(ClipId id) const noexcept EVENFLOW_REALTIME;
    // Whether any of them is read from the disk as it plays (DSK-6).
    [[nodiscard]] bool any_from_disk() const noexcept EVENFLOW_REALTIME { return from_disk_; }

private:
    std::vector<TimelineRun> runs_;
    std::vector<std::pair<ClipId, std::size_t>> by_id_; // sorted
    bool from_disk_ = false;
};

} // namespace evenflow::engine

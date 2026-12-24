// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Decides what a Track plays of its Timeline: what is there where the transport is (TLN-6,
// TLN-7, TR-16). ClipPlayer plays it.

#include "clip_player.hpp"
#include "timeline_runs.hpp"

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// It keeps no more than what it has made sound: what is to sound is looked up in each block,
// so a newer graph (RT-2) carries it over as it is.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class TimelineFollower {
public:
    // What sounds may be other than what is there now: after an edit, or when the track has
    // come back to its Timeline. The next block puts that right, and leaves alone what is
    // as it should be.
    void look_again() noexcept EVENFLOW_REALTIME { looks_again_ = true; }

    // Finds what starts and stops in `block`, and tells `sound`, whose block has begun.
    void begin_block(const TransportBlock& block, const TimelineRuns& runs,
                     ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    // Then, once all is known that happens in it: what to get ready for after the block.
    static void look_ahead(const TransportBlock& block, const TimelineRuns& runs,
                           ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    // The Track goes back to its Timeline on `frame` of the block, which is at `tick`, from the
    // Grid, whose clip gives way (GRID-64).
    void join(const TransportBlock& block, Tick tick, std::size_t frame, const TimelineRuns& runs,
              ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    // Gets ready what the Timeline has at `at`, to start there in `lead` frames.
    static void look_to(const TickPosition& at, const SongRate& rate,
                        const std::optional<LoopRange>& loop, std::size_t lead,
                        const TimelineRuns& runs, ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    // Whether there is something to get ready for that.
    [[nodiscard]] static bool plays_from_disk(const TimelineRuns& runs, Tick at) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] static bool takes_time(const TimelineRuns& runs, Tick at) noexcept
        EVENFLOW_REALTIME;

private:
    // Asks for what comes from the disk in the next seconds, also after the return of a loop
    // range (DSK-3, DSK-6).
    static void ask_ahead(const TransportBlock& block, const TimelineRuns& runs) noexcept
        EVENFLOW_REALTIME;
    // Has the right thing sound on the first frame that plays, if it began before that.
    void look_up(const TransportBlock& block, Tick now, std::size_t frame,
                 const TimelineRuns& runs, ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    // What starts and ends in the block from tick `from` on.
    void go_on(const TransportBlock& block, Tick from, const TimelineRuns& runs,
               ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    // Whether what sounds is `run` where it is to be, `into` it.
    [[nodiscard]] bool is_right(const TimelineRun& run, const Into& into, const SongRate& rate,
                                const ClipPlayer& sound) const noexcept EVENFLOW_REALTIME;
    void start(const TimelineRun& run, std::size_t frame, Tick tick, const Into& into,
               const SongRate& rate, std::size_t since,
               ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    void stop(std::size_t frame, Tick tick, ClipPlayer& sound) noexcept EVENFLOW_REALTIME;

    bool looks_again_ = true;
    // What it has started and not stopped.
    bool plays_ = false;
    ClipId clip_{};
    Tick ends_at_ = TimelineRun::by_itself;
    // For a clip that is not stretched: the frames until its end from the start of the block,
    // where it began, and the frame of its audio it began with.
    std::int64_t frames_left_ = 0;
    Tick start_ = 0;
    std::size_t first_frame_ = 0;
};

} // namespace evenflow::engine

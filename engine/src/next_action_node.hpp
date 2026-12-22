// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A clip's Next Action as compiled: every clip it can lead to is known, but for a choice
// at random, which is drawn as the clip plays.

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

struct ClipNode;

struct NextActionNode {
    struct Choice {
        // any and other: one of the run, or one but this.
        enum class Kind : std::uint8_t { play_on, stop, launch, any, other };
        Kind kind = Kind::play_on;
        ClipId clip{}; // for launch
        friend bool operator==(const Choice&, const Choice&) noexcept = default;
    };
    bool on = false;
    Choice a;
    Choice b;
    double chance = 1.0; // of a
    int times = 1;
    Tick length = 0; // how long after the launch it is due; 0: linked (NEXT-5)
    // The run: where its first clip is among the track's, and how many it has.
    std::size_t run_first = 0;
    std::size_t run_count = 0;

    friend bool operator==(const NextActionNode&, const NextActionNode&) noexcept = default;
};

// UI thread. `clips` are the track's as compiled, one for each Slot that is filled, in
// their order.
void compile_next_actions(const Project& project, const Track& track, std::span<ClipNode> clips);

// What `clip` does in the end: play_on, stop, or launch. The same `draw` of the same clip
// always comes out the same (NEXT-14).
[[nodiscard]] NextActionNode::Choice draw_next(const ClipNode& clip,
                                               std::span<const ClipNode> clips,
                                               std::uint64_t draw) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine

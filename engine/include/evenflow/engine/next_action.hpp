// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>

#include <cstdint>
#include <optional>

namespace evenflow::engine {

enum class SceneId : std::uint64_t;

// What a Next Action may do (NEXT-3).
enum class NextChoice : std::uint8_t {
    play_on,  // nothing, and the time starts again
    stop,     // the track stops
    again,    // the clip starts again
    previous, // the clip above in the run, or from the first the last
    next,     // the one below, or from the last the first
    first,
    last,
    any,   // one of the run at random
    other, // the same, but not this one
    jump,  // the clip in the Scene named
};

// What plays after a clip, without anyone touching the Grid (NEXT-1).
struct NextAction {
    struct Choice {
        NextChoice what = NextChoice::play_on;
        SceneId scene{}; // for jump
        friend bool operator==(const Choice&, const Choice&) noexcept = default;
    };
    static constexpr int max_times = 999;

    bool on = false;
    Choice a{.what = NextChoice::next};
    Choice b{};
    int chance = 100; // of a, in percent (NEXT-2)
    // When it is due (NEXT-5): once the clip has played through so many times, or, fixed,
    // so long after its launch, without a length a bar.
    bool fixed = false;
    int times = 1;
    std::optional<Tick> length{};

    friend bool operator==(const NextAction&, const NextAction&) noexcept = default;
};

// Whether its numbers are within their ranges.
[[nodiscard]] constexpr bool valid(const NextAction& action) noexcept
{
    return action.chance >= 0 && action.chance <= 100 && action.times >= 1
           && action.times <= NextAction::max_times && (!action.length || *action.length > 0);
}

} // namespace evenflow::engine

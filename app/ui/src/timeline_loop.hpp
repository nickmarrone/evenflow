// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// How a clip of the Timeline goes through its loop (TLN-4): between ticks of the Timeline from
// its start on, and places in the clip.

#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

namespace evenflow::app {

struct TimelineLoop {
    engine::Tick first = 0; // the first tick of the clip that plays
    engine::Tick begin = 0; // where the loop starts
    engine::Tick span = 0;  // how long a pass is; 0 without a loop

    // For a clip that is not stretched, nothing: it has no ticks.
    [[nodiscard]] static TimelineLoop of(const engine::TimelineClip& placed)
    {
        if (placed.clip.midi()) {
            const engine::MidiClip& clip = *placed.clip.midi();
            return {.first = clip.start,
                    .begin = clip.loop_begin(),
                    .span = clip.loop
                                ? std::max<engine::Tick>(clip.loop_end() - clip.loop_begin(), 0)
                                : 0};
        }
        const engine::AudioClip& clip = *placed.clip.audio();
        if (!clip.stretch) {
            return {};
        }
        const engine::Tick begin = clip.loop_start.value_or(clip.start_tick);
        const engine::Tick end = clip.end_tick.value_or(begin);
        return {.first = clip.start_tick,
                .begin = begin,
                .span = clip.loop
                            ? std::max<engine::Tick>(clip.loop_length.value_or(end - begin), 0)
                            : 0};
    }

    // The place in the clip that plays `into` ticks after its start.
    [[nodiscard]] double place(double into) const
    {
        const double at = static_cast<double>(first) + into;
        const auto start = static_cast<double>(begin);
        const auto pass = static_cast<double>(span);
        return span == 0 || at < start + pass ? at : start + std::fmod(at - start, pass);
    }
    // The other way round: how long after its start it first plays a place. None if it never
    // does, but for its end, which this does not know.
    [[nodiscard]] std::optional<double> into(double at) const
    {
        const auto start = static_cast<double>(begin);
        const double pass_end = start + static_cast<double>(span);
        const auto from = static_cast<double>(first);
        if (span > 0 && (at >= pass_end || (at < from && at < start))) {
            return std::nullopt;
        }
        if (at >= from) {
            return at - from;
        }
        return span > 0 ? std::optional(pass_end - from + at - start) : std::nullopt;
    }
};

} // namespace evenflow::app

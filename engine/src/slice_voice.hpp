// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Stretched voices in Slices (AUD-61): the clip is cut, and each slice plays at its own speed
// and pitch from its musical position.

#include "audio_player.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace evenflow::engine {

// Where a slice begins: at `tick` of the clip with frame `frame` of the audio.
struct SliceStart {
    double tick = 0.0;
    double frame = 0.0; // a whole one
    // How far a groove moves it (GRV-6), times the Project's amount: never past its neighbours.
    double moved = 0.0;
    [[nodiscard]] double at(double groove_amount) const noexcept EVENFLOW_REALTIME
    {
        return tick + groove_amount * moved;
    }
    friend bool operator==(const SliceStart&, const SliceStart&) noexcept = default;
};

// How a clip is cut. Immutable once compiled, like the StretchPlan it belongs to.
struct SlicePlan {
    // One after another, from the clip's first tick that plays to its end, which is the last of
    // these. Those of a loop begin and end with one.
    std::vector<SliceStart> starts;
    std::size_t loop_first = 0; // of `starts`: what plays after the loop's end
    std::size_t loop_end = 0;   // where that is
    double length = 1.0;        // the share of its time that a slice sounds, up to 1 (AUD-63)
    bool fill = true;
    bool grooved = false; // some of them are moved
    double fade = 0.0; // frames: the longest from one slice to the next

    friend bool operator==(const SlicePlan&, const SlicePlan&) noexcept = default;
};

// Cuts `clip`, whose StretchPlan is `plan` but for this; its audio plays at `rate`.
[[nodiscard]] SlicePlan slice(const AudioClip& clip, const StretchPlan& plan, double frame_scale,
                              std::size_t frames, double rate, const Groove* groove = nullptr,
                              Tick groove_begins = 0);

// Adds the voice's next `frames` frames to `left` and `right`, and clears it when it is over.
// Where the clip runs at exactly its own speed it plays its file directly (AUD-64).
void render_slices(Voice& voice, double* left, double* right, std::size_t frames,
                   std::size_t fade_frames, const Pace& pace) noexcept EVENFLOW_REALTIME;

// What of the audio, `size` frames of it, is read from tick `from` to tick `to`, which are
// `frames` frames apart, `from` inside the loop. `voice`, if there is one, is at `from`.
[[nodiscard]] FrameSpans slices_between(const StretchPlan& plan, std::size_t size,
                                        const Voice* voice, double from, double to,
                                        std::size_t frames, double groove_amount) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine

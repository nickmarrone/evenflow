// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Stretched voices in Smooth (AUD-30): the clip's audio goes through a
// StretchEngine in the order the Anchors and the loop play it, and the engine's
// output is what the track hears.

#include "audio_player.hpp"
#include "pace.hpp"

#include <evenflow/engine/realtime.hpp>

#include <cstddef>

namespace evenflow::engine {

// Where a stretched voice is in its clip at its next frame, in ticks, inside
// the loop if it has one.
[[nodiscard]] double stretched_tick(const Voice& voice) noexcept EVENFLOW_REALTIME;

// Makes `voice`, stretched and at tick `tick` of its clip (inside its loop),
// play through `stretcher` from the next frame it renders. The stretcher is
// filled first with what comes before `tick` (the audio there if
// `lead_with_audio`, else silence) and its start delay is dropped, so the
// voice's first frame is the audio at `tick` (AUD-34).
void start_high_quality(Voice& voice, Stretcher& stretcher, double tick,
                        bool lead_with_audio) noexcept EVENFLOW_REALTIME;

// Goes one step on, about what a block takes, with what `voice`'s stretcher needs
// before it gives the voice's first frame, at the Transport's speed: it leaves the
// step to be done after the block (Stretcher::leave_step()) and finishes the one
// before. Returns whether it is ready, for blocks of `frames` frames. Whatever is
// not done when the voice is first rendered is done then. The sound is the same,
// unless the speed has changed since: then the voice takes that up as it does any
// change.
bool prepare_high_quality(Voice& voice, std::size_t frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME;

// After a block: where a high-quality voice has less than `frames` frames ready for the
// next, leaves the step that makes more (Stretcher::leave_step()), at the
// Transport's speed now. At most one is left at a time, and whether one is depends
// on nothing but where the voice is, so the sound does not depend on who does it or
// when (ADR 0016). Does nothing for any other voice.
void feed_ahead(Voice& voice, std::size_t frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME;

// Adds the next `frames` frames of a high-quality voice to `left` and
// `right`; `pace` is the Transport's speed. Clears the voice (giving
// back its stretcher) once it has ended or faded out.
//
// Where the voice runs at exactly its own speed it plays its source directly
// (AUD-32), crossfading to and from the stretcher's output over `fade_frames`
// (Voice::direct). The stretcher is fed all the while, so it is ready the
// moment the tempo moves away. Only where the plan lets it rest (StretchPlan::rests) it is
// not: then the source goes on at the tempo's speed until the stretcher is ready, always as
// many frames later, whoever does its steps and when.
void render_high_quality(Voice& voice, double* left, double* right, std::size_t frames,
                         std::size_t fade_frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME;

// Clears `voice`, giving back its stretcher if it has one.
void clear_voice(Voice& voice) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine

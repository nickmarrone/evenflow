// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The delay in a loop of Sends (LAT-5): what goes into it comes out one block of
// the audio device later, whatever the length of the blocks it is rendered in, if
// none is longer than that.
//
// What comes out in a block is known before anything is rendered, and what goes in
// is put in once everything is. So a loop needs no order among the tracks, and its
// length depends on neither that nor the number of threads.
//
// The UI thread makes the room (prepare()); the audio thread moves the sound
// through it.

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace evenflow::engine {

class LoopDelay {
public:
    // UI thread, while it is not played: gives it a delay of `frames` frames, with
    // silence in it. Allocates.
    void prepare(std::size_t frames)
    {
        left_.assign(frames, 0.0);
        right_.assign(frames, 0.0);
        position_ = 0;
        quiet_ = frames;
    }

    // Replaces the sound in it by silence.
    void clear() noexcept EVENFLOW_REALTIME
    {
        std::fill(left_.begin(), left_.end(), 0.0);
        std::fill(right_.begin(), right_.end(), 0.0);
        quiet_ = left_.size();
    }

    // Whether only silence comes out for as long as only silence goes in.
    [[nodiscard]] bool drained() const noexcept EVENFLOW_REALTIME { return quiet_ >= left_.size(); }

    // Audio thread: calls `take(n, left, right)` with each of the `frames` frames that
    // come out now.
    template <class Take>
    void read(std::size_t frames, Take&& take) const noexcept EVENFLOW_REALTIME
    {
        std::size_t at = position_;
        for (std::size_t n = 0; n < frames; ++n) {
            take(n, left_[at], right_[at]);
            at = next(at);
        }
    }

    // Audio thread, after that: puts the next `frames` frames in, in their place.
    void write(const double* left, const double* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < frames; ++n) {
            left_[position_] = left[n];
            right_[position_] = right[n];
            position_ = next(position_);
            quiet_ = left[n] == 0.0 && right[n] == 0.0 ? std::min(quiet_ + 1, left_.size()) : 0;
        }
    }

    // Audio thread: the same with silence, while drained().
    void skip(std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        if (!left_.empty()) {
            position_ = (position_ + frames) % left_.size();
        }
    }

    // Audio thread: goes on with the sound in `old`, which has the same delay, and
    // leaves silence there. Nothing is allocated or freed.
    void take_over_from(LoopDelay& old) noexcept EVENFLOW_REALTIME { std::swap(*this, old); }

private:
    [[nodiscard]] std::size_t next(std::size_t at) const noexcept EVENFLOW_REALTIME
    {
        return at + 1 == left_.size() ? 0 : at + 1;
    }

    // The last frames that went in. The one at `position_` is the oldest, which
    // comes out next, and the next one to go in takes its place.
    std::vector<double> left_;
    std::vector<double> right_;
    std::size_t position_ = 0;
    std::size_t quiet_ = 0; // how many of the last ones are silent, at most all
};

} // namespace evenflow::engine

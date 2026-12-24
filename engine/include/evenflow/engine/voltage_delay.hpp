// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A delay of a whole number of frames for what the devices on a CV output put
// out, so that it leaves with the audio of the same musical time (CV-6, LAT-1).
//
// The UI thread makes the room (prepare()); the audio thread moves the voltage
// through it. A voltage cannot fade as sound does: a gate would fire late and a
// pitch would glide. So when a newer graph's delay takes over from an older one's
// (take_over_from()) and is longer, the output holds its voltage until the rest
// is due, and goes on without a repeat; if it is shorter, the output jumps to
// what is due (LAT-2).

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <utility>
#include <vector>

namespace evenflow::engine {

class VoltageDelay {
public:
    // UI thread, before it is played: gives it a delay of `frames` frames, with
    // 0 V in it. Allocates. One that was never prepared changes nothing.
    void prepare(std::size_t frames)
    {
        ring_.assign(std::bit_ceil(frames + 1), 0.0);
        wanted_ = frames;
        delay_ = frames;
        position_ = 0;
        hold_ = 0;
    }

    // UI thread, while it is not played: replaces what it holds by 0 V.
    void clear() noexcept
    {
        std::fill(ring_.begin(), ring_.end(), 0.0);
        delay_ = wanted_;
        hold_ = 0;
    }

    // Audio thread, after take_over_from(): a shorter delay waits `frames` frames before it
    // counts, and the old one plays on until then (LAT-8).
    void hold(std::size_t frames) noexcept EVENFLOW_REALTIME { hold_ = std::max(hold_, frames); }

    // Audio thread: delays the next `frames` frames, in place.
    void process(double* volts, std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        if (ring_.empty()) {
            return;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            ring_[position_] = volts[n];
            // One frame later each frame is the same voltage again.
            if (hold_ > 0) {
                --hold_;
            } else {
                delay_ = std::min(delay_ + 1, wanted_);
            }
            volts[n] = ring_[(position_ - delay_) & (ring_.size() - 1)];
            position_ = (position_ + 1) & (ring_.size() - 1);
        }
    }

    // Audio thread, on one that has not played yet: goes on from what `old` last
    // put out, with what it still holds. The two swap their room if the old one's
    // is enough, so nothing is allocated or freed. `old` is not to be played again.
    void take_over_from(VoltageDelay& old) noexcept EVENFLOW_REALTIME
    {
        if (ring_.empty() || old.ring_.empty()) {
            return;
        }
        hold_ = old.hold_;
        if (old.ring_.size() >= ring_.size()) {
            std::swap(ring_, old.ring_);
            position_ = old.position_;
            delay_ = old.delay_;
            return;
        }
        // The last frames that went into the old one, which are all it knows.
        const std::size_t known = old.ring_.size();
        for (std::size_t n = 0; n < known; ++n) {
            ring_[n] = old.ring_[(old.position_ + n) & (known - 1)];
        }
        position_ = known;
        delay_ = old.delay_;
    }

private:
    // The last frames that went in, a power of two of them.
    std::vector<double> ring_;
    std::size_t position_ = 0; // where the next one goes
    std::size_t wanted_ = 0;   // the delay it was made for
    std::size_t delay_ = 0;    // the one heard, which grows to that while it holds
    std::size_t hold_ = 0;     // frames until it may shrink
};

} // namespace evenflow::engine

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A delay of a whole number of frames, which latency compensation puts on a path
// that would arrive too early (LAT-1).
//
// The UI thread makes the room (prepare()); the audio thread moves the sound
// through it. The delay is fixed, until a newer graph's line takes over from an
// older one's (take_over_from()): the sound then goes on, and if the two delays
// differ, it fades from the old to the new one (LAT-2). A longer delay may ask
// for sound from before the line began, which nobody kept; it then fades in as
// soon as there is some, after a short silence. A line that may get a longer delay
// later is given room for it, and then keeps enough of the past to have no silence.

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <utility>
#include <vector>

namespace evenflow::engine {

template <std::size_t Channels>
class DelayLine {
public:
    // UI thread, before the line is played: gives it a delay of `frames` frames,
    // with silence in it. Allocates. A line with no delay needs no room, and
    // leaves what goes through it as it is. With `room` it keeps the last `room` frames
    // all the same.
    void prepare(std::size_t frames, std::size_t room = 0)
    {
        const std::size_t kept = std::max(frames, room);
        ring_.assign(kept == 0 ? 0 : std::bit_ceil(kept + 1), Frame{});
        wanted_ = frames;
        forget();
    }

    // Replaces the sound in it by silence.
    void clear() noexcept EVENFLOW_REALTIME
    {
        std::fill(ring_.begin(), ring_.end(), Frame{});
        forget();
    }

    // The delay it has, or is about to fade to, in frames.
    [[nodiscard]] std::size_t delay() const noexcept EVENFLOW_REALTIME { return wanted_; }

    // Audio thread, after take_over_from(): a change of delay waits `frames` frames before
    // it fades. The old delay plays on until then.
    void hold(std::size_t frames) noexcept EVENFLOW_REALTIME { hold_ = std::max(hold_, frames); }

    // Whether only silence comes out for as long as only silence goes in. skip()
    // then does what process() would.
    [[nodiscard]] bool drained() const noexcept EVENFLOW_REALTIME
    {
        return !fading_ && quiet_ >= std::max(delay_, wanted_);
    }

    // Whether what comes out went in since the line began, rather than being the
    // silence it had then.
    [[nodiscard]] bool filled() const noexcept EVENFLOW_REALTIME { return known_ >= wanted_; }

    // Whether it has no room, so that process() leaves everything as it is.
    [[nodiscard]] bool passes_through() const noexcept EVENFLOW_REALTIME { return ring_.empty(); }

    // Audio thread: delays the next `frames` frames of every channel, in place. A
    // change of delay fades over `fade_frames` frames.
    void process(const std::array<double*, Channels>& channels, std::size_t frames,
                 std::size_t fade_frames) noexcept EVENFLOW_REALTIME
    {
        if (ring_.empty()) {
            return;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            if (hold_ > 0) {
                --hold_;
            } else if (!fading_ && delay_ != wanted_) {
                fading_ = true;
                next_ = wanted_;
                faded_ = 0;
                fade_length_ = std::max<std::size_t>(fade_frames, 1);
                wait_ = next_ - std::min(next_, known_);
            }
            Frame in;
            for (std::size_t c = 0; c < Channels; ++c) {
                in[c] = channels[c][n];
            }
            write(in);
            Frame out = ago(delay_);
            if (fading_) {
                // The old delay goes down to silence in a straight line; the new
                // one comes up in another, as soon as its sound is known.
                ++faded_;
                const auto length = static_cast<double>(fade_length_);
                const double down =
                    1.0 - static_cast<double>(std::min(faded_, fade_length_)) / length;
                const double up =
                    static_cast<double>(faded_ - std::min(faded_, wait_)) / length;
                const Frame& next = ago(next_);
                for (std::size_t c = 0; c < Channels; ++c) {
                    out[c] = down * out[c] + up * next[c];
                }
                if (faded_ == wait_ + fade_length_) {
                    delay_ = next_;
                    fading_ = false;
                }
            }
            for (std::size_t c = 0; c < Channels; ++c) {
                channels[c][n] = out[c];
            }
        }
    }

    // Audio thread, while drained(): `frames` frames of silence go in, and as
    // many come out.
    void skip(std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        delay_ = wanted_;
        hold_ -= std::min(hold_, frames);
        // More silence changes nothing once the line holds nothing else.
        for (std::size_t n = 0; n < frames && quiet_ < ring_.size(); ++n) {
            write(Frame{});
        }
        known_ = std::min(known_ + frames, ring_.size());
    }

    // Audio thread, on a line that has not played yet: goes on with the sound in
    // `old` and how it was heard, and from there to this line's own delay. `old` is
    // left with no sound and no delay. The two swap their room if the old one's is
    // enough, so nothing is allocated or freed.
    void take_over_from(DelayLine& old) noexcept EVENFLOW_REALTIME
    {
        const bool all_quiet = old.quiet_ == old.ring_.size();
        if (old.ring_.size() >= ring_.size()) {
            std::swap(ring_, old.ring_);
            position_ = old.position_;
        } else {
            for (std::size_t n = 0; n < old.known_; ++n) {
                ring_[n] = old.ago(old.known_ - 1 - n);
            }
            position_ = old.known_;
        }
        known_ = old.known_;
        quiet_ = all_quiet ? ring_.size() : old.quiet_;
        delay_ = old.delay_;
        next_ = old.next_;
        fading_ = old.fading_;
        faded_ = old.faded_;
        fade_length_ = old.fade_length_;
        wait_ = old.wait_;
        hold_ = old.hold_;
        old.wanted_ = 0;
        old.forget();
    }

private:
    using Frame = std::array<double, Channels>;

    void forget() noexcept EVENFLOW_REALTIME
    {
        delay_ = wanted_;
        next_ = wanted_;
        position_ = 0;
        known_ = 0;
        quiet_ = ring_.size();
        fading_ = false;
        hold_ = 0;
    }

    void write(const Frame& in) noexcept EVENFLOW_REALTIME
    {
        ring_[position_] = in;
        position_ = (position_ + 1) & (ring_.size() - 1);
        known_ = std::min(known_ + 1, ring_.size());
        const bool silent = std::all_of(in.begin(), in.end(), [](double x) { return x == 0.0; });
        quiet_ = silent ? std::min(quiet_ + 1, ring_.size()) : 0;
    }

    // The frame written `frames` frames before the last one.
    [[nodiscard]] const Frame& ago(std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        return ring_[(position_ - 1 - frames) & (ring_.size() - 1)];
    }

    // The last frames that went in: a power of two of them, or none on a line
    // that never had a delay.
    std::vector<Frame> ring_;
    std::size_t position_ = 0; // where the next one goes
    std::size_t known_ = 0;    // how many went in, at most all of them
    std::size_t quiet_ = 0;    // how many of the last ones are silent, at most all

    std::size_t wanted_ = 0; // the delay the line was made for
    std::size_t delay_ = 0;  // the one heard, on its way out while fading
    std::size_t next_ = 0;   // the one fading in
    bool fading_ = false;
    std::size_t faded_ = 0; // frames of the fade so far
    std::size_t fade_length_ = 1;
    std::size_t wait_ = 0; // frames of it before `next_` comes in
    std::size_t hold_ = 0; // frames until a change may begin
};

} // namespace evenflow::engine

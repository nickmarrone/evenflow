// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the CV modules share that go round in cycles or steps: the LFO, the step sequencer and
// the random one.

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace evenflow::engine {

// How many cycles have ended, and how far it is into the one it is in.
struct CvCycle {
    // A little ahead of where it is, so that rounding never makes an edge a frame late: much
    // less than a frame, even in the longest cycle.
    static constexpr double ahead = 2.0e-9;

    double phase = 0.0; // from 0 to below 1
    std::int64_t cycle = 0;

    void move(double cycles) noexcept EVENFLOW_REALTIME
    {
        phase += cycles;
        const double ended = std::floor(phase);
        phase -= ended;
        cycle += static_cast<std::int64_t>(ended);
    }
    [[nodiscard]] CvCycle after(double cycles) const noexcept EVENFLOW_REALTIME
    {
        CvCycle there = *this;
        there.move(cycles);
        return there;
    }

    // Where the song is, in cycles of that length.
    [[nodiscard]] static CvCycle in_song(const LfoCycle& length, const ModulationTime& time)
        noexcept EVENFLOW_REALTIME
    {
        const Tick ticks = length.ticks(time.ticks_per_bar);
        const Tick tick = std::max<Tick>(time.counted(length.bars > 0), 0);
        return CvCycle{.cycle = tick / ticks}.after(
            (static_cast<double>(tick % ticks) + time.into_tick) / static_cast<double>(ticks));
    }
    // Whether it is anywhere else than there.
    [[nodiscard]] bool is_off(const CvCycle& there) const noexcept EVENFLOW_REALTIME
    {
        return std::abs(static_cast<double>(there.cycle - cycle) + (there.phase - phase))
               > 1.0e-6;
    }

    // Ends the stretch at the last frame before a corner that is `corner` of a cycle ahead, or
    // at the first after it if there is none in between. Moves on by `pace` a frame.
    static void cut_at(CvStretch& stretch, double corner, double pace) noexcept EVENFLOW_REALTIME
    {
        if (pace > 0.0 && corner < pace * static_cast<double>(stretch.length())) {
            stretch.cut(std::max<std::int64_t>(
                1, static_cast<std::int64_t>(std::floor(corner / pace + 1.0e-6))));
        }
    }
    // How far it gets in the stretch, but not over the corner.
    [[nodiscard]] static double way(const CvStretch& stretch, double corner, double pace) noexcept
        EVENFLOW_REALTIME
    {
        return std::max(0.0, std::min(pace * static_cast<double>(stretch.length()),
                                      corner - 2.0 * ahead));
    }
};

// A module's own output as it was last planned, and what is left of a change that would have
// clicked: that is added, and gone in a few milliseconds.
class CvTrail {
public:
    void prepare(double sample_rate) noexcept
    {
        whole_ = std::max<std::int64_t>(1, std::llround(0.005 * sample_rate));
    }
    // To the frame that is `frames` after the last. Before anything else in a stretch.
    void move(std::int64_t frames) noexcept EVENFLOW_REALTIME
    {
        now_ = length_ == 0 ? to_
                            : from_
                                  + (to_ - from_) * static_cast<double>(std::min(frames, length_))
                                        / static_cast<double>(length_);
        const std::int64_t left = std::max<std::int64_t>(0, frames_ - frames);
        leaving_ = frames_ > 0 ? leaving_ * static_cast<double>(left) / static_cast<double>(frames_)
                               : 0.0;
        frames_ = left;
    }
    // Where the output is, what is left of a change included.
    [[nodiscard]] double now() const noexcept EVENFLOW_REALTIME { return now_; }
    // It goes over from there to `to`.
    void leave(double to) noexcept EVENFLOW_REALTIME
    {
        leaving_ = now_ - to;
        frames_ = whole_;
    }
    void forget() noexcept EVENFLOW_REALTIME { frames_ = 0; }
    [[nodiscard]] bool settled() const noexcept EVENFLOW_REALTIME { return frames_ == 0; }
    // The stretch ends where nothing of it is left.
    void cut(CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        if (frames_ > 0) {
            stretch.cut(frames_);
        }
    }
    // The output of the stretch, to which it adds what is left. Those are its ends.
    struct Ends {
        double from = 0.0;
        double to = 0.0;
    };
    Ends plan(std::int64_t length, double from, double to) noexcept EVENFLOW_REALTIME
    {
        if (frames_ > 0) {
            from += leaving_;
            to += leaving_ * static_cast<double>(std::max<std::int64_t>(0, frames_ - length))
                  / static_cast<double>(frames_);
        }
        from_ = from;
        to_ = to;
        length_ = length;
        return {.from = from, .to = to};
    }

private:
    std::int64_t whole_ = 1;
    double now_ = 0.0;
    double from_ = 0.0;
    double to_ = 0.0;
    std::int64_t length_ = 0;
    double leaving_ = 0.0;
    std::int64_t frames_ = 0;
};

} // namespace evenflow::engine

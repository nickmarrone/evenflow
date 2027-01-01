// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The gates that tell of the voltage of a module (TOOL-66): on while it goes up, on while it goes
// down, and a trigger at the end of each cycle.

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace evenflow::engine {

// The outputs of an LFO and an envelope.
struct SlopeOutput {
    static constexpr std::size_t value = 0;
    static constexpr std::size_t rise = 1;
    static constexpr std::size_t fall = 2;
    static constexpr std::size_t end = 3;
    static constexpr std::size_t count = 4;

    [[nodiscard]] static constexpr const char* name(std::size_t output) noexcept
    {
        constexpr std::array<const char*, count> names{"", "Rise", "Fall", "EOC"};
        return output < count ? names[output] : "";
    }
};

// A gate that a module strikes by itself, for a short time.
class CvPulse {
public:
    static constexpr double usual_seconds = 0.005;

    // Off the audio thread.
    void prepare(double sample_rate, double seconds = usual_seconds)
    {
        whole_ = std::max<std::int64_t>(1, std::llround(seconds * sample_rate));
    }
    // At the start of each run.
    void go_on(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        left_ = std::max<std::int64_t>(0, left_ - stretch.elapsed());
    }
    // If it is on, it falls for no time first.
    void strike() noexcept EVENFLOW_REALTIME
    {
        falls_ = left_ > 0;
        left_ = whole_;
    }
    // For one that comes again after so many frames: on for half of them at most, so that it is
    // off in between.
    void strike_within(double frames) noexcept EVENFLOW_REALTIME
    {
        left_ = frames < 2.0 * static_cast<double>(whole_)
                    ? std::max<std::int64_t>(1, static_cast<std::int64_t>(0.5 * frames))
                    : whole_;
    }
    // Its volts over the stretch, which it cuts where it changes.
    [[nodiscard]] double volts(CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        if (std::exchange(falls_, false)) {
            stretch.cut(0);
            return 0.0;
        }
        if (left_ > 0) {
            stretch.cut(left_);
        }
        return left_ > 0 ? cv_gate_volts : 0.0;
    }
    [[nodiscard]] bool on() const noexcept EVENFLOW_REALTIME { return left_ > 0; }
    void stop() noexcept EVENFLOW_REALTIME
    {
        left_ = 0;
        falls_ = false;
    }
    void take_over_from(const CvPulse& previous) noexcept EVENFLOW_REALTIME
    {
        left_ = std::min(previous.left_, whole_);
        falls_ = previous.falls_;
    }

private:
    std::int64_t whole_ = 1; // in frames
    std::int64_t left_ = 0;
    bool falls_ = false;
};

// Puts out whether a voltage goes up or down over the stretch, once its length is settled. While
// it stands still neither is on.
inline void put_slopes(CvStretch& stretch, std::size_t rise, std::size_t fall, double from,
                       double to) noexcept EVENFLOW_REALTIME
{
    if (stretch.length() == 0) {
        stretch.out(rise, stretch.last(rise));
        stretch.out(fall, stretch.last(fall));
        return;
    }
    constexpr double nothing = 1.0e-12; // rounding
    stretch.out(rise, to - from > nothing ? cv_gate_volts : 0.0);
    stretch.out(fall, from - to > nothing ? cv_gate_volts : 0.0);
}

} // namespace evenflow::engine

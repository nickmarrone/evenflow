// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_trigger.hpp>

#include <algorithm>
#include <array>

namespace evenflow::engine {

namespace {

constexpr std::array<CvRange, CvTrigger::outputs> ranges{cv_unipolar, cv_unipolar};

} // namespace

CvPorts CvTrigger::ports() const noexcept
{
    return {.outputs = ranges};
}

void CvTrigger::press(std::int64_t frame, double hard) noexcept EVENFLOW_REALTIME
{
    add({.frame = frame, .hard = hard, .down = true});
}

void CvTrigger::let_go(std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    add({.frame = frame, .down = false});
}

void CvTrigger::add(const Press& press) noexcept EVENFLOW_REALTIME
{
    if (count_ == waiting_.size()) {
        carry_out(press);
        return;
    }
    std::size_t place = count_++;
    for (; place > 0 && waiting_[place - 1].frame > press.frame; --place) {
        waiting_[place] = waiting_[place - 1];
    }
    waiting_[place] = press;
}

void CvTrigger::carry_out(const Press& press) noexcept EVENFLOW_REALTIME
{
    if (press.down) {
        taps_ = true;
        ++held_;
        volts_ = cv_gate_volts * std::clamp(press.hard, 0.0, 1.0);
    } else if (held_ > 0) {
        --held_;
    }
}

void CvTrigger::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    // All that is on this frame, or late.
    std::size_t done = 0;
    for (; done < count_ && waiting_[done].frame <= stretch.frame(); ++done) {
        carry_out(waiting_[done]);
    }
    std::copy(waiting_.begin() + static_cast<std::ptrdiff_t>(done),
              waiting_.begin() + static_cast<std::ptrdiff_t>(count_), waiting_.begin());
    count_ -= done;
    double now = held_ > 0 ? cv_gate_volts : 0.0;
    if (taps_) {
        // Each press strikes, also one that is let go on its own frame: the gate falls if it
        // was on, and is on, for no time at all, and it is run again on this frame.
        const bool was_on = stretch.last(gate) > 0.0;
        now = was_on ? 0.0 : cv_gate_volts;
        taps_ = was_on;
        if (was_on || held_ == 0) {
            stretch.cut(0);
        }
    }
    stretch.out(gate, now);
    stretch.out(velocity, volts_);
    stretch.rest();
}

void CvTrigger::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvTrigger&>(previous);
    held_ = was.held_;
    volts_ = was.volts_;
    taps_ = was.taps_;
}

} // namespace evenflow::engine

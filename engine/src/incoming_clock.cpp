// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/incoming_clock.hpp>

#include <utility>

namespace evenflow::engine {

namespace {

constexpr Tick ticks_per_sixteenth = ticks_per_quarter_note / 4;
// A reset no more than so many seconds after a pulse came with it.
constexpr double together = 0.002;

} // namespace

void IncomingClock::prepare(double sample_rate, const std::optional<Modular>& modular) noexcept
    EVENFLOW_REALTIME
{
    *this = {};
    sample_rate_ = sample_rate;
    modular_ = modular;
    const int clocks = modular ? modular->pulses : ClockTempo::midi_clocks;
    step_ = ticks_per_quarter_note / clocks;
    tempo_.prepare(sample_rate, clocks);
}

void IncomingClock::process(std::span<const MidiEvent> messages, std::uint32_t frames,
                            double ahead) noexcept EVENFLOW_REALTIME
{
    now_ = next_;
    next_ += frames;
    ahead_ = ahead;
    stops_ = false;
    moves_ = false;
    starts_.reset();
    places_.reset();
    plays_ = false;
    resets_ = false;
    pulse_.reset();
    start_pulse_.reset();
    reset_pulse_.reset();
    for (const MidiEvent& event : messages) {
        if (modular_) {
            hear_modular(event);
        } else {
            hear_midi(event);
        }
    }
}

void IncomingClock::hear_midi(const MidiEvent& event) noexcept EVENFLOW_REALTIME
{
    const MidiMessage& message = event.message;
    if (message == MidiMessage::clock()) {
        clock(event.frame);
    } else if (message == MidiMessage::start()) {
        // Also while it runs: it begins again.
        stops_ = stops_ || running_;
        running_ = false;
        starts_.reset();
        armed_ = true;
        place(0);
    } else if (message == MidiMessage::continue_playing()) {
        armed_ = !running_;
    } else if (message == MidiMessage::stop()) {
        stops_ = true;
        running_ = false;
        armed_ = false;
        starts_.reset();
    } else if (message.status == MidiMessage::song_position(0).status) {
        place((Tick{message.data2} * 128 + message.data1) * ticks_per_sixteenth);
    }
}

void IncomingClock::hear_modular(const MidiEvent& event) noexcept EVENFLOW_REALTIME
{
    const MidiMessage& message = event.message;
    if (message == MidiMessage::clock()) {
        modular_pulse(event.frame);
    } else if (message == MidiMessage::start()) {
        resets_ = true;
        const std::int64_t at = now_ + event.frame;
        if (clocked_ && static_cast<double>(at - last_clock_) <= together * sample_rate_) {
            reset_pulse_ = Pulse{.frame = last_clock_ - now_, .tick = at_};
        } else {
            resetting_ = true;
        }
    } else if (message == MidiMessage::continue_playing()) {
        running_ = true;
        armed_ = true;
        plays_ = true;
    } else if (message == MidiMessage::stop()) {
        running_ = false;
        armed_ = false;
        plays_ = false;
        start_pulse_.reset();
        stops_ = true;
    }
}

void IncomingClock::modular_pulse(std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    const std::int64_t at = now_ + frame;
    const bool first =
        !clocked_ || static_cast<double>(at - last_clock_) > tempo_.patience();
    if (first && !modular_->has_run && modular_->starts) {
        armed_ = true;
        plays_ = true;
    }
    tempo_.clock(at);
    clocked_ = true;
    last_clock_ = at;
    at_ += step_;
    const Pulse here{.frame = frame, .tick = at_};
    pulse_ = pulse_.value_or(here);
    if (std::exchange(armed_, false)) {
        start_pulse_ = here;
    }
    if (std::exchange(resetting_, false)) {
        reset_pulse_ = here;
    }
}

void IncomingClock::place(Tick tick) noexcept EVENFLOW_REALTIME
{
    if (running_) {
        // Some sources repeat where they are while they play.
        goes_ = goes_ || tick != song_;
    } else {
        places_ = tick;
    }
    song_ = tick;
}

void IncomingClock::clock(std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    const std::int64_t at = now_ + frame;
    if (armed_) {
        // A source that sends clocks only while it plays: this one is not in line
        // with those before its Stop.
        const double gap = static_cast<double>(at - last_clock_);
        const double period = tempo_.period();
        if (gap < 0.5 * period || gap > 1.5 * period) {
            tempo_.begin_again();
        }
        armed_ = false;
        running_ = true;
        starts_ = Start{.frame = frame, .tick = song_};
    }
    tempo_.clock(at);
    clocked_ = true;
    last_clock_ = at;
    if (running_) {
        moves_ = std::exchange(goes_, false) || moves_;
        at_ = song_;
        song_ += ticks_per_clock;
    } else {
        at_ += ticks_per_clock;
    }
}

std::optional<IncomingClock::Position> IncomingClock::position() const noexcept EVENFLOW_REALTIME
{
    if (!arriving() || !tempo_.tempo()) {
        return std::nullopt;
    }
    const double since = static_cast<double>(now_) - (tempo_.latest() - ahead_);
    return Position{.tick = at_,
                    .after = since * static_cast<double>(step_) / tempo_.period()};
}

} // namespace evenflow::engine

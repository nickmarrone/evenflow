// SPDX-License-Identifier: AGPL-3.0-or-later

#include "classic_filter_effect.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

using Character = ClassicFilterCharacter;

constexpr double fade_seconds = 0.01; // CLF-2
constexpr double sings_at = 90.0;     // percent of resonance (CLF-4)
// What sings is held just short of it once nothing louder than this comes in, so that it dies away.
constexpr double heard_from = 1.0e-4;
constexpr double held_short = 0.95;
constexpr double heard_seconds = 0.05;
constexpr double flat_q = std::numbers::sqrt2 / 2.0;
constexpr double most_sweep_q = 15.0; // CLF-13

// As loud as Sweep, with pink noise and the frequency at 1 kHz (CLF-6).
constexpr double ladder_gain = 1.1427;
constexpr double twin_gain = 1.1291;

constexpr double gate_most_hz = 20000.0; // the Low Pass Gate's, when it is open

double gain_of(double db) noexcept EVENFLOW_REALTIME
{
    return std::pow(10.0, db / 20.0);
}

double share_of(double percent) noexcept EVENFLOW_REALTIME
{
    return std::clamp(percent * 0.01, 0.0, 1.0);
}

} // namespace

ClassicFilterShape::ClassicFilterShape(double sample_rate, std::size_t times)
    : rate_(sample_rate * static_cast<double>(times)),
      fade_(static_cast<std::size_t>(std::lround(rate_ * fade_seconds))), light_(rate_)
{
}

double ClassicFilterShape::tangent(double hz) const noexcept EVENFLOW_REALTIME
{
    return std::tan(std::numbers::pi * std::clamp(hz, 1.0e-3, 0.45 * rate_) / rate_);
}

Both ClassicFilterShape::feedback(double percent, double sings_from) const noexcept
    EVENFLOW_REALTIME
{
    const double wanted = std::clamp(percent, 0.0, 100.0) / sings_at * sings_from;
    const double held = held_short * sings_from;
    if (wanted <= held) {
        return wanted;
    }
    return heard_.each([&](double heard) noexcept EVENFLOW_REALTIME {
        return held + std::min(1.0, heard / heard_from) * (wanted - held);
    });
}

void ClassicFilterShape::begin(BuiltInEffect::Settings settings, std::size_t n) noexcept
    EVENFLOW_REALTIME
{
    using S = ClassicFilterSetting;
    const auto value = [&](std::size_t setting) noexcept EVENFLOW_REALTIME {
        return settings[setting].at(n);
    };
    const auto wanted = static_cast<std::size_t>(std::clamp(
        std::round(value(S::character)), 0.0, static_cast<double>(Character::count - 1)));
    if (!started_) {
        now_ = former_ = wanted;
        light_.rest_at(share_of(value(S::open)));
    } else if (wanted != now_ && fade_left_ == 0) { // one at a time
        former_ = now_;
        now_ = wanted;
        rest(now_);
        if (now_ == Character::low_pass_gate) {
            light_.rest_at(share_of(value(S::open)));
        }
        fade_left_ = fade_;
    }
    started_ = true;

    const auto tangent_of = [this](double hz) noexcept EVENFLOW_REALTIME { return tangent(hz); };
    g_ = tangent_.of(value(S::frequency), tangent_of);
    low_cut_g_ = low_cut_tangent_.of(value(S::low_cut), tangent_of);
    resonance_ = value(S::resonance);
    low_cut_resonance_ = value(S::low_cut_resonance);
    damping_ = sweep_damping_.of(resonance_, [](double percent) noexcept EVENFLOW_REALTIME {
        return std::pow(flat_q / most_sweep_q, share_of(percent)) / flat_q;
    });
    const double shape = std::clamp(value(S::shape) * 0.01, -1.0, 1.0);
    low_share_ = 1.0 - std::max(shape, 0.0);
    high_share_ = 1.0 + std::min(shape, 0.0);
    band_.set_target(value(S::band_pass) >= 0.5 ? 1.0 : 0.0, fade_);
    open_ = share_of(value(S::open));
    decay_ = std::max(value(S::decay), 1.0) * 0.001;
    const auto mode = static_cast<std::size_t>(
        std::clamp(std::round(value(S::mode)), 0.0, static_cast<double>(GateMode::count - 1)));
    gate_level_.set_target(mode == GateMode::low_pass ? 0.0 : 1.0, fade_);
    gate_filter_.set_target(mode == GateMode::level ? 0.0 : 1.0, fade_);
    gate_steeper_.set_target(mode == GateMode::low_pass ? 1.0 : 0.0, fade_);
    drive_ = drive_gain_.of(value(S::drive), gain_of);
    compensation_ = share_of(value(S::bass_compensation));
}

Both ClassicFilterShape::through(std::size_t character, Both in) noexcept EVENFLOW_REALTIME
{
    const auto four_poles = [&](FourPoles& circuit, FourPoles::Kind kind,
                                double compensation) noexcept EVENFLOW_REALTIME {
        const Both back = feedback(resonance_, FourPoles::sings_from);
        return ladder_gain
               * circuit.next(in, g_ * FourPoles::tuning(kind, back), back, compensation);
    };
    switch (character) {
    case Character::ladder:
        return four_poles(ladder_, FourPoles::Kind::ladder, compensation_);
    case Character::smooth_ladder: return four_poles(smooth_, FourPoles::Kind::smooth, 1.0);
    case Character::four_stage:
        return four_poles(four_stage_, FourPoles::Kind::four_stage, compensation_);
    case Character::twin: {
        constexpr double damping = 2.0;
        // The band with the high pass is one of 6 dB per octave.
        const auto cut =
            twin_high_.next(in, low_cut_g_, damping, feedback(low_cut_resonance_, damping));
        return twin_gain
               * twin_low_
                     .next(cut.high + cut.band, g_, damping, feedback(resonance_, damping))
                     .low;
    }
    case Character::sweep: {
        const auto out = sweep_.next(in * gain_left(0.5 * in), g_, damping_, 0.0);
        const Both swept = low_share_ * out.low + high_share_ * out.high;
        return swept + band_.next() * (damping_ * out.band - swept);
    }
    default: {
        const double light = light_.next(open_, decay_);
        const double g = tangent(gate_most_hz * light * light);
        const Both driven = in * gain_left(0.5 * in);
        const Both once = gate_first_.next(driven, g);
        const Both twice = gate_second_.next(once, g);
        // Shut, it lets nothing through, though what it holds has nowhere to go.
        const Both filtered =
            (once + gate_steeper_.next() * (twice - once)) * std::min(1.0, light * 100.0);
        const Both out = driven + gate_filter_.next() * (filtered - driven);
        return out * (1.0 + gate_level_.next() * (light - 1.0));
    }
    }
}

Both ClassicFilterShape::next(Both in) noexcept EVENFLOW_REALTIME
{
    const double stays = 1.0 - 1.0 / (heard_seconds * rate_);
    heard_ = {std::max(std::abs(in[0]), heard_[0] * stays),
              std::max(std::abs(in[1]), heard_[1] * stays)};
    const Both driven = drive_ * in;
    Both out = through(now_, driven);
    if (fade_left_ != 0) {
        const double share = static_cast<double>(--fade_left_) / static_cast<double>(fade_);
        out += share * (through(former_, driven) - out);
    }
    return out / drive_;
}

void ClassicFilterShape::rest(std::size_t character) noexcept EVENFLOW_REALTIME
{
    switch (character) {
    case Character::ladder: ladder_.rest(); break;
    case Character::smooth_ladder: smooth_.rest(); break;
    case Character::four_stage: four_stage_.rest(); break;
    case Character::twin:
        twin_high_.rest();
        twin_low_.rest();
        break;
    case Character::sweep: sweep_.rest(); break;
    default:
        gate_first_.rest();
        gate_second_.rest();
        break;
    }
}

void ClassicFilterShape::rest() noexcept EVENFLOW_REALTIME
{
    for (std::size_t character = 0; character < Character::count; ++character) {
        rest(character);
    }
    fade_left_ = 0;
    started_ = false;
    heard_ = {};
    band_ = gate_level_ = gate_filter_ = gate_steeper_ = {};
}

} // namespace evenflow::engine

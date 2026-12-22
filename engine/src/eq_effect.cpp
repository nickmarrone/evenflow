// SPDX-License-Identifier: AGPL-3.0-or-later

#include "eq_effect.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace evenflow::engine {
namespace {

// How long a kill, a slope change or entering or leaving neutral fades.
constexpr double fade_seconds = 0.01;

constexpr std::array<std::size_t, 3> kill_settings{EqSetting::low_kill, EqSetting::mid_kill,
                                                   EqSetting::high_kill};

// Above this, a filter state can still be heard (FX-5).
constexpr double ring_floor = 1e-6;

} // namespace

EqEffect::EqEffect(double sample_rate)
    : sample_rate_(sample_rate),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate * fade_seconds))))
{
}

double EqEffect::g_at(double hz) const noexcept EVENFLOW_REALTIME
{
    double frequency = hz > 0.0 ? hz : 1.0;
    const double limit = sample_rate_ * 0.49;
    if (frequency > limit) {
        frequency = limit;
    }
    return std::tan(std::numbers::pi * frequency / sample_rate_);
}

void EqEffect::aim_kills(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < kill_settings.size(); ++n) {
        kill_[n].set_target(settings[kill_settings[n]].at(frame) >= 0.5 ? 1.0 : 0.0,
                            fade_frames_);
    }
}

void EqEffect::aim_slope(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME
{
    slope_.set_target(settings[EqSetting::slope].at(frame) >= 0.5 ? 1.0 : 0.0, fade_frames_);
}

bool EqEffect::neutral_at(Settings settings, std::size_t frame) const noexcept EVENFLOW_REALTIME
{
    return settings[EqSetting::low].at(frame) == 1.0
           && settings[EqSetting::mid].at(frame) == 1.0
           && settings[EqSetting::high].at(frame) == 1.0
           && settings[EqSetting::low_kill].at(frame) < 0.5
           && settings[EqSetting::mid_kill].at(frame) < 0.5
           && settings[EqSetting::high_kill].at(frame) < 0.5;
}

void EqEffect::reset_filters() noexcept EVENFLOW_REALTIME
{
    for (Crossover24::State& state : states24_) {
        state.reset();
    }
    for (Crossover48::State& state : states48_) {
        state.reset();
    }
    active24_ = false;
    active48_ = false;
}

void EqEffect::process(Settings settings, const ModulationTime& /*time*/, double* left,
                       double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    bool steady = true;
    for (const DestinationBlock& block : settings) {
        steady = steady && block.steady;
    }
    aim_kills(settings, 0);
    aim_slope(settings, 0);
    processed_.set_target(steady && neutral_at(settings, 0) ? 0.0 : 1.0, fade_frames_);

    if (steady && neutral_at(settings, 0) && processed_.settled()
        && processed_.value() == 0.0) {
        for (GainRamp& ramp : kill_) {
            ramp.advance(frames);
        }
        slope_.advance(frames);
        if (!resting_) {
            reset_filters();
            resting_ = true;
        }
        return; // FX-3: the buffers are left exactly as they came in
    }
    resting_ = false;

    Crossover24::Coefficients coefficients24;
    Crossover48::Coefficients coefficients48;
    if (steady) {
        const double g1 = g_at(settings[EqSetting::low_split].value);
        const double g2 = g_at(settings[EqSetting::high_split].value);
        coefficients24 = Crossover24::make_coefficients(g1, g2);
        coefficients48 = Crossover48::make_coefficients(g1, g2);
    }

    for (std::size_t n = 0; n < frames; ++n) {
        const bool neutral = steady ? neutral_at(settings, 0) : neutral_at(settings, n);
        if (!steady) {
            aim_kills(settings, n);
            aim_slope(settings, n);
            processed_.set_target(neutral ? 0.0 : 1.0, fade_frames_);
            const double g1 = g_at(settings[EqSetting::low_split].at(n));
            const double g2 = g_at(settings[EqSetting::high_split].at(n));
            coefficients24 = Crossover24::make_coefficients(g1, g2);
            coefficients48 = Crossover48::make_coefficients(g1, g2);
        }
        const double mix = slope_.next();
        const bool need24 = !(mix >= 1.0);
        const bool need48 = !(mix <= 0.0);
        if (need24 && !active24_) {
            for (Crossover24::State& state : states24_) {
                state.reset();
            }
            active24_ = true;
        }
        if (need48 && !active48_) {
            for (Crossover48::State& state : states48_) {
                state.reset();
            }
            active48_ = true;
        }
        if (!need24 && active24_) {
            for (Crossover24::State& state : states24_) {
                state.reset();
            }
            active24_ = false;
        }
        if (!need48 && active48_) {
            for (Crossover48::State& state : states48_) {
                state.reset();
            }
            active48_ = false;
        }

        const double raw_low =
            steady ? settings[EqSetting::low].value : settings[EqSetting::low].at(n);
        const double raw_mid =
            steady ? settings[EqSetting::mid].value : settings[EqSetting::mid].at(n);
        const double raw_high =
            steady ? settings[EqSetting::high].value : settings[EqSetting::high].at(n);
        std::array<double, 3> gains{{raw_low, raw_mid, raw_high}};
        if (!neutral) {
            last_gain_ = gains;
        } else if (processed_.value() > 0.0) {
            // Fading out to neutral: cross from what was processed before to
            // the exact input, rather than stepping the new gains in first.
            gains = last_gain_;
        }
        const double gain_low = gains[0] * (1.0 - kill_[0].next());
        const double gain_mid = gains[1] * (1.0 - kill_[1].next());
        const double gain_high = gains[2] * (1.0 - kill_[2].next());
        const double share = processed_.next();

        for (std::size_t side = 0; side < 2; ++side) {
            const double dry = side == 0 ? left[n] : right[n];
            double low = 0.0;
            double mid = 0.0;
            double high = 0.0;
            if (need24) {
                const Crossover24::Bands bands =
                    Crossover24::process(states24_[side], coefficients24, dry);
                if (need48) {
                    const Crossover48::Bands other =
                        Crossover48::process(states48_[side], coefficients48, dry);
                    low = (1.0 - mix) * bands.low + mix * other.low;
                    mid = (1.0 - mix) * bands.mid + mix * other.mid;
                    high = (1.0 - mix) * bands.high + mix * other.high;
                } else {
                    low = bands.low;
                    mid = bands.mid;
                    high = bands.high;
                }
            } else if (need48) {
                const Crossover48::Bands bands =
                    Crossover48::process(states48_[side], coefficients48, dry);
                low = bands.low;
                mid = bands.mid;
                high = bands.high;
            }
            const double wet = low * gain_low + mid * gain_mid + high * gain_high;
            const double out = share >= 1.0   ? wet
                               : share <= 0.0 ? dry
                                              : dry + share * (wet - dry);
            if (side == 0) {
                left[n] = out;
            } else {
                right[n] = out;
            }
        }
    }
    if (processed_.settled() && processed_.value() == 0.0) {
        reset_filters();
        resting_ = true;
    }
}

void EqEffect::skip(Settings settings, const ModulationTime& /*time*/,
                    std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const std::size_t last = frames - 1;
    aim_kills(settings, last);
    aim_slope(settings, last);
    processed_.set_target(neutral_at(settings, last) ? 0.0 : 1.0, fade_frames_);
    for (GainRamp& ramp : kill_) {
        ramp.advance(frames);
    }
    slope_.advance(frames);
    processed_.advance(frames);
    // Only called once what comes out is below -120 dBFS, so the states may
    // be dropped (FX-5).
    reset_filters();
    resting_ = processed_.settled() && processed_.value() == 0.0;
}

bool EqEffect::rings() const noexcept EVENFLOW_REALTIME
{
    if (resting_) {
        return false;
    }
    double largest = 0.0;
    for (const Crossover24::State& state : states24_) {
        largest = std::max(largest, state.largest_state());
    }
    for (const Crossover48::State& state : states48_) {
        largest = std::max(largest, state.largest_state());
    }
    return largest > ring_floor;
}

void EqEffect::reset() noexcept EVENFLOW_REALTIME
{
    reset_filters();
    for (GainRamp& ramp : kill_) {
        ramp = GainRamp{};
    }
    slope_ = GainRamp{};
    processed_ = GainRamp{};
    last_gain_ = std::array<double, 3>{{1.0, 1.0, 1.0}};
    resting_ = false;
}

} // namespace evenflow::engine

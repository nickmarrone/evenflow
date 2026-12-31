// SPDX-License-Identifier: AGPL-3.0-or-later

#include "gate_effect.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::engine {

namespace {

constexpr double fade_seconds = 0.01; // FX-2
constexpr double ln10 = 2.30258509299404568402;
constexpr double arrived = 1.0e-6; // -120 dB from where it goes, it is there

double gain_of(double db) noexcept EVENFLOW_REALTIME
{
    return std::pow(10.0, db / 20.0);
}

double decibels(double amplitude) noexcept EVENFLOW_REALTIME
{
    return amplitude > 0.0 ? 20.0 * std::log10(amplitude)
                           : -std::numeric_limits<double>::infinity();
}

} // namespace

GateEffect::GateEffect(double sample_rate, std::span<const double> settings)
    : sample_rate_(std::max(sample_rate, 1.0)),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate_ * fade_seconds)))),
      delay_(sample_rate_, GateLookAhead::milliseconds,
             settings.size() > GateSetting::look_ahead ? settings[GateSetting::look_ahead] : 0.0,
             fade_frames_),
      key_(sample_rate_,
           {.mix = GateSetting::sidechain_mix,
            .low_cut = SidechainKey::Settings::Cut{GateSetting::sidechain_low_cut,
                                                   GateSetting::sidechain_low_cut_frequency},
            .high_cut = SidechainKey::Settings::Cut{GateSetting::sidechain_high_cut,
                                                    GateSetting::sidechain_high_cut_frequency}})
{
}

void GateEffect::hear(Settings settings, std::size_t n, double level,
                        std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const double threshold = settings[GateSetting::threshold].at(n);
    if (level >= opens_at_.of(threshold, gain_of)) {
        open_ = true;
        held_ = 0.0;
        return;
    }
    if (!open_) {
        return;
    }
    const double lower = threshold - std::max(0.0, settings[GateSetting::hysteresis].at(n));
    if (level >= closes_at_.of(lower, gain_of)) {
        held_ = 0.0;
        return;
    }
    held_ += static_cast<double>(frames);
    open_ = held_ <= settings[GateSetting::hold].at(n) * 1.0e-3 * sample_rate_;
}

void GateEffect::move_gain(Settings settings, std::size_t n, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    const double least = std::clamp(settings[GateSetting::range].at(n), 0.0, 1.0);
    const double over = turned_over_.value();
    const double share = open_ ? 1.0 - over : over; // how far it is to be open
    const double wanted = least + share * (1.0 - least);
    if (gain_ == wanted) {
        return;
    }
    const auto alpha_of = [this](double ms) noexcept EVENFLOW_REALTIME {
        return std::exp(-ln10 / (std::max(ms, 1.0e-3) * 1.0e-3 * sample_rate_));
    };
    double alpha = wanted > gain_
                       ? attack_.of(settings[GateSetting::attack].at(n), alpha_of)
                       : release_.of(settings[GateSetting::release].at(n), alpha_of);
    if (frames != 1) {
        alpha = std::pow(alpha, static_cast<double>(frames));
    }
    gain_ = wanted + alpha * (gain_ - wanted);
    if (std::abs(gain_ - wanted) < arrived) {
        gain_ = wanted;
    }
}

void GateEffect::process(Settings settings, const ModulationTime& /*time*/, double* left,
                         double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    delay_.aim(settings[GateSetting::look_ahead].at(0));
    if (!started_) { // shut, or open if that is what it is without a sound
        started_ = true;
        const bool over = settings[GateSetting::turn_over].at(0) >= 0.5;
        gain_ = over ? 1.0 : std::clamp(settings[GateSetting::range].at(0), 0.0, 1.0);
    }
    double peak = 0.0;
    double least_gain = 1.0;
    for (std::size_t n = 0; n < frames; ++n) {
        turned_over_.set_target(settings[GateSetting::turn_over].at(n) >= 0.5 ? 1.0 : 0.0,
                                fade_frames_);
        (void)turned_over_.next();
        const auto [key_left, key_right] = key_.at(settings, n, left[n], right[n]);
        const double level = std::max(std::abs(key_left), std::abs(key_right));
        peak = std::max(peak, level);
        hear(settings, n, level, 1);
        tape_.tell(n, open_ != (settings[GateSetting::turn_over].at(n) >= 0.5));
        move_gain(settings, n, 1);
        least_gain = std::min(least_gain, gain_);

        const auto [dry_left, dry_right] = delay_.next({left[n], right[n]});
        const double mix = std::clamp(settings[GateSetting::mix].at(n) * 0.01, 0.0, 1.0);
        const double gain = 1.0 + mix * (gain_ - 1.0);
        left[n] = dry_left * gain;
        right[n] = dry_right * gain;
    }
    tape_.end_block();
    reading_ = {.input_db = decibels(peak), .reduction_db = std::max(0.0, -decibels(least_gain))};
}

void GateEffect::skip(Settings settings, const ModulationTime& /*time*/,
                      std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const std::size_t last = frames - 1;
    key_.skip(frames);
    delay_.aim(settings[GateSetting::look_ahead].at(last));
    delay_.skip(frames);
    turned_over_.set_target(settings[GateSetting::turn_over].at(last) >= 0.5 ? 1.0 : 0.0, 0);
    if (!started_) {
        started_ = true;
        gain_ = turned_over_.value() > 0.5
                    ? 1.0
                    : std::clamp(settings[GateSetting::range].at(last), 0.0, 1.0);
    }
    hear(settings, last, 0.0, frames);
    tape_.tell(last, open_ != (settings[GateSetting::turn_over].at(last) >= 0.5));
    tape_.end_block();
    move_gain(settings, last, frames);
    reading_ = {.reduction_db = std::max(0.0, -decibels(gain_))};
}

void GateEffect::reset() noexcept EVENFLOW_REALTIME
{
    delay_.reset();
    key_.reset();
    open_ = false;
    tape_.tell(0, false);
    held_ = 0.0;
    gain_ = 0.0;
    started_ = false;
    turned_over_ = {};
    reading_ = {};
}

} // namespace evenflow::engine

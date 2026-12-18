// SPDX-License-Identifier: AGPL-3.0-or-later

#include "reverb_effect.hpp"

#include "dry_wet.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

constexpr double max_pre_delay_ms = 500.0;
constexpr double control_fade_seconds = 0.01;
constexpr double glide_ninety_seconds = 0.1;
constexpr double smooth_ninety_seconds = 0.01;
constexpr double loud_write = 1e-6; // -120 dBFS
constexpr double butterworth_k = std::numbers::sqrt2;
constexpr double lowest_cut = 20.0;     // Hz: the low cut is off here
constexpr double highest_cut = 20000.0; // Hz: and the high cut here
// The settings are read again every so many frames.
constexpr std::size_t chunk = 32;

// The early reflections at Size 50 %: when, in milliseconds after the
// pre-delay, and how loud, per side. The two sides differ, so that a mono input
// comes out wide (RVB-5).
constexpr std::size_t early_taps = 6;
constexpr std::array<std::array<double, early_taps>, 2> early_ms{{
    {{4.3, 8.1, 13.7, 19.9, 23.1, 31.3}},
    {{5.9, 9.7, 12.1, 17.3, 26.9, 29.5}},
}};
constexpr std::array<double, early_taps> early_gains{{0.8, -0.7, 0.6, -0.5, 0.42, -0.35}};
constexpr double early_longest_ms = 31.3;
constexpr double longest_scale = 2.0;

[[nodiscard]] double ninety_alpha(double rate, double seconds)
{
    return 1.0 - std::pow(0.1, 1.0 / (rate * seconds));
}

// How much longer than at Size 50 % everything is: half as long at 0 %, twice
// as long at 100 %.
[[nodiscard]] double size_scale(double size) noexcept EVENFLOW_REALTIME
{
    return std::exp2((std::clamp(size, 0.0, 100.0) - 50.0) / 50.0);
}

void smooth(double& value, double target, double alpha) noexcept EVENFLOW_REALTIME
{
    if (value == target) {
        return;
    }
    value += alpha * (target - value);
    if (std::abs(target - value) < 1e-9) {
        value = target;
    }
}

[[nodiscard]] double early_norm() noexcept
{
    double energy = 0.0;
    for (const double gain : early_gains) {
        energy += gain * gain;
    }
    return 0.5 / std::sqrt(energy);
}

} // namespace

ReverbEffect::ReverbEffect(double sample_rate) : sample_rate_(sample_rate)
{
    control_fade_frames_ = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(sample_rate_ * control_fade_seconds)));
    glide_alpha_ = ninety_alpha(sample_rate_, glide_ninety_seconds);
    smooth_alpha_ = ninety_alpha(sample_rate_, smooth_ninety_seconds);
    const double history_ms = max_pre_delay_ms + early_longest_ms * longest_scale;
    for (reverb::Ring& ring : input_) {
        ring.allocate(static_cast<std::size_t>(std::ceil(history_ms * sample_rate_ / 1000.0)) + 4);
    }
    network_.allocate(sample_rate_);
    loop_.allocate(sample_rate_);
}

void ReverbEffect::load(Values& v, Settings settings, std::size_t frame) const noexcept
    EVENFLOW_REALTIME
{
    v.pre_delay = settings[ReverbSetting::pre_delay].at(frame);
    v.size = settings[ReverbSetting::size].at(frame);
    v.decay = settings[ReverbSetting::decay].at(frame);
    v.early = settings[ReverbSetting::early].at(frame);
    v.density = settings[ReverbSetting::density].at(frame);
    v.damping_low = settings[ReverbSetting::damping_low].at(frame);
    v.damping_low_frequency = settings[ReverbSetting::damping_low_frequency].at(frame);
    v.damping_high = settings[ReverbSetting::damping_high].at(frame);
    v.damping_high_frequency = settings[ReverbSetting::damping_high_frequency].at(frame);
    v.low_cut = settings[ReverbSetting::low_cut].at(frame);
    v.high_cut = settings[ReverbSetting::high_cut].at(frame);
    v.width = settings[ReverbSetting::width].at(frame);
    v.freeze = settings[ReverbSetting::freeze].at(frame);
    v.candidate = settings[ReverbSetting::candidate].at(frame);
}

void ReverbEffect::aim(const Values& v, bool at_once) noexcept EVENFLOW_REALTIME
{
    const std::size_t fade = at_once ? 0 : control_fade_frames_;
    const double nyquist_safe = 0.45 * sample_rate_;
    const bool low_on = v.low_cut > lowest_cut * 1.0001;
    const bool high_on = v.high_cut < highest_cut * 0.9999;
    low_cut_mix_.set_target(low_on ? 1.0 : 0.0, fade);
    high_cut_mix_.set_target(high_on ? 1.0 : 0.0, fade);
    low_g_ = std::tan(std::numbers::pi * std::clamp(v.low_cut, lowest_cut, nyquist_safe)
                      / sample_rate_);
    high_g_ = std::tan(std::numbers::pi * std::clamp(v.high_cut, lowest_cut, nyquist_safe)
                       / sample_rate_);

    const bool frozen = v.freeze >= 0.5;
    freeze_share_.set_target(frozen ? 1.0 : 0.0, fade);
    const bool loop = std::lround(v.candidate) == static_cast<long>(ReverbCandidate::loop);
    candidate_share_.set_target(loop ? 1.0 : 0.0, fade);

    pre_delay_.target =
        std::clamp(v.pre_delay, 0.0, max_pre_delay_ms) * sample_rate_ / 1000.0;
    const double scale = size_scale(v.size);
    early_scale_target_ = scale;
    // A setting in decibels arrives as a gain.
    early_gain_target_ = std::max(v.early, 0.0);
    side_gain_target_ = std::clamp(v.width, 0.0, 100.0) / 100.0;
    if (at_once) {
        pre_delay_.now = pre_delay_.target;
        early_scale_ = early_scale_target_;
        early_gain_ = early_gain_target_;
        side_gain_ = side_gain_target_;
    }

    tank_.scale = scale;
    tank_.density = std::clamp(v.density, 0.0, 100.0) / 100.0;
    tank_.decay = {
        .seconds = std::clamp(v.decay, 0.1, 60.0),
        .low_ratio = std::clamp(v.damping_low, 0.25, 4.0),
        .low_corner = std::max(v.damping_low_frequency, 1.0),
        .high_ratio = std::clamp(v.damping_high, 0.25, 8.0),
        .high_corner = std::max(v.damping_high_frequency, 1.0),
        .frozen = freeze_share_.value(),
    };
    run_tanks();
    if (network_on_) {
        network_.set(tank_, at_once);
    }
    if (loop_on_) {
        loop_.set(tank_, at_once);
    }
}

void ReverbEffect::run_tanks() noexcept EVENFLOW_REALTIME
{
    const bool all_loop = candidate_share_.settled() && candidate_share_.value() == 1.0;
    const bool all_network = candidate_share_.settled() && candidate_share_.value() == 0.0;
    if (!all_loop && !network_on_) {
        network_on_ = true;
        network_.set(tank_, true);
    } else if (all_loop && network_on_) {
        network_on_ = false;
        network_.forget();
    }
    if (!all_network && !loop_on_) {
        loop_on_ = true;
        loop_.set(tank_, true);
    } else if (all_network && loop_on_) {
        loop_on_ = false;
        loop_.forget();
    }
}

double ReverbEffect::cut(std::size_t side, double input, double low_mix,
                         double high_mix) noexcept EVENFLOW_REALTIME
{
    // Each is a 12 dB/octave Butterworth, faded in and out at its end of the range.
    const auto run = [](Filter& filter, double g, double x, bool high_pass) noexcept
                         EVENFLOW_REALTIME {
                             const double a1 = 1.0 / (1.0 + g * (g + butterworth_k));
                             const double a2 = g * a1;
                             const double a3 = g * a2;
                             const double v3 = x - filter.ic2;
                             const double v1 = a1 * filter.ic1 + a2 * v3;
                             const double v2 = filter.ic2 + a2 * filter.ic1 + a3 * v3;
                             filter.ic1 = 2.0 * v1 - filter.ic1;
                             filter.ic2 = 2.0 * v2 - filter.ic2;
                             return high_pass ? x - butterworth_k * v1 - v2 : v2;
                         };
    double value = input;
    if (low_mix > 0.0) {
        value += low_mix * (run(low_[side], low_g_, value, true) - value);
    } else {
        low_[side] = {};
    }
    if (high_mix > 0.0) {
        value += high_mix * (run(high_[side], high_g_, value, false) - value);
    } else {
        high_[side] = {};
    }
    return value;
}

void ReverbEffect::process(Settings settings, const ModulationTime& /*time*/, double* left,
                           double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const double frames_per_ms = sample_rate_ / 1000.0;
    const double norm = early_norm();
    double loudest = 0.0;
    for (std::size_t start = 0; start < frames; start += chunk) {
        const std::size_t end = std::min(frames, start + chunk);
        Values values{};
        load(values, settings, start);
        aim(values, !initialized_);
        initialized_ = true;
        for (std::size_t n = start; n < end; ++n) {
            const double dry_left = left[n];
            const double dry_right = right[n];
            const double low_mix = low_cut_mix_.next();
            const double high_mix = high_cut_mix_.next();
            // Frozen, it takes in nothing new (RVB-6).
            const double open = 1.0 - freeze_share_.next();
            const double taken_left = open * cut(0, dry_left, low_mix, high_mix);
            const double taken_right = open * cut(1, dry_right, low_mix, high_mix);
            input_[0].write(taken_left);
            input_[1].write(taken_right);
            loudest = std::max({loudest, std::abs(taken_left), std::abs(taken_right)});

            pre_delay_.glide(glide_alpha_);
            smooth(early_scale_, early_scale_target_, glide_alpha_);
            smooth(early_gain_, early_gain_target_, smooth_alpha_);
            smooth(side_gain_, side_gain_target_, smooth_alpha_);
            const double delay = pre_delay_.now;
            std::array<double, 2> early{};
            for (std::size_t side = 0; side < 2; ++side) {
                double sum = 0.0;
                for (std::size_t tap = 0; tap < early_taps; ++tap) {
                    sum += early_gains[tap]
                           * input_[side].read(delay
                                               + early_ms[side][tap] * frames_per_ms * early_scale_);
                }
                early[side] = norm * sum;
            }
            const double into_left = input_[0].read(delay);
            const double into_right = input_[1].read(delay);

            const double share = candidate_share_.next();
            double tail_left = 0.0;
            double tail_right = 0.0;
            if (network_on_) {
                double out_left = 0.0;
                double out_right = 0.0;
                network_.process(into_left, into_right, out_left, out_right);
                tail_left += (1.0 - share) * out_left;
                tail_right += (1.0 - share) * out_right;
            }
            if (loop_on_) {
                double out_left = 0.0;
                double out_right = 0.0;
                loop_.process(into_left, into_right, out_left, out_right);
                tail_left += share * out_left;
                tail_right += share * out_right;
            }
            const double wet_left = early_gain_ * early[0] + tail_left;
            const double wet_right = early_gain_ * early[1] + tail_right;
            // Width, between the middle alone and both sides as they are (RVB-5).
            const double middle = 0.5 * (wet_left + wet_right);
            const double sides = 0.5 * (wet_left - wet_right) * side_gain_;
            const double mix = settings[ReverbSetting::mix].at(n) / 100.0;
            left[n] = dry_wet_blend(dry_left, middle + sides, mix);
            right[n] = dry_wet_blend(dry_right, middle - sides, mix);
        }
    }
    network_.settle(frames);
    loop_.settle(frames);
    loudest = std::max({loudest, network_.take_loudest(), loop_.take_loudest()});
    now_ += frames;
    if (loudest > loud_write) {
        has_loud_ = true;
        last_loud_ = now_;
    }
}

void ReverbEffect::skip(Settings settings, const ModulationTime& /*time*/,
                        std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    Values values{};
    load(values, settings, frames - 1);
    // Nothing is heard: it all moves to where it is going at once.
    aim(values, true);
    initialized_ = true;
    forget_sound(); // what is left is below -120 dBFS
    network_.settle(frames);
    loop_.settle(frames);
    now_ += frames;
}

bool ReverbEffect::rings() const noexcept EVENFLOW_REALTIME
{
    if (!has_loud_) {
        return false;
    }
    // What was last written loud can still come out after the pre-delay, the
    // early reflections and a round of the tank.
    double window = std::max(pre_delay_.now, pre_delay_.target)
                    + early_longest_ms * std::max(early_scale_, early_scale_target_)
                          * sample_rate_ / 1000.0;
    double tank = 0.0;
    if (network_on_) {
        tank = std::max(tank, network_.longest());
    }
    if (loop_on_) {
        tank = std::max(tank, loop_.longest());
    }
    window += tank + static_cast<double>(chunk + control_fade_frames_) + 2.0;
    return static_cast<double>(now_ - last_loud_) <= window;
}

void ReverbEffect::forget_sound() noexcept EVENFLOW_REALTIME
{
    for (reverb::Ring& ring : input_) {
        ring.forget();
    }
    low_ = {};
    high_ = {};
    network_.forget();
    loop_.forget();
    has_loud_ = false;
}

void ReverbEffect::reset() noexcept EVENFLOW_REALTIME
{
    forget_sound();
    initialized_ = false;
    now_ = 0;
    last_loud_ = 0;
    low_cut_mix_ = {};
    high_cut_mix_ = {};
    freeze_share_ = {};
    candidate_share_ = {};
    network_on_ = false;
    loop_on_ = false;
}

} // namespace evenflow::engine

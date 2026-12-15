// SPDX-License-Identifier: AGPL-3.0-or-later

#include "delay_effect.hpp"

#include "dry_wet.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

constexpr double max_delay_seconds = 7.0;
constexpr double min_delay_seconds = 0.001;
constexpr double fade_seconds = 0.05;
constexpr double control_fade_seconds = 0.01;
constexpr double glide_ninety_seconds = 0.1;
constexpr double filter_settle_seconds = 0.05;
constexpr double limiter_knee_db = -6.0;
constexpr double limiter_ceiling = 1.0;
constexpr double loud_write = 1e-6;
constexpr double tiny = 1e-25; // far below -120 dBFS, but above subnormals
constexpr double glide_snap = 1e-4;
constexpr double butterworth_k = std::numbers::sqrt2;

} // namespace

DelayEffect::DelayEffect(double sample_rate) : sample_rate_(sample_rate)
{
    max_delay_samples_ = max_delay_seconds * sample_rate_;
    min_delay_samples_ = std::max(1.0, min_delay_seconds * sample_rate_);
    ring_size_ = std::bit_ceil(
        static_cast<std::size_t>(std::ceil(max_delay_samples_)) + std::size_t{8});
    if (ring_size_ < 16) {
        ring_size_ = 16;
    }
    mask_ = ring_size_ - 1;
    for (std::vector<double>& line : line_) {
        line.assign(ring_size_, 0.0);
    }
    fade_frames_ =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(sample_rate_ * fade_seconds)));
    control_fade_frames_ = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(sample_rate_ * control_fade_seconds)));
    settle_frames_ = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(sample_rate_ * filter_settle_seconds)));
    glide_alpha_ = 1.0 - std::pow(0.1, 1.0 / (sample_rate_ * glide_ninety_seconds));
    limiter_knee_ = std::pow(10.0, limiter_knee_db / 20.0);
}

void DelayEffect::load(Values& v, Settings settings, std::size_t frame) const noexcept
    EVENFLOW_REALTIME
{
    v.synced = settings[DelaySetting::synced].at(frame);
    v.linked = settings[DelaySetting::linked].at(frame);
    v.left_note = settings[DelaySetting::left_note].at(frame);
    v.right_note = settings[DelaySetting::right_note].at(frame);
    v.left_time = settings[DelaySetting::left_time].at(frame);
    v.right_time = settings[DelaySetting::right_time].at(frame);
    v.offset = settings[DelaySetting::offset].at(frame);
    v.change = settings[DelaySetting::change].at(frame);
    v.ping_pong = settings[DelaySetting::ping_pong].at(frame);
    v.feedback = settings[DelaySetting::feedback].at(frame);
    v.low_cut = settings[DelaySetting::low_cut].at(frame);
    v.low_cut_frequency = settings[DelaySetting::low_cut_frequency].at(frame);
    v.high_cut = settings[DelaySetting::high_cut].at(frame);
    v.high_cut_frequency = settings[DelaySetting::high_cut_frequency].at(frame);
    v.freeze = settings[DelaySetting::freeze].at(frame);
    v.mix = settings[DelaySetting::mix].at(frame);
}

void DelayEffect::load_steady(Values& v, Settings settings) const noexcept EVENFLOW_REALTIME
{
    v.synced = settings[DelaySetting::synced].value;
    v.linked = settings[DelaySetting::linked].value;
    v.left_note = settings[DelaySetting::left_note].value;
    v.right_note = settings[DelaySetting::right_note].value;
    v.left_time = settings[DelaySetting::left_time].value;
    v.right_time = settings[DelaySetting::right_time].value;
    v.offset = settings[DelaySetting::offset].value;
    v.change = settings[DelaySetting::change].value;
    v.ping_pong = settings[DelaySetting::ping_pong].value;
    v.feedback = settings[DelaySetting::feedback].value;
    v.low_cut = settings[DelaySetting::low_cut].value;
    v.low_cut_frequency = settings[DelaySetting::low_cut_frequency].value;
    v.high_cut = settings[DelaySetting::high_cut].value;
    v.high_cut_frequency = settings[DelaySetting::high_cut_frequency].value;
    v.freeze = settings[DelaySetting::freeze].value;
    v.mix = settings[DelaySetting::mix].value;
}

void DelayEffect::targets(const Values& v, double ticks_per_frame,
                          std::array<double, 2>& out) const noexcept EVENFLOW_REALTIME
{
    const bool synced = v.synced >= 0.5;
    const auto raw_time = [&](double note_value, double milliseconds) noexcept EVENFLOW_REALTIME {
        double samples = 0.0;
        if (synced) {
            const auto note = static_cast<std::size_t>(
                std::clamp(std::round(note_value), 0.0,
                           static_cast<double>(DelayNote::count - 1)));
            const double ticks = static_cast<double>(DelayNote::ticks[note]);
            samples = ticks_per_frame > 0.0 ? ticks / ticks_per_frame : min_delay_samples_;
        } else {
            samples = milliseconds * sample_rate_ / 1000.0;
        }
        const double whole = std::round(samples);
        if (std::abs(samples - whole) <= 1e-9 * std::max(1.0, std::abs(samples))) {
            samples = whole;
        }
        return samples;
    };
    const double left_raw = raw_time(v.left_note, v.left_time);
    double right_raw = v.linked >= 0.5
                           ? left_raw
                           : raw_time(v.right_note, v.right_time);
    if (v.offset != 0.0) {
        right_raw *= 1.0 + v.offset * 0.01;
        const double whole = std::round(right_raw);
        if (std::abs(right_raw - whole) <= 1e-9 * std::max(1.0, std::abs(right_raw))) {
            right_raw = whole;
        }
    }
    out[0] = std::clamp(left_raw, min_delay_samples_, max_delay_samples_);
    out[1] = std::clamp(right_raw, min_delay_samples_, max_delay_samples_);
}

void DelayEffect::initialize(const Values& values, double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    fade_mode_ = values.change >= 0.5;
    targets(values, ticks_per_frame, targets_);
    for (std::size_t side = 0; side < 2; ++side) {
        times_[side] = {.glide = targets_[side],
                        .active = targets_[side],
                        .next = targets_[side],
                        .fade_pos = 0,
                        .fading = false};
        frozen_time_[side] =
            std::clamp(std::round(targets_[side]), min_delay_samples_, max_delay_samples_);
    }
    freeze_on_ = values.freeze >= 0.5;
    ping_pong_share_.set_target(values.ping_pong >= 0.5 ? 1.0 : 0.0, 0);
    low_cut_mix_.set_target(values.low_cut >= 0.5 ? 1.0 : 0.0, 0);
    high_cut_mix_.set_target(values.high_cut >= 0.5 ? 1.0 : 0.0, 0);
    freeze_share_.set_target(freeze_on_ ? 1.0 : 0.0, 0);
    input_open_.set_target(freeze_on_ ? 0.0 : 1.0, 0);
    initialized_ = true;
}

double DelayEffect::effective_time(std::size_t side) const noexcept EVENFLOW_REALTIME
{
    if (freeze_on_) {
        return frozen_time_[side];
    }
    const TimeState& state = times_[side];
    if (fade_mode_) {
        if (state.fading && fade_frames_ > 0) {
            const double share =
                static_cast<double>(state.fade_pos) / static_cast<double>(fade_frames_);
            return (1.0 - share) * state.active + share * state.next;
        }
        return state.active;
    }
    return state.glide;
}

double DelayEffect::read_delay(std::size_t side, double delay) const noexcept EVENFLOW_REALTIME
{
    if (!(delay >= 1.0)) {
        delay = 1.0;
    }
    const std::vector<double>& line = line_[side];
    const double whole_double = std::floor(delay);
    const double fraction = delay - whole_double;
    const auto whole = static_cast<std::size_t>(whole_double);
    if (fraction == 0.0) {
        return line[(position_ - whole) & mask_];
    }
    const double p0 = line[(position_ - whole) & mask_];
    const double p1 = line[(position_ - (whole + 1)) & mask_];
    const double pm1 = line[(position_ - (whole - 1)) & mask_];
    const double p2 = line[(position_ - (whole + 2)) & mask_];
    const double t = fraction;
    const double t2 = t * t;
    const double t3 = t2 * t;
    const double h00 = 2.0 * t3 - 3.0 * t2 + 1.0;
    const double h10 = t3 - 2.0 * t2 + t;
    const double h01 = -2.0 * t3 + 3.0 * t2;
    const double h11 = t3 - t2;
    const double m0 = 0.5 * (p1 - pm1);
    const double m1 = 0.5 * (p2 - p0);
    return h00 * p0 + h10 * m0 + h01 * p1 + h11 * m1;
}

double DelayEffect::read_integer(std::size_t side, double delay) const noexcept EVENFLOW_REALTIME
{
    auto whole = static_cast<std::size_t>(std::llround(delay));
    if (whole < 1) {
        whole = 1;
    }
    return line_[side][(position_ - whole) & mask_];
}

double DelayEffect::shape_filters(std::size_t side, double input, double low_mix,
                                  double high_mix, bool low_active, bool high_active,
                                  double low_g, double high_g) noexcept EVENFLOW_REALTIME
{
    double out = input;
    if (low_active) {
        low_running_[side] = true;
        const double g = low_g;
        const double k = butterworth_k;
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1;
        const double a3 = g * a2;
        const double v3 = out - low_[side].ic2;
        const double v1 = a1 * low_[side].ic1 + a2 * v3;
        const double v2 = low_[side].ic2 + a2 * low_[side].ic1 + a3 * v3;
        low_[side].ic1 = 2.0 * v1 - low_[side].ic1;
        low_[side].ic2 = 2.0 * v2 - low_[side].ic2;
        if (std::abs(low_[side].ic1) < tiny) {
            low_[side].ic1 = 0.0;
        }
        if (std::abs(low_[side].ic2) < tiny) {
            low_[side].ic2 = 0.0;
        }
        const double filtered = out - k * v1 - v2;
        if (low_mix >= 1.0) {
            out = filtered;
        } else if (low_mix > 0.0) {
            out = (1.0 - low_mix) * out + low_mix * filtered;
        }
    } else if (low_running_[side]) {
        low_[side] = {};
        low_running_[side] = false;
    }
    if (high_active) {
        high_running_[side] = true;
        const double g = high_g;
        const double k = butterworth_k;
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1;
        const double a3 = g * a2;
        const double v3 = out - high_[side].ic2;
        const double v1 = a1 * high_[side].ic1 + a2 * v3;
        const double v2 = high_[side].ic2 + a2 * high_[side].ic1 + a3 * v3;
        high_[side].ic1 = 2.0 * v1 - high_[side].ic1;
        high_[side].ic2 = 2.0 * v2 - high_[side].ic2;
        if (std::abs(high_[side].ic1) < tiny) {
            high_[side].ic1 = 0.0;
        }
        if (std::abs(high_[side].ic2) < tiny) {
            high_[side].ic2 = 0.0;
        }
        const double filtered = v2;
        if (high_mix >= 1.0) {
            out = filtered;
        } else if (high_mix > 0.0) {
            out = (1.0 - high_mix) * out + high_mix * filtered;
        }
    } else if (high_running_[side]) {
        high_[side] = {};
        high_running_[side] = false;
    }
    return out;
}

double DelayEffect::soft_limit(double input) const noexcept EVENFLOW_REALTIME
{
    const double magnitude = std::abs(input);
    if (!(magnitude > limiter_knee_)) {
        return input; // exactly linear below the knee (and for NaN, no change)
    }
    const double span = limiter_ceiling - limiter_knee_;
    const double shaped =
        limiter_knee_ + span * std::tanh((magnitude - limiter_knee_) / span);
    return std::copysign(shaped, input);
}

void DelayEffect::advance_time(std::size_t side, double target, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    if (freeze_on_ || frames == 0) {
        return;
    }
    TimeState& state = times_[side];
    if (!fade_mode_) {
        if (state.glide == target) {
            return;
        }
        const double left = (state.glide - target)
                            * std::pow(1.0 - glide_alpha_, static_cast<double>(frames));
        state.glide = target + left;
        if (std::abs(state.glide - target) <= glide_snap) {
            state.glide = target;
        }
        return;
    }
    std::size_t left = frames;
    while (left > 0) {
        if (!state.fading) {
            if (state.active == target) {
                break;
            }
            state.fading = true;
            state.next = target;
            state.fade_pos = 0;
        }
        const std::size_t step = std::min(left, fade_frames_ - state.fade_pos);
        state.fade_pos += step;
        left -= step;
        if (state.fade_pos >= fade_frames_) {
            state.active = state.next;
            state.fading = false;
            state.fade_pos = 0;
        }
    }
}

void DelayEffect::process(Settings settings, const ModulationTime& time, double* left,
                          double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    bool steady = true;
    for (std::size_t n = 0; n < settings.size(); ++n) {
        steady = steady && settings[n].steady;
    }
    Values values{};
    if (steady) {
        load_steady(values, settings);
    }
    if (!initialized_) {
        if (!steady) {
            load(values, settings, 0);
        }
        initialize(values, time.ticks_per_frame);
    }
    double steady_low_g = 0.0;
    double steady_high_g = 0.0;
    if (steady) {
        const double low = std::clamp(values.low_cut_frequency, 1.0, 0.49 * sample_rate_);
        const double high = std::clamp(values.high_cut_frequency, 1.0, 0.49 * sample_rate_);
        steady_low_g = std::tan(std::numbers::pi * low / sample_rate_);
        steady_high_g = std::tan(std::numbers::pi * high / sample_rate_);
    }
    for (std::size_t n = 0; n < frames; ++n) {
        if (!steady) {
            load(values, settings, n);
        }
        const bool desired_fade = values.change >= 0.5;
        if (desired_fade != fade_mode_) {
            double effective[2]{};
            for (std::size_t side = 0; side < 2; ++side) {
                effective[side] = effective_time(side);
            }
            fade_mode_ = desired_fade;
            for (std::size_t side = 0; side < 2; ++side) {
                times_[side] = {.glide = effective[side],
                                .active = effective[side],
                                .next = effective[side],
                                .fade_pos = 0,
                                .fading = false};
            }
        }
        std::array<double, 2> target{};
        targets(values, time.ticks_per_frame, target);
        const bool desired_freeze = values.freeze >= 0.5;
        if (desired_freeze != freeze_on_) {
            if (desired_freeze) {
                for (std::size_t side = 0; side < 2; ++side) {
                    frozen_time_[side] = std::clamp(std::round(effective_time(side)),
                                                    min_delay_samples_, max_delay_samples_);
                }
                freeze_on_ = true;
            } else {
                for (std::size_t side = 0; side < 2; ++side) {
                    times_[side] = {.glide = frozen_time_[side],
                                    .active = frozen_time_[side],
                                    .next = frozen_time_[side],
                                    .fade_pos = 0,
                                    .fading = false};
                }
                freeze_on_ = false;
            }
        }
        ping_pong_share_.set_target(values.ping_pong >= 0.5 ? 1.0 : 0.0, control_fade_frames_);
        low_cut_mix_.set_target(values.low_cut >= 0.5 ? 1.0 : 0.0, control_fade_frames_);
        high_cut_mix_.set_target(values.high_cut >= 0.5 ? 1.0 : 0.0, control_fade_frames_);
        freeze_share_.set_target(desired_freeze ? 1.0 : 0.0, control_fade_frames_);
        input_open_.set_target(desired_freeze ? 0.0 : 1.0, control_fade_frames_);
        const double ping_pong = ping_pong_share_.next();
        const double in_l = left[n];
        const double in_r = right[n];
        const double mix = std::clamp(values.mix * 0.01, 0.0, 1.0);

        const bool pure_freeze =
            freeze_on_ && freeze_share_.settled() && freeze_share_.value() >= 1.0
            && input_open_.settled() && input_open_.value() <= 0.0;
        if (pure_freeze) {
            const double wet_l = read_integer(0, frozen_time_[0]);
            const double wet_r = read_integer(1, frozen_time_[1]);
            double write_l;
            double write_r;
            if (ping_pong <= 0.0 && ping_pong_share_.settled()) {
                write_l = wet_l;
                write_r = wet_r;
            } else if (ping_pong >= 1.0 && ping_pong_share_.settled()) {
                write_l = wet_r;
                write_r = wet_l;
            } else {
                write_l = (1.0 - ping_pong) * wet_l + ping_pong * wet_r;
                write_r = (1.0 - ping_pong) * wet_r + ping_pong * wet_l;
            }
            line_[0][position_] = write_l;
            line_[1][position_] = write_r;
            if (write_l != 0.0 || write_r != 0.0) {
                has_nonzero_ = true;
            }
            if (std::abs(write_l) > loud_write) {
                has_loud_[0] = true;
                last_loud_[0] = now_;
            }
            if (std::abs(write_r) > loud_write) {
                has_loud_[1] = true;
                last_loud_[1] = now_;
            }
            position_ = (position_ + 1) & mask_;
            ++now_;
            left[n] = dry_wet_blend(in_l, wet_l, mix);
            right[n] = dry_wet_blend(in_r, wet_r, mix);
            continue;
        }

        const double freeze_share = freeze_share_.next();
        const double in_gain = input_open_.next();
        const bool blending_freeze =
            freeze_share > 0.0 || freeze_on_ || !freeze_share_.settled();

        auto normal_read = [&](std::size_t side) noexcept EVENFLOW_REALTIME {
            TimeState& state = times_[side];
            if (freeze_on_) {
                return read_delay(side, effective_time(side));
            }
            if (!fade_mode_) {
                if (state.glide != target[side]) {
                    const double step =
                        state.glide + (target[side] - state.glide) * glide_alpha_;
                    state.glide = std::abs(target[side] - step) <= glide_snap ? target[side] : step;
                }
                return read_delay(side, state.glide);
            }
            if (!state.fading && state.active != target[side]) {
                state.fading = true;
                state.next = target[side];
                state.fade_pos = 0;
            }
            if (state.fading) {
                ++state.fade_pos;
                if (state.fade_pos >= fade_frames_) {
                    state.active = state.next;
                    state.fading = false;
                    return read_delay(side, state.active);
                }
                const double share =
                    static_cast<double>(state.fade_pos) / static_cast<double>(fade_frames_);
                const double old_value = read_delay(side, state.active);
                const double new_value = read_delay(side, state.next);
                return (1.0 - share) * old_value + share * new_value;
            }
            return read_delay(side, state.active);
        };

        const double normal_l = normal_read(0);
        const double normal_r = normal_read(1);
        double freeze_l = 0.0;
        double freeze_r = 0.0;
        if (blending_freeze) {
            freeze_l = read_integer(0, frozen_time_[0]);
            freeze_r = read_integer(1, frozen_time_[1]);
        }
        double wet_l;
        double wet_r;
        if (freeze_share <= 0.0 && !blending_freeze) {
            wet_l = normal_l;
            wet_r = normal_r;
        } else if (freeze_share >= 1.0 && freeze_share_.settled()) {
            wet_l = freeze_l;
            wet_r = freeze_r;
        } else {
            wet_l = (1.0 - freeze_share) * normal_l + freeze_share * freeze_l;
            wet_r = (1.0 - freeze_share) * normal_r + freeze_share * freeze_r;
        }

        const double low_mix =
            low_cut_mix_.settled() ? low_cut_mix_.value() : low_cut_mix_.next();
        const double high_mix =
            high_cut_mix_.settled() ? high_cut_mix_.value() : high_cut_mix_.next();
        const bool low_active = low_mix > 0.0 || !low_cut_mix_.settled();
        const bool high_active = high_mix > 0.0 || !high_cut_mix_.settled();
        double low_g = 0.0;
        double high_g = 0.0;
        if (low_active) {
            if (steady) {
                low_g = steady_low_g;
            } else {
                const double low =
                    std::clamp(values.low_cut_frequency, 1.0, 0.49 * sample_rate_);
                low_g = std::tan(std::numbers::pi * low / sample_rate_);
            }
        }
        if (high_active) {
            if (steady) {
                high_g = steady_high_g;
            } else {
                const double high =
                    std::clamp(values.high_cut_frequency, 1.0, 0.49 * sample_rate_);
                high_g = std::tan(std::numbers::pi * high / sample_rate_);
            }
        }
        const double shaped_l =
            shape_filters(0, normal_l, low_mix, high_mix, low_active, high_active, low_g, high_g);
        const double shaped_r =
            shape_filters(1, normal_r, low_mix, high_mix, low_active, high_active, low_g, high_g);
        const double feedback = std::clamp(values.feedback * 0.01, 0.0, 1.1);
        const double limited_l = soft_limit(feedback * shaped_l);
        const double limited_r = soft_limit(feedback * shaped_r);
        const double scaled_l = in_gain == 1.0 ? in_l : in_l * in_gain;
        const double scaled_r = in_gain == 1.0 ? in_r : in_r * in_gain;
        double normal_write_l;
        double normal_write_r;
        if (ping_pong <= 0.0 && ping_pong_share_.settled()) {
            normal_write_l = scaled_l + limited_l;
            normal_write_r = scaled_r + limited_r;
        } else if (ping_pong >= 1.0 && ping_pong_share_.settled()) {
            normal_write_l = 0.5 * (scaled_l + scaled_r) + limited_r;
            normal_write_r = limited_l;
        } else {
            const double straight_l = scaled_l + limited_l;
            const double straight_r = scaled_r + limited_r;
            const double crossed_l = 0.5 * (scaled_l + scaled_r) + limited_r;
            const double crossed_r = limited_l;
            normal_write_l = (1.0 - ping_pong) * straight_l + ping_pong * crossed_l;
            normal_write_r = (1.0 - ping_pong) * straight_r + ping_pong * crossed_r;
        }
        double write_l = normal_write_l;
        double write_r = normal_write_r;
        if (blending_freeze) {
            double freeze_write_l;
            double freeze_write_r;
            if (ping_pong <= 0.0 && ping_pong_share_.settled()) {
                freeze_write_l = freeze_l;
                freeze_write_r = freeze_r;
            } else if (ping_pong >= 1.0 && ping_pong_share_.settled()) {
                freeze_write_l = freeze_r;
                freeze_write_r = freeze_l;
            } else {
                freeze_write_l = (1.0 - ping_pong) * freeze_l + ping_pong * freeze_r;
                freeze_write_r = (1.0 - ping_pong) * freeze_r + ping_pong * freeze_l;
            }
            if (freeze_share >= 1.0 && freeze_share_.settled()) {
                write_l = freeze_write_l;
                write_r = freeze_write_r;
            } else if (freeze_share > 0.0) {
                write_l = (1.0 - freeze_share) * normal_write_l + freeze_share * freeze_write_l;
                write_r = (1.0 - freeze_share) * normal_write_r + freeze_share * freeze_write_r;
            }
        }
        if (write_l != 0.0 && std::abs(write_l) < tiny) {
            write_l = 0.0;
        }
        if (write_r != 0.0 && std::abs(write_r) < tiny) {
            write_r = 0.0;
        }
        line_[0][position_] = write_l;
        line_[1][position_] = write_r;
        if (write_l != 0.0 || write_r != 0.0) {
            has_nonzero_ = true;
        }
        if (std::abs(write_l) > loud_write) {
            has_loud_[0] = true;
            last_loud_[0] = now_;
        }
        if (std::abs(write_r) > loud_write) {
            has_loud_[1] = true;
            last_loud_[1] = now_;
        }
        position_ = (position_ + 1) & mask_;
        ++now_;
        left[n] = dry_wet_blend(in_l, wet_l, mix);
        right[n] = dry_wet_blend(in_r, wet_r, mix);
    }
}

void DelayEffect::skip(Settings settings, const ModulationTime& time,
                       std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    Values values{};
    load(values, settings, frames - 1);
    if (!initialized_) {
        initialize(values, time.ticks_per_frame);
    }
    const bool desired_fade = values.change >= 0.5;
    if (desired_fade != fade_mode_) {
        double effective[2]{};
        for (std::size_t side = 0; side < 2; ++side) {
            effective[side] = effective_time(side);
        }
        fade_mode_ = desired_fade;
        for (std::size_t side = 0; side < 2; ++side) {
            times_[side] = {.glide = effective[side],
                            .active = effective[side],
                            .next = effective[side],
                            .fade_pos = 0,
                            .fading = false};
        }
    }
    std::array<double, 2> target{};
    targets(values, time.ticks_per_frame, target);
    const bool desired_freeze = values.freeze >= 0.5;
    if (desired_freeze != freeze_on_) {
        if (desired_freeze) {
            for (std::size_t side = 0; side < 2; ++side) {
                frozen_time_[side] = std::clamp(std::round(effective_time(side)),
                                                min_delay_samples_, max_delay_samples_);
            }
            freeze_on_ = true;
        } else {
            for (std::size_t side = 0; side < 2; ++side) {
                times_[side] = {.glide = frozen_time_[side],
                                .active = frozen_time_[side],
                                .next = frozen_time_[side],
                                .fade_pos = 0,
                                .fading = false};
            }
            freeze_on_ = false;
        }
    }
    ping_pong_share_.set_target(values.ping_pong >= 0.5 ? 1.0 : 0.0, control_fade_frames_);
    low_cut_mix_.set_target(values.low_cut >= 0.5 ? 1.0 : 0.0, control_fade_frames_);
    high_cut_mix_.set_target(values.high_cut >= 0.5 ? 1.0 : 0.0, control_fade_frames_);
    freeze_share_.set_target(desired_freeze ? 1.0 : 0.0, control_fade_frames_);
    input_open_.set_target(desired_freeze ? 0.0 : 1.0, control_fade_frames_);
    ping_pong_share_.advance(frames);
    low_cut_mix_.advance(frames);
    high_cut_mix_.advance(frames);
    freeze_share_.advance(frames);
    input_open_.advance(frames);
    advance_time(0, target[0], frames);
    advance_time(1, target[1], frames);
    low_ = {};
    high_ = {};
    low_running_ = {};
    high_running_ = {};
    if (has_nonzero_) {
        std::fill(line_[0].begin(), line_[0].end(), 0.0);
        std::fill(line_[1].begin(), line_[1].end(), 0.0);
        has_nonzero_ = false;
        has_loud_ = {};
    }
    position_ = (position_ + frames) & mask_;
    now_ += frames;
}

bool DelayEffect::rings() const noexcept EVENFLOW_REALTIME
{
    if (!initialized_) {
        return false;
    }
    if (freeze_on_ || !freeze_share_.settled()) {
        return true;
    }
    if (now_ == 0) {
        return false;
    }
    double longest = 0.0;
    for (std::size_t side = 0; side < 2; ++side) {
        longest = std::max({longest, times_[side].glide, times_[side].active,
                            times_[side].next, targets_[side], frozen_time_[side]});
    }
    longest = std::clamp(longest, 0.0, max_delay_samples_);
    const auto window = static_cast<std::uint64_t>(std::ceil(longest))
                        + static_cast<std::uint64_t>(settle_frames_) + 2;
    for (std::size_t side = 0; side < 2; ++side) {
        if (has_loud_[side] && now_ > last_loud_[side]
            && now_ - last_loud_[side] <= window) {
            return true;
        }
    }
    return false;
}

void DelayEffect::reset() noexcept EVENFLOW_REALTIME
{
    for (std::vector<double>& line : line_) {
        std::fill(line.begin(), line.end(), 0.0);
    }
    position_ = 0;
    now_ = 0;
    initialized_ = false;
    fade_mode_ = false;
    freeze_on_ = false;
    times_ = {};
    frozen_time_ = {};
    targets_ = {};
    ping_pong_share_ = {};
    low_cut_mix_ = {};
    high_cut_mix_ = {};
    freeze_share_ = {};
    input_open_ = {};
    low_ = {};
    high_ = {};
    low_running_ = {};
    high_running_ = {};
    has_loud_ = {};
    last_loud_ = {};
    has_nonzero_ = false;
}

} // namespace evenflow::engine

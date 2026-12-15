// SPDX-License-Identifier: AGPL-3.0-or-later

#include "compressor_effect.hpp"

#include <evenflow/engine/compressor_curve.hpp>
#include <evenflow/engine/mixer.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace evenflow::engine {

namespace {

constexpr double fade_seconds = 0.01;      // FX-2: switches and lists
constexpr double rms_seconds = 0.01;       // CMP-3: the RMS window's time constant
constexpr double auto_release_seconds = 2.0; // CMP-2: how long working takes to count
constexpr double ln10 = 2.30258509299404568402;

double alpha_for(double seconds, double sample_rate) noexcept
{
    return std::exp(-1.0 / (std::max(seconds, 1.0e-9) * sample_rate));
}

double reduction_time_alpha(double milliseconds, double sample_rate) noexcept
{
    const double seconds = std::max(milliseconds, 1.0e-4) * 1.0e-3;
    return std::exp(-ln10 / (seconds * sample_rate));
}

double amplitude_to_db(double amplitude) noexcept EVENFLOW_REALTIME
{
    return amplitude > 0.0 ? 20.0 * std::log10(amplitude)
                           : -std::numeric_limits<double>::infinity();
}

double clamp_mix(double percent) noexcept EVENFLOW_REALTIME
{
    if (!(percent > 0.0)) {
        return 0.0;
    }
    if (percent >= 100.0) {
        return 1.0;
    }
    return percent * 0.01;
}

} // namespace

CompressorEffect::CompressorEffect(double sample_rate, std::span<const double> settings)
    : sample_rate_(std::max(sample_rate, 1.0)),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate_ * fade_seconds)))),
      rms_alpha_(alpha_for(rms_seconds, sample_rate_)),
      auto_release_alpha_(alpha_for(auto_release_seconds, sample_rate_))
{
    double longest_ms = 0.0;
    for (const double ms : LookAheadChoice::milliseconds) {
        longest_ms = std::max(longest_ms, ms);
    }
    max_latency_ = static_cast<std::size_t>(
        std::llround(longest_ms * 1.0e-3 * sample_rate_));
    delay_.assign(max_latency_ + 1, {0.0, 0.0});
    minimum_values_.assign(max_latency_ + 2, 0.0);
    minimum_indices_.assign(max_latency_ + 2, 0);
    const double place =
        settings.size() > CompressorSetting::look_ahead
            ? settings[CompressorSetting::look_ahead]
            : 0.0;
    latency_frames_ = latency_for(place);
    quiet_run_ = latency_frames_ + 1;
}

std::size_t CompressorEffect::latency_for(double place) const noexcept EVENFLOW_REALTIME
{
    const auto index = static_cast<std::size_t>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::llround(place)),
        0, static_cast<std::int64_t>(LookAheadChoice::count - 1)));
    const double ms = LookAheadChoice::milliseconds[index];
    const auto frames =
        static_cast<std::size_t>(std::llround(ms * 1.0e-3 * sample_rate_));
    return std::min(frames, max_latency_);
}

void CompressorEffect::configure_latency(double place) noexcept EVENFLOW_REALTIME
{
    const std::size_t wanted = latency_for(place);
    if (wanted == latency_frames_) {
        return;
    }
    latency_frames_ = wanted;
    std::fill(delay_.begin(), delay_.end(), std::array<double, 2>{0.0, 0.0});
    write_ = 0;
    quiet_run_ = latency_frames_ + 1;
    minimum_head_ = 0;
    minimum_count_ = 0;
    sample_index_ = 0;
}

void CompressorEffect::forget_sound() noexcept EVENFLOW_REALTIME
{
    std::fill(delay_.begin(), delay_.end(), std::array<double, 2>{0.0, 0.0});
    write_ = 0;
    quiet_run_ = latency_frames_ + 1;
    minimum_head_ = 0;
    minimum_count_ = 0;
    sample_index_ = 0;
    rms_left_ = 0.0;
    rms_right_ = 0.0;
    reduction_ = 0.0;
    auto_work_ = 0.0;
}

void CompressorEffect::aim_switches(Settings settings, std::size_t frame) noexcept
    EVENFLOW_REALTIME
{
    limit_mix_.set_target(
        settings[CompressorSetting::limit].at(frame) >= 0.5 ? 1.0 : 0.0, fade_frames_);
    detect_mix_.set_target(
        settings[CompressorSetting::detect].at(frame) >= 0.5 ? 1.0 : 0.0, fade_frames_);
    auto_release_mix_.set_target(
        settings[CompressorSetting::release_auto].at(frame) >= 0.5 ? 1.0 : 0.0, fade_frames_);
    makeup_auto_mix_.set_target(
        settings[CompressorSetting::makeup_auto].at(frame) >= 0.5 ? 1.0 : 0.0, fade_frames_);
}

double CompressorEffect::window_max(double value) noexcept EVENFLOW_REALTIME
{
    const std::size_t capacity = minimum_values_.size();
    const std::uint64_t now = sample_index_++;
    while (minimum_count_ > 0) {
        const std::size_t back = (minimum_head_ + minimum_count_ - 1) % capacity;
        if (minimum_values_[back] <= value) {
            --minimum_count_;
        } else {
            break;
        }
    }
    const std::size_t tail = (minimum_head_ + minimum_count_) % capacity;
    minimum_values_[tail] = value;
    minimum_indices_[tail] = now;
    ++minimum_count_;
    const std::uint64_t window = static_cast<std::uint64_t>(latency_frames_ + 1);
    while (minimum_count_ > 0 && minimum_indices_[minimum_head_] + window <= now) {
        minimum_head_ = (minimum_head_ + 1) % capacity;
        --minimum_count_;
    }
    return minimum_values_[minimum_head_];
}

void CompressorEffect::process(Settings settings, double* left, double* right,
                               std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    if (!started_) {
        configure_latency(settings[CompressorSetting::look_ahead].at(0));
        started_ = true;
    }

    bool all_steady = true;
    for (std::size_t s = 0; s < CompressorSetting::count; ++s) {
        all_steady = all_steady && settings[s].steady;
    }
    const bool neutral_settings_steady =
        settings[CompressorSetting::ratio].steady
        && settings[CompressorSetting::limit].steady
        && settings[CompressorSetting::makeup].steady
        && settings[CompressorSetting::makeup_auto].steady;
    const bool neutral_steady =
        neutral_settings_steady
        && settings[CompressorSetting::ratio].value == 1.0
        && settings[CompressorSetting::limit].value < 0.5
        && settings[CompressorSetting::makeup].value == 0.0
        && settings[CompressorSetting::makeup_auto].value < 0.5;

    aim_switches(settings, 0);
    if (neutral_settings_steady) {
        neutral_mix_.set_target(neutral_steady ? 1.0 : 0.0, fade_frames_);
    }

    // Neutral and steady: the input delayed by the look-ahead, bit for bit
    // (FX-3). With no latency it costs nothing and leaves the buffers untouched.
    if (all_steady && neutral_steady && neutral_mix_.settled()
        && neutral_mix_.value() >= 1.0) {
        limit_mix_.advance(frames);
        detect_mix_.advance(frames);
        auto_release_mix_.advance(frames);
        makeup_auto_mix_.advance(frames);
        reduction_ = 0.0;
        rms_left_ = 0.0;
        rms_right_ = 0.0;
        auto_work_ = 0.0;
        minimum_head_ = 0;
        minimum_count_ = 0;
        sample_index_ += frames;
        double peak = 0.0;
        if (latency_frames_ == 0) {
            for (std::size_t n = 0; n < frames; ++n) {
                peak = std::max({peak, std::abs(left[n]), std::abs(right[n])});
            }
        } else {
            const std::size_t ring = delay_.size();
            for (std::size_t n = 0; n < frames; ++n) {
                const double x_left = left[n];
                const double x_right = right[n];
                peak = std::max({peak, std::abs(x_left), std::abs(x_right)});
                if (std::abs(x_left) <= 1.0e-6 && std::abs(x_right) <= 1.0e-6) {
                    quiet_run_ = std::min(quiet_run_ + 1, latency_frames_ + 1);
                } else {
                    quiet_run_ = 0;
                }
                delay_[write_] = {x_left, x_right};
                write_ = (write_ + 1) % ring;
                const std::size_t read =
                    (write_ + ring - 1 - latency_frames_) % ring;
                left[n] = delay_[read][0];
                right[n] = delay_[read][1];
            }
        }
        readings_.publish(amplitude_to_db(peak), 0.0);
        return;
    }

    double peak = 0.0;
    double largest_reduction = 0.0;
    const std::size_t ring = delay_.size();
    const double infinity = std::numeric_limits<double>::infinity();

    for (std::size_t n = 0; n < frames; ++n) {
        if (!settings[CompressorSetting::limit].steady
            || !settings[CompressorSetting::detect].steady
            || !settings[CompressorSetting::release_auto].steady
            || !settings[CompressorSetting::makeup_auto].steady) {
            aim_switches(settings, n);
        }
        if (!neutral_settings_steady) {
            const bool neutral_now =
                settings[CompressorSetting::ratio].at(n) == 1.0
                && settings[CompressorSetting::limit].at(n) < 0.5
                && settings[CompressorSetting::makeup].at(n) == 0.0
                && settings[CompressorSetting::makeup_auto].at(n) < 0.5;
            neutral_mix_.set_target(neutral_now ? 1.0 : 0.0, fade_frames_);
        }
        const double limit = limit_mix_.next();
        const double detect = detect_mix_.next();
        const double auto_release = auto_release_mix_.next();
        const double makeup_auto = makeup_auto_mix_.next();
        const double neutral = neutral_mix_.next();

        const double x_left = left[n];
        const double x_right = right[n];
        peak = std::max({peak, std::abs(x_left), std::abs(x_right)});

        rms_left_ = rms_alpha_ * rms_left_ + (1.0 - rms_alpha_) * x_left * x_left;
        rms_right_ = rms_alpha_ * rms_right_ + (1.0 - rms_alpha_) * x_right * x_right;
        const double peak_level = amplitude_to_db(std::max(std::abs(x_left), std::abs(x_right)));
        const double rms_level =
            amplitude_to_db(std::sqrt(std::max(rms_left_, rms_right_)));

        const double threshold = settings[CompressorSetting::threshold].at(n);
        const double ratio = settings[CompressorSetting::ratio].at(n);
        const double knee = settings[CompressorSetting::knee].at(n);
        const double knee_clamped = std::max(knee, 0.0);

        const double peak_finite =
            compressor_gain_reduction_db(peak_level, threshold, ratio, knee_clamped);
        const double peak_limit =
            compressor_gain_reduction_db(peak_level, threshold, infinity, knee_clamped);
        const double rms_finite =
            compressor_gain_reduction_db(rms_level, threshold, ratio, knee_clamped);
        const double rms_limit =
            compressor_gain_reduction_db(rms_level, threshold, infinity, knee_clamped);
        const double target_peak = -(peak_finite + limit * (peak_limit - peak_finite));
        const double target_rms = -(rms_finite + limit * (rms_limit - rms_finite));
        double target = target_peak + detect * (target_rms - target_peak);
        if (!(target > 0.0)) {
            target = 0.0;
        }
        const double windowed = window_max(target);

        const double attack_ms = settings[CompressorSetting::attack].at(n);
        const double release_ms = settings[CompressorSetting::release].at(n);
        const double release_factor = 1.0 + 9.0 * auto_work_ * auto_release;
        const double attack_alpha = reduction_time_alpha(attack_ms, sample_rate_);
        const double release_alpha =
            reduction_time_alpha(release_ms * release_factor, sample_rate_);
        if (windowed > reduction_) {
            reduction_ = attack_alpha * reduction_ + (1.0 - attack_alpha) * windowed;
        } else {
            reduction_ = release_alpha * reduction_ + (1.0 - release_alpha) * windowed;
        }
        if (!(reduction_ > 1.0e-11)) {
            reduction_ = 0.0;
        }
        const double working = reduction_ > 1.0 ? 1.0 : 0.0;
        auto_work_ = auto_release_alpha_ * auto_work_
                     + (1.0 - auto_release_alpha_) * working;
        if (auto_work_ < 1.0e-12) {
            auto_work_ = 0.0;
        }

        const double g0_finite =
            compressor_gain_reduction_db(0.0, threshold, ratio, knee_clamped);
        const double g0_limit =
            compressor_gain_reduction_db(0.0, threshold, infinity, knee_clamped);
        const double auto_makeup_db =
            -0.5 * (g0_finite + limit * (g0_limit - g0_finite));
        const double manual_gain = db_to_gain(settings[CompressorSetting::makeup].at(n));
        const double auto_gain = db_to_gain(auto_makeup_db);
        const double makeup_gain =
            makeup_auto <= 0.0   ? manual_gain
            : makeup_auto >= 1.0 ? auto_gain
                                 : manual_gain + makeup_auto * (auto_gain - manual_gain);
        const double gain = db_to_gain(-reduction_);

        double dry_left = x_left;
        double dry_right = x_right;
        if (latency_frames_ != 0) {
            if (std::abs(x_left) <= 1.0e-6 && std::abs(x_right) <= 1.0e-6) {
                quiet_run_ = std::min(quiet_run_ + 1, latency_frames_ + 1);
            } else {
                quiet_run_ = 0;
            }
            delay_[write_] = {x_left, x_right};
            write_ = (write_ + 1) % ring;
            const std::size_t read = (write_ + ring - 1 - latency_frames_) % ring;
            dry_left = delay_[read][0];
            dry_right = delay_[read][1];
        }

        const double wet_left = dry_left * gain * makeup_gain;
        const double wet_right = dry_right * gain * makeup_gain;
        const double mix = clamp_mix(settings[CompressorSetting::mix].at(n));
        double processed_left;
        double processed_right;
        if (mix <= 0.0) {
            processed_left = dry_left;
            processed_right = dry_right;
        } else if (mix >= 1.0) {
            processed_left = wet_left;
            processed_right = wet_right;
        } else {
            processed_left = dry_left + mix * (wet_left - dry_left);
            processed_right = dry_right + mix * (wet_right - dry_right);
        }

        if (neutral_mix_.settled() && neutral_mix_.value() >= 1.0) {
            left[n] = dry_left;
            right[n] = dry_right;
        } else if (neutral <= 0.0) {
            left[n] = processed_left;
            right[n] = processed_right;
        } else {
            left[n] = processed_left + neutral * (dry_left - processed_left);
            right[n] = processed_right + neutral * (dry_right - processed_right);
        }
        largest_reduction = std::max(largest_reduction, reduction_);
    }
    readings_.publish(amplitude_to_db(peak), largest_reduction);
}

void CompressorEffect::skip(Settings settings, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const std::size_t last = frames - 1;
    aim_switches(settings, last);
    const bool neutral =
        settings[CompressorSetting::ratio].at(last) == 1.0
        && settings[CompressorSetting::limit].at(last) < 0.5
        && settings[CompressorSetting::makeup].at(last) == 0.0
        && settings[CompressorSetting::makeup_auto].at(last) < 0.5;
    neutral_mix_.set_target(neutral ? 1.0 : 0.0, fade_frames_);
    limit_mix_.advance(frames);
    detect_mix_.advance(frames);
    auto_release_mix_.advance(frames);
    makeup_auto_mix_.advance(frames);
    neutral_mix_.advance(frames);

    if (latency_frames_ != 0) {
        if (frames >= delay_.size()) {
            std::fill(delay_.begin(), delay_.end(), std::array<double, 2>{0.0, 0.0});
            write_ = 0;
        } else {
            for (std::size_t n = 0; n < frames; ++n) {
                delay_[write_] = {0.0, 0.0};
                write_ = (write_ + 1) % delay_.size();
            }
        }
        quiet_run_ = std::min(quiet_run_ + frames, latency_frames_ + 1);
    }
    rms_left_ *= std::pow(rms_alpha_, static_cast<double>(frames));
    rms_right_ *= std::pow(rms_alpha_, static_cast<double>(frames));
    auto_work_ *= std::pow(auto_release_alpha_, static_cast<double>(frames));
    if (rms_left_ < 1.0e-15) {
        rms_left_ = 0.0;
    }
    if (rms_right_ < 1.0e-15) {
        rms_right_ = 0.0;
    }
    if (auto_work_ < 1.0e-12) {
        auto_work_ = 0.0;
    }
    reduction_ = 0.0;
    minimum_head_ = 0;
    minimum_count_ = 0;
    sample_index_ += frames;
}

bool CompressorEffect::rings() const noexcept EVENFLOW_REALTIME
{
    if (latency_frames_ != 0 && quiet_run_ <= latency_frames_) {
        return true;
    }
    return reduction_ > 1.0e-6;
}

void CompressorEffect::reset() noexcept EVENFLOW_REALTIME
{
    forget_sound();
    limit_mix_ = {};
    detect_mix_ = {};
    auto_release_mix_ = {};
    makeup_auto_mix_ = {};
    neutral_mix_ = {};
    started_ = false;
    (void)readings_.read();
}

} // namespace evenflow::engine

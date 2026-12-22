// SPDX-License-Identifier: AGPL-3.0-or-later

#include "compressor_effect.hpp"

#include <evenflow/engine/compressor_curve.hpp>
#include <evenflow/engine/effects.hpp>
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
      auto_release_alpha_(alpha_for(auto_release_seconds, sample_rate_)),
      key_(sample_rate_,
           {.mix = CompressorSetting::sidechain_mix,
            .low_cut = SidechainKey::Settings::Cut{CompressorSetting::sidechain_low_cut,
                                                   CompressorSetting::sidechain_low_cut_frequency},
            .high_cut = SidechainKey::Settings::Cut{
                CompressorSetting::sidechain_high_cut,
                CompressorSetting::sidechain_high_cut_frequency}})
{
    double longest_ms = 0.0;
    for (const double ms : LookAheadChoice::milliseconds) {
        longest_ms = std::max(longest_ms, ms);
    }
    max_latency_ = static_cast<std::size_t>(
        std::llround(longest_ms * 1.0e-3 * sample_rate_));
    delay_.assign(max_latency_ + 1, Frame{});
    window_values_.assign(max_latency_ + 2, 0.0);
    window_indices_.assign(max_latency_ + 2, 0);
    const double place =
        settings.size() > CompressorSetting::look_ahead
            ? settings[CompressorSetting::look_ahead]
            : 0.0;
    latency_frames_ = latency_for(place);
    quiet_run_ = delay_.size();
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

void CompressorEffect::aim_latency(double place) noexcept EVENFLOW_REALTIME
{
    if (latency_fade_left_ != 0) {
        return; // one at a time
    }
    const std::size_t wanted = latency_for(place);
    if (wanted == latency_frames_) {
        return;
    }
    former_latency_ = latency_frames_;
    latency_fade_left_ = started_ ? fade_frames_ : 0;
    latency_frames_ = wanted;
}

std::size_t CompressorEffect::longest_latency() const noexcept EVENFLOW_REALTIME
{
    return latency_fade_left_ != 0 ? std::max(former_latency_, latency_frames_)
                                   : latency_frames_;
}

CompressorEffect::Frame CompressorEffect::delayed(const Frame& in) noexcept EVENFLOW_REALTIME
{
    const std::size_t ring = delay_.size();
    const bool silent = in[0] == 0.0 && in[1] == 0.0;
    quiet_run_ = silent ? std::min(quiet_run_ + 1, ring) : 0;
    const std::size_t at = write_;
    delay_[at] = in;
    write_ = at + 1 == ring ? 0 : at + 1;
    const auto ago = [&](std::size_t frames) noexcept EVENFLOW_REALTIME -> const Frame& {
        return delay_[at >= frames ? at - frames : at + ring - frames];
    };
    const Frame& now = ago(latency_frames_);
    if (latency_fade_left_ == 0) {
        return now;
    }
    --latency_fade_left_;
    const double share =
        static_cast<double>(latency_fade_left_) / static_cast<double>(fade_frames_);
    const Frame& former = ago(former_latency_);
    return {now[0] + share * (former[0] - now[0]), now[1] + share * (former[1] - now[1])};
}

void CompressorEffect::forget_dynamics() noexcept EVENFLOW_REALTIME
{
    window_head_ = 0;
    window_count_ = 0;
    rms_left_ = 0.0;
    rms_right_ = 0.0;
    released_ = 0.0;
    reduction_ = 0.0;
    auto_work_ = 0.0;
}

void CompressorEffect::forget_sound() noexcept EVENFLOW_REALTIME
{
    std::fill(delay_.begin(), delay_.end(), Frame{});
    write_ = 0;
    quiet_run_ = delay_.size();
    latency_fade_left_ = 0;
    sample_index_ = 0;
    forget_dynamics();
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
    const std::size_t capacity = window_values_.size();
    const std::uint64_t now = sample_index_++;
    // Of a place less than twice round the ring.
    const auto round = [capacity](std::size_t place) noexcept EVENFLOW_REALTIME {
        return place >= capacity ? place - capacity : place;
    };
    while (window_count_ > 0) {
        const std::size_t back = round(window_head_ + window_count_ - 1);
        if (window_values_[back] <= value) {
            --window_count_;
        } else {
            break;
        }
    }
    const std::size_t tail = round(window_head_ + window_count_);
    window_values_[tail] = value;
    window_indices_[tail] = now;
    ++window_count_;
    const std::uint64_t window = static_cast<std::uint64_t>(longest_latency() + 1);
    while (window_count_ > 0 && window_indices_[window_head_] + window <= now) {
        window_head_ = round(window_head_ + 1);
        --window_count_;
    }
    return window_values_[window_head_];
}

void CompressorEffect::process(Settings settings, const ModulationTime& /*time*/, double* left,
                               double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    aim_latency(settings[CompressorSetting::look_ahead].at(0));
    started_ = true;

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
    // (FX-3).
    if (all_steady && neutral_steady && neutral_mix_.settled()
        && neutral_mix_.value() >= 1.0) {
        limit_mix_.advance(frames);
        detect_mix_.advance(frames);
        auto_release_mix_.advance(frames);
        makeup_auto_mix_.advance(frames);
        forget_dynamics();
        sample_index_ += frames;
        double peak = 0.0;
        for (std::size_t n = 0; n < frames; ++n) {
            // What it listens to, for Listen (SIDE-4) and its reading.
            const auto [key_left, key_right] = key_.at(settings, n, left[n], right[n]);
            peak = std::max({peak, std::abs(key_left), std::abs(key_right)});
            const Frame out = delayed({left[n], right[n]});
            left[n] = out[0];
            right[n] = out[1];
        }
        reading_ = {.input_db = amplitude_to_db(peak), .reduction_db = 0.0};
        return;
    }

    double peak = 0.0;
    double largest_reduction = 0.0;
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
        // What the detector listens to (CMP-6): its input, or its sidechain.
        const auto [key_left, key_right] = key_.at(settings, n, x_left, x_right);
        peak = std::max({peak, std::abs(key_left), std::abs(key_right)});

        rms_left_ = rms_alpha_ * rms_left_ + (1.0 - rms_alpha_) * key_left * key_left;
        rms_right_ = rms_alpha_ * rms_right_ + (1.0 - rms_alpha_) * key_right * key_right;

        const double threshold = settings[CompressorSetting::threshold].at(n);
        const double ratio = settings[CompressorSetting::ratio].at(n);
        const double knee = settings[CompressorSetting::knee].at(n);
        const double knee_clamped = std::max(knee, 0.0);

        const auto target_for = [&](double level) noexcept EVENFLOW_REALTIME {
            const double finite =
                compressor_gain_reduction_db(level, threshold, ratio, knee_clamped);
            if (limit == 0.0) {
                return -finite;
            }
            const double limited =
                compressor_gain_reduction_db(level, threshold, infinity, knee_clamped);
            return -(finite + limit * (limited - finite));
        };
        // Only what Detect listens to: both while it goes over from one to the other.
        const double target_peak =
            detect == 1.0 ? 0.0
                          : target_for(amplitude_to_db(
                                std::max(std::abs(key_left), std::abs(key_right))));
        const double target_rms =
            detect == 0.0
                ? target_peak
                : target_for(amplitude_to_db(std::sqrt(std::max(rms_left_, rms_right_))));
        double target = target_peak + detect * (target_rms - target_peak);
        if (!(target > 0.0)) {
            target = 0.0;
        }
        const double windowed = window_max(target);

        const double attack_ms = settings[CompressorSetting::attack].at(n);
        const double release_ms = settings[CompressorSetting::release].at(n);
        const double release_factor = 1.0 + 9.0 * auto_work_ * auto_release;
        const auto alpha_of = [this](double milliseconds) noexcept EVENFLOW_REALTIME {
            return reduction_time_alpha(milliseconds, sample_rate_);
        };
        const double attack_alpha = attack_alpha_.of(attack_ms, alpha_of);
        const double release_alpha = release_alpha_.of(release_ms * release_factor, alpha_of);
        released_ = std::max(windowed,
                             release_alpha * released_ + (1.0 - release_alpha) * windowed);
        if (!(released_ > 1.0e-11)) {
            released_ = 0.0;
        }
        reduction_ = released_ > reduction_
                         ? attack_alpha * reduction_ + (1.0 - attack_alpha) * released_
                         : released_;
        const double working = reduction_ > 1.0 ? 1.0 : 0.0;
        auto_work_ = auto_release_alpha_ * auto_work_
                     + (1.0 - auto_release_alpha_) * working;
        if (auto_work_ < 1.0e-12) {
            auto_work_ = 0.0;
        }

        // Half of what a level of 0 dB loses (CMP-4).
        const double auto_makeup_db = makeup_auto > 0.0 ? 0.5 * target_for(0.0) : 0.0;
        // As db_to_gain(), at half its cost.
        const auto gain_of = [](double db) noexcept EVENFLOW_REALTIME {
            return std::exp(db * (ln10 / 20.0));
        };
        const double manual_gain =
            manual_makeup_.of(settings[CompressorSetting::makeup].at(n), gain_of);
        const double auto_gain = auto_makeup_.of(auto_makeup_db, gain_of);
        const double makeup_gain =
            makeup_auto <= 0.0   ? manual_gain
            : makeup_auto >= 1.0 ? auto_gain
                                 : manual_gain + makeup_auto * (auto_gain - manual_gain);
        const double gain = reduction_gain_.of(-reduction_, gain_of);

        const auto [dry_left, dry_right] = delayed({x_left, x_right});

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
    reading_ = {.input_db = amplitude_to_db(peak), .reduction_db = largest_reduction};
}

void CompressorEffect::skip(Settings settings, const ModulationTime& /*time*/,
                            std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const std::size_t last = frames - 1;
    key_.skip(frames);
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

    aim_latency(settings[CompressorSetting::look_ahead].at(last));
    latency_fade_left_ -= std::min(latency_fade_left_, frames);
    // More silence changes nothing once the delay holds nothing else.
    for (std::size_t n = 0; n < frames && quiet_run_ < delay_.size(); ++n) {
        (void)delayed({});
    }
    sample_index_ += frames;

    reading_ = {.reduction_db = reduction_};
    if (neutral_mix_.settled() && neutral_mix_.value() >= 1.0) {
        forget_dynamics();
        reading_.reduction_db = 0.0;
        return;
    }
    // The gain goes on coming back as it would over a silent input: the sound that
    // comes next finds it where it should be.
    const auto count = static_cast<double>(frames);
    if (released_ > 0.0) {
        const double release_factor =
            1.0 + 9.0 * auto_work_ * auto_release_mix_.value();
        const double release_alpha = reduction_time_alpha(
            settings[CompressorSetting::release].at(last) * release_factor, sample_rate_);
        const double attack_alpha = reduction_time_alpha(
            settings[CompressorSetting::attack].at(last), sample_rate_);
        // The attack still follows the release until the two meet; from there on it
        // is the release. `follows` is the first as if they never met, and then lies
        // above the release.
        const double release_share = std::pow(release_alpha, count);
        const double attack_share = std::pow(attack_alpha, count);
        const double apart = release_alpha - attack_alpha;
        const double passed =
            std::abs(apart) > 1.0e-12
                ? release_alpha * (release_share - attack_share) / apart
                : count * release_share;
        const double follows =
            attack_share * reduction_ + (1.0 - attack_alpha) * released_ * passed;
        released_ *= release_share;
        reduction_ = std::min(follows, released_);
        if (!(released_ > 1.0e-11)) {
            released_ = 0.0;
            reduction_ = 0.0;
        }
    }
    window_head_ = 0;
    window_count_ = 0;
    rms_left_ *= std::pow(rms_alpha_, count);
    rms_right_ *= std::pow(rms_alpha_, count);
    if (rms_left_ < 1.0e-15) {
        rms_left_ = 0.0;
    }
    if (rms_right_ < 1.0e-15) {
        rms_right_ = 0.0;
    }
    const double working = reading_.reduction_db > 1.0 ? 1.0 : 0.0;
    auto_work_ = working + (auto_work_ - working) * std::pow(auto_release_alpha_, count);
    if (auto_work_ < 1.0e-12) {
        auto_work_ = 0.0;
    }
}

bool CompressorEffect::rings() const noexcept EVENFLOW_REALTIME
{
    // Without a sound the reduction is not heard, and skip() lets it go on.
    return quiet_run_ < longest_latency();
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
    reading_ = {};
    key_.reset();
}

} // namespace evenflow::engine

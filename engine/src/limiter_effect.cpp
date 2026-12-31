// SPDX-License-Identifier: AGPL-3.0-or-later

#include "limiter_effect.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::engine {

namespace {

constexpr double fade_seconds = 0.01; // FX-2
constexpr double ln10 = 2.30258509299404568402;
constexpr double one = 1099511627776.0; // 2^40: a gain of 1 in whole numbers
constexpr double nothing = 1.0e-9;      // a reduction too small to go on with

// Auto: a short peak is let go of quickly, and what goes on for longer than that slowly.
constexpr double quick_seconds = 0.05;
constexpr double slow_rise_seconds = 0.3;
constexpr double slow_fall_seconds = 0.8;

// What is left after a frame of what goes 90 % of the way in this time.
double alpha_of(double seconds, double sample_rate) noexcept EVENFLOW_REALTIME
{
    return std::exp(-ln10 / (std::max(seconds, 1.0e-6) * sample_rate));
}

double gain_of(double db) noexcept EVENFLOW_REALTIME
{
    return std::pow(10.0, db / 20.0);
}

double decibels(double amplitude) noexcept EVENFLOW_REALTIME
{
    return amplitude > 0.0 ? 20.0 * std::log10(amplitude)
                           : -std::numeric_limits<double>::infinity();
}

// Never more than the gain itself.
std::int64_t in_whole_numbers(double reduction) noexcept EVENFLOW_REALTIME
{
    return reduction > 0.0 ? static_cast<std::int64_t>(std::exp(-reduction) * one)
                           : static_cast<std::int64_t>(one);
}

} // namespace

// ---- One side ----------------------------------------------------------------------

LimiterEffect::Side::Side(std::size_t longest)
    : held_(longest + 2), held_at_(longest + 2), first_(longest + 2), second_(longest + 2)
{
    start(1);
}

void LimiterEffect::Side::set_automatic(double sample_rate) noexcept
{
    quick_alpha_ = alpha_of(quick_seconds, sample_rate);
    slow_rise_ = alpha_of(slow_rise_seconds, sample_rate);
    slow_fall_ = alpha_of(slow_fall_seconds, sample_rate);
}

void LimiterEffect::Side::fill(std::int64_t gain) noexcept EVENFLOW_REALTIME
{
    first_at_ = second_at_ = 0;
    std::fill_n(first_.begin(), first_length_, gain);
    first_sum_ = gain * static_cast<std::int64_t>(first_length_);
    std::fill_n(second_.begin(), second_length_, first_sum_);
    second_sum_ = first_sum_ * static_cast<std::int64_t>(second_length_);
}

void LimiterEffect::Side::start(std::size_t window) noexcept EVENFLOW_REALTIME
{
    window_ = window;
    held_first_ = held_count_ = 0;
    manual_ = quick_ = slow_ = 0.0;
    // Together they reach as far back as the window does.
    first_length_ = (window + 2) / 2;
    second_length_ = window + 2 - first_length_;
    whole_ = one * static_cast<double>(first_length_ * second_length_);
    fill(static_cast<std::int64_t>(one));
}

void LimiterEffect::Side::take_over_from(const Side& other) noexcept EVENFLOW_REALTIME
{
    manual_ = other.manual_;
    quick_ = other.quick_;
    slow_ = other.slow_;
    fill(other.first_sum_ / static_cast<std::int64_t>(other.first_length_));
}

double LimiterEffect::Side::released(const Release& release) const noexcept EVENFLOW_REALTIME
{
    return manual_ + release.automatic * (std::max(quick_, slow_) - manual_);
}

double LimiterEffect::Side::next(double reduction, const Release& release) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t size = held_.size();
    const auto round = [size](std::size_t place) noexcept EVENFLOW_REALTIME {
        return place >= size ? place - size : place;
    };
    while (held_count_ > 0 && held_[round(held_first_ + held_count_ - 1)] <= reduction) {
        --held_count_;
    }
    const std::size_t back = round(held_first_ + held_count_);
    held_[back] = reduction;
    held_at_[back] = now_;
    ++held_count_;
    while (held_at_[held_first_] + window_ < now_) {
        held_first_ = round(held_first_ + 1);
        --held_count_;
    }
    ++now_;
    const double held = held_[held_first_];

    const auto fall = [held](double& state, double alpha) noexcept EVENFLOW_REALTIME {
        state = std::max(held, held + alpha * (state - held));
        if (state < nothing) {
            state = held;
        }
    };
    fall(manual_, release.alpha);
    fall(quick_, quick_alpha_);
    slow_ = held + (held > slow_ ? slow_rise_ : slow_fall_) * (slow_ - held);
    if (slow_ < nothing) {
        slow_ = 0.0;
    }

    // Rounding must not let it be less than what is held.
    const std::int64_t gain = in_whole_numbers(std::max(held, released(release)));
    first_sum_ += gain - first_[first_at_];
    first_[first_at_] = gain;
    first_at_ = first_at_ + 1 == first_length_ ? 0 : first_at_ + 1;
    second_sum_ += first_sum_ - second_[second_at_];
    second_[second_at_] = first_sum_;
    second_at_ = second_at_ + 1 == second_length_ ? 0 : second_at_ + 1;
    return static_cast<double>(second_sum_) / whole_;
}

void LimiterEffect::Side::rest(const Release& release, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    const auto count = static_cast<double>(frames);
    const auto fall = [count](double& state, double alpha) noexcept EVENFLOW_REALTIME {
        state = state > nothing ? state * std::pow(alpha, count) : 0.0;
    };
    fall(manual_, release.alpha);
    fall(quick_, quick_alpha_);
    fall(slow_, slow_fall_);
    held_first_ = held_count_ = 0;
    const double left = released(release);
    if (left > 0.0 || static_cast<double>(second_sum_) != whole_) {
        fill(in_whole_numbers(left));
    }
}

// ---- The effect --------------------------------------------------------------------

LimiterEffect::LimiterEffect(double sample_rate, std::span<const double> settings)
    : sample_rate_(std::max(sample_rate, 1.0)),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate_ * fade_seconds)))),
      paths_{[&] {
          const std::size_t longest =
              latency_for(static_cast<double>(LimiterLookAhead::count - 1));
          return std::array<Path, 2>{{{0, {Side(longest), Side(longest)}},
                                      {0, {Side(longest), Side(longest)}}}};
      }()}
{
    const std::size_t longest = latency_for(static_cast<double>(LimiterLookAhead::count - 1));
    ring_.assign(2 * longest + 2, Frame{});
    const double place = settings.size() > LimiterSetting::look_ahead
                             ? settings[LimiterSetting::look_ahead]
                             : static_cast<double>(LimiterLookAhead::three_ms);
    for (Path& path : paths_) {
        path.latency = latency_for(place);
        for (Side& side : path.sides) {
            side.set_automatic(sample_rate_);
        }
    }
    reset();
}

std::size_t LimiterEffect::latency_for(double place) const noexcept EVENFLOW_REALTIME
{
    const double index =
        std::clamp(std::round(place), 0.0, static_cast<double>(LimiterLookAhead::count - 1));
    const double ms = LimiterLookAhead::milliseconds[static_cast<std::size_t>(index)];
    // Never less than it takes to tell how high the sound goes.
    return std::max(static_cast<std::size_t>(std::llround(ms * 1.0e-3 * sample_rate_)),
                    PeakBetweenSamples::delay + 1);
}

const LimiterEffect::Frame& LimiterEffect::ago(std::size_t frames) const noexcept
    EVENFLOW_REALTIME
{
    return ring_[at_ >= frames ? at_ - frames : at_ + ring_.size() - frames];
}

void LimiterEffect::aim_latency(double place, const Release& release) noexcept EVENFLOW_REALTIME
{
    const std::size_t wanted = latency_for(place);
    if (path_fade_left_ != 0 || wanted == paths_[now_].latency) {
        return; // one at a time
    }
    const Path& former = paths_[now_];
    now_ = 1 - now_;
    Path& path = paths_[now_];
    path.latency = wanted;
    const std::size_t window = wanted - PeakBetweenSamples::delay;
    for (std::size_t side = 0; side < 2; ++side) {
        path.sides[side].start(window);
        path.sides[side].take_over_from(former.sides[side]);
        // What it would have had by now, as far back as it looks.
        for (std::size_t frames = 2 * window + 2; frames-- > 0;) {
            (void)path.sides[side].next(ago(frames).reduction[side], release);
        }
    }
    path_fade_left_ = started_ ? fade_frames_ : 0;
}

LimiterEffect::Release LimiterEffect::release_at(Settings settings, std::size_t n) noexcept
    EVENFLOW_REALTIME
{
    return {.alpha = release_.of(settings[LimiterSetting::release].at(n),
                                 [this](double ms) noexcept EVENFLOW_REALTIME {
                                     return alpha_of(ms * 1.0e-3, sample_rate_);
                                 }),
            .automatic = automatic_.value()};
}

std::array<double, 2> LimiterEffect::limited(Path& path, const Release& release,
                                             double& largest) noexcept EVENFLOW_REALTIME
{
    const Frame& due = ago(path.latency);
    const Frame& newest = ago(0);
    std::array<double, 2> out{};
    for (std::size_t side = 0; side < 2; ++side) {
        const double gain = path.sides[side].next(newest.reduction[side], release);
        largest = std::min(largest, gain);
        // It is not above it but for rounding.
        out[side] = std::clamp(due.sound[side] * gain, -due.ceiling, due.ceiling);
    }
    return out;
}

void LimiterEffect::process(Settings settings, const ModulationTime& /*time*/, double* left,
                            double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const auto aim = [&](std::size_t n) noexcept EVENFLOW_REALTIME {
        between_.set_target(settings[LimiterSetting::between].at(n) >= 0.5 ? 1.0 : 0.0,
                            fade_frames_);
        automatic_.set_target(settings[LimiterSetting::release_auto].at(n) >= 0.5 ? 1.0 : 0.0,
                              fade_frames_);
    };
    aim(0);
    aim_latency(settings[LimiterSetting::look_ahead].at(0), release_at(settings, 0));
    started_ = true;
    rested_ = false;

    double peak = 0.0;
    double least_gain = 1.0;
    for (std::size_t n = 0; n < frames; ++n) {
        aim(n);
        const double between = between_.next();
        (void)automatic_.next();
        const Release release = release_at(settings, n);
        const double link =
            std::clamp(settings[LimiterSetting::link].at(n) * 0.01, 0.0, 1.0);
        const double gain = gain_.of(settings[LimiterSetting::gain].at(n), gain_of);

        quiet_ = left[n] == 0.0 && right[n] == 0.0 ? std::min(quiet_ + 1, ring_.size()) : 0;
        at_ = at_ + 1 == ring_.size() ? 0 : at_ + 1;
        Frame& frame = ring_[at_];
        frame.sound = {left[n] * gain, right[n] * gain};
        frame.ceiling = ceiling_.of(settings[LimiterSetting::ceiling].at(n), gain_of);

        // Of the frame that is told of now.
        const Frame& told = ago(PeakBetweenSamples::delay);
        std::array<double, 2> reduction{};
        for (std::size_t side = 0; side < 2; ++side) {
            const double at_sample = std::abs(told.sound[side]);
            const double top = std::max(at_sample, peaks_[side].next(frame.sound[side]));
            const double height = at_sample + between * (top - at_sample);
            peak = std::max(peak, std::abs(frame.sound[side]));
            reduction[side] = height > told.ceiling ? std::log(height / told.ceiling) : 0.0;
        }
        const double both = std::max(reduction[0], reduction[1]);
        for (std::size_t side = 0; side < 2; ++side) {
            frame.reduction[side] =
                std::max(reduction[side], reduction[side] + link * (both - reduction[side]));
        }

        std::array<double, 2> out = limited(paths_[now_], release, least_gain);
        if (path_fade_left_ != 0) {
            const std::array<double, 2> former = limited(paths_[1 - now_], release, least_gain);
            --path_fade_left_;
            const double share =
                static_cast<double>(path_fade_left_) / static_cast<double>(fade_frames_);
            for (std::size_t side = 0; side < 2; ++side) {
                out[side] += share * (former[side] - out[side]);
            }
        }
        left[n] = out[0];
        right[n] = out[1];
    }
    reading_ = {.input_db = decibels(peak), .reduction_db = std::max(0.0, -decibels(least_gain))};
}

void LimiterEffect::skip(Settings settings, const ModulationTime& /*time*/,
                         std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    if (!rested_) { // what is left in it is silent, but not what it was turned down by
        std::ranges::fill(ring_, Frame{});
        for (PeakBetweenSamples& each : peaks_) {
            each.reset();
        }
        quiet_ = ring_.size();
        rested_ = true;
    }
    const std::size_t last = frames - 1;
    between_.set_target(settings[LimiterSetting::between].at(last) >= 0.5 ? 1.0 : 0.0, 0);
    automatic_.set_target(settings[LimiterSetting::release_auto].at(last) >= 0.5 ? 1.0 : 0.0, 0);
    const Release release = release_at(settings, last);
    path_fade_left_ = 0;
    aim_latency(settings[LimiterSetting::look_ahead].at(last), release);
    path_fade_left_ = 0; // nothing sounds
    for (Side& side : paths_[now_].sides) {
        side.rest(release, frames);
    }
    reading_ = {};
}

bool LimiterEffect::rings() const noexcept EVENFLOW_REALTIME
{
    const std::size_t longest = path_fade_left_ != 0
                                    ? std::max(paths_[0].latency, paths_[1].latency)
                                    : paths_[now_].latency;
    return quiet_ < longest;
}

void LimiterEffect::reset() noexcept EVENFLOW_REALTIME
{
    std::ranges::fill(ring_, Frame{});
    quiet_ = ring_.size();
    rested_ = true;
    for (PeakBetweenSamples& each : peaks_) {
        each.reset();
    }
    for (Path& path : paths_) {
        for (Side& side : path.sides) {
            side.start(path.latency - PeakBetweenSamples::delay);
        }
    }
    path_fade_left_ = 0;
    started_ = false;
    between_ = {};
    automatic_ = {};
    reading_ = {};
}

} // namespace evenflow::engine

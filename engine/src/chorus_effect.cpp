// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chorus_effect.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

using S = ChorusSetting;
constexpr double longest_ms = 50.0; // with all of the depth
constexpr double fade_seconds = 0.01; // FX-2

} // namespace

ChorusEffect::ChorusEffect(double sample_rate, std::uint64_t seed)
    : sample_rate_(sample_rate),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate * fade_seconds)))),
      sides_{{{.line = SweptDelay(longest_ms * 1.0e-3 * sample_rate),
               .delays = {Gliding(sample_rate), Gliding(sample_rate), Gliding(sample_rate),
                          Gliding(sample_rate)}},
              {.line = SweptDelay(longest_ms * 1.0e-3 * sample_rate),
               .delays = {Gliding(sample_rate), Gliding(sample_rate), Gliding(sample_rate),
                          Gliding(sample_rate)}}}},
      lfo_(seed, fade_frames_),
      lingering_(sample_rate, static_cast<std::size_t>(std::ceil(longest_ms * 1.0e-3 * sample_rate))
                                  + BetweenSamples::points)
{
}

std::size_t ChorusEffect::voices_of(double value) noexcept EVENFLOW_REALTIME
{
    return 1 + static_cast<std::size_t>(
                   std::clamp(std::round(value), 0.0, static_cast<double>(most - 1)));
}

void ChorusEffect::process(Settings settings, const ModulationTime& time, double* left,
                           double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    if (!started_) {
        lfo_.start(EffectLfo::read(settings, S::lfo_waveform, 0).config, time);
        for (std::size_t voice = 0; voice < most; ++voice) {
            gains_[voice].set_target(voice < voices_of(settings[S::voices].at(0)) ? 1.0 : 0.0, 0);
        }
        started_ = true;
    }
    lfo_.begin_block(time);
    const double per_ms = sample_rate_ * 1.0e-3;
    std::array<double*, 2> const sounds{left, right};
    const bool lfo_steady = EffectLfo::steady(settings, S::lfo_waveform);
    EffectLfo::At lfo = EffectLfo::read(settings, S::lfo_waveform, 0);
    for (std::size_t n = 0; n < frames; ++n) {
        const std::size_t voices = voices_of(settings[S::voices].at(n));
        if (!lfo_steady) {
            lfo = EffectLfo::read(settings, S::lfo_waveform, n);
        }
        double ahead = std::fmod(lfo.phase / 360.0, 1.0);
        ahead += ahead < 0.0 ? 1.0 : 0.0;
        std::array<double, 2 * most> offsets{};
        std::array<double, 2 * most> moved{};
        for (std::size_t voice = 0; voice < most; ++voice) {
            const double place = static_cast<double>(voice % voices) / static_cast<double>(voices);
            offsets[voice] = place;
            offsets[most + voice] = place + ahead;
        }
        const double depth = settings[S::depth].at(n);
        lfo_.next(lfo, time, n, depth != 0.0, offsets, moved);

        double all = 0.0;
        double squares = 0.0;
        std::array<double, most> gains{};
        for (std::size_t voice = 0; voice < most; ++voice) {
            gains_[voice].set_target(voice < voices ? 1.0 : 0.0, fade_frames_);
            gains[voice] = gains_[voice].next();
            all += gains[voice];
            squares += gains[voice] * gains[voice];
        }
        const double loudness = 1.0 / std::sqrt(std::max(squares, 1.0e-9));
        const double back = settings[S::feedback].at(n) * 0.01 / std::max(all, 1.0e-9);
        const double cut =
            cut_.of(settings[S::low_dry].at(n), [this](double hz) noexcept EVENFLOW_REALTIME {
                const double g =
                    std::tan(std::numbers::pi * std::min(hz, 0.45 * sample_rate_) / sample_rate_);
                return g / (1.0 + g);
            });
        const double delay = settings[S::delay].at(n);

        std::array<double, 2> high{};
        std::array<double, 2> wet{};
        for (std::size_t side = 0; side < 2; ++side) {
            Side& at = sides_[side];
            const double way = (sounds[side][n] - at.low) * cut;
            const double low = at.low + way;
            at.low = low + way;
            high[side] = sounds[side][n] - low;
            at.line.put(high[side] + at.back);
            double sum = 0.0;
            for (std::size_t voice = 0; voice < most; ++voice) {
                const double late =
                    at.delays[voice].next((delay + depth * moved[side * most + voice]) * per_ms);
                if (gains[voice] != 0.0) {
                    sum += gains[voice] * at.line.ago(late, between_);
                }
            }
            at.back = back * sum;
            wet[side] = loudness * sum;
        }
        lingering_.hear(left[n], right[n], wet[0], wet[1]);
        const double middle = 0.5 * (wet[0] + wet[1]);
        const double apart = 0.5 * (wet[0] - wet[1]) * settings[S::width].at(n) * 0.01;
        const double mix = std::clamp(settings[S::mix].at(n) * 0.01, 0.0, 1.0);
        left[n] += mix * (middle + apart - high[0]);
        right[n] += mix * (middle - apart - high[1]);
    }
}

void ChorusEffect::skip(Settings settings, const ModulationTime& time,
                        std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    const EffectLfo::Config config =
        EffectLfo::read(settings, S::lfo_waveform, frames - 1).config;
    if (!started_) {
        lfo_.start(config, time);
        started_ = true;
    }
    lfo_.skip(config, settings[S::lfo_rate], time, frames);
    rest();
    for (std::size_t voice = 0; voice < most; ++voice) {
        gains_[voice].set_target(
            voice < voices_of(settings[S::voices].at(frames - 1)) ? 1.0 : 0.0, 0);
    }
}

void ChorusEffect::rest() noexcept EVENFLOW_REALTIME
{
    // What is left in the lines is below what is heard, and falls out of them.
    for (Side& side : sides_) {
        side.low = 0.0;
        side.back = 0.0;
        for (Gliding& delay : side.delays) {
            delay.reset();
        }
    }
}

// Twice its longest delay: what goes round has died away by then too.
std::size_t ChorusEffect::fills_in() const noexcept
{
    return static_cast<std::size_t>(2.0 * longest_ms * 1.0e-3 * sample_rate_);
}

void ChorusEffect::reset() noexcept EVENFLOW_REALTIME
{
    rest();
    for (Side& side : sides_) {
        side.line.reset();
    }
    gains_ = {};
    lfo_.reset();
    lingering_.reset();
    started_ = false;
}

} // namespace evenflow::engine

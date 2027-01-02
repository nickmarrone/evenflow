// SPDX-License-Identifier: AGPL-3.0-or-later

#include "phaser_effect.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

using S = PhaserSetting;
constexpr double fade_seconds = 0.01; // FX-2
// The envelope that follows the input is at 90 % after these.
constexpr double attack_seconds = 0.005;
constexpr double release_seconds = 0.15;
constexpr double most_followed = 4.0; // octaves, at 100 % and 0 dBFS

std::size_t pairs_of(double value) noexcept EVENFLOW_REALTIME
{
    return 1 + static_cast<std::size_t>(std::clamp(
                   std::round(value), 0.0, static_cast<double>(PhaserNotches::most_pairs - 1)));
}

} // namespace

PhaserEffect::PhaserEffect(double sample_rate, std::uint64_t seed)
    : fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate * fade_seconds)))),
      notches_(sample_rate), octaves_{Gliding(sample_rate), Gliding(sample_rate)},
      lfo_(seed, fade_frames_), lingering_(sample_rate, 1),
      attack_(1.0 - std::exp(-std::numbers::ln10 / (attack_seconds * sample_rate))),
      release_(1.0 - std::exp(-std::numbers::ln10 / (release_seconds * sample_rate)))
{
}

double PhaserEffect::Chain::next(double in, const PhaserNotches::Pairs& at, std::size_t pairs,
                                 double feedback) noexcept EVENFLOW_REALTIME
{
    // Each pair gives `through` of what goes in, and `kept` from before. So does the whole
    // chain, from which follows what goes in with what comes back at the same time.
    std::array<double, PhaserNotches::most_pairs> a1{};
    std::array<double, PhaserNotches::most_pairs> a2{};
    double through = 1.0;
    double kept = 0.0;
    for (std::size_t n = 0; n < pairs; ++n) {
        const double g = at.pitch[n];
        const double k = at.damping[n];
        a1[n] = 1.0 / (1.0 + g * (g + k));
        a2[n] = g * a1[n];
        const double one = 1.0 - 2.0 * k * a2[n];
        kept = one * kept - 2.0 * k * (a1[n] * first[n] - a2[n] * second[n]);
        through *= one;
    }
    double sound = (in + feedback * kept) / (1.0 - feedback * through);
    for (std::size_t n = 0; n < pairs; ++n) {
        const double g = at.pitch[n];
        const double way = sound - second[n];
        const double band = a1[n] * first[n] + a2[n] * way;
        const double low = second[n] + a2[n] * first[n] + g * a2[n] * way;
        first[n] = 2.0 * band - first[n];
        second[n] = 2.0 * low - second[n];
        sound -= 2.0 * at.damping[n] * band;
    }
    return sound;
}

void PhaserEffect::process(Settings settings, const ModulationTime& time, double* left,
                           double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    if (!started_) {
        lfo_.start(EffectLfo::read(settings, S::lfo_waveform, 0).config, time);
        now_.pairs = pairs_of(settings[S::stages].at(0));
        started_ = true;
    }
    lfo_.begin_block(time);
    std::array<double*, 2> const sounds{left, right};
    const bool lfo_steady = EffectLfo::steady(settings, S::lfo_waveform);
    EffectLfo::At lfo = EffectLfo::read(settings, S::lfo_waveform, 0);
    for (std::size_t n = 0; n < frames; ++n) {
        const std::size_t pairs = pairs_of(settings[S::stages].at(n));
        if (pairs != now_.pairs && fade_left_ == 0) {
            former_ = now_;
            now_ = {.pairs = pairs};
            fade_left_ = fade_frames_;
        }
        const double peak = std::max(std::abs(left[n]), std::abs(right[n]));
        envelope_ += (peak > envelope_ ? attack_ : release_) * (peak - envelope_);
        if (!lfo_steady) {
            lfo = EffectLfo::read(settings, S::lfo_waveform, n);
        }
        const double depth = settings[S::depth].at(n);
        const std::array<double, 2> moved = lfo_.next(lfo, time, n, depth != 0.0);
        const double octaves =
            above_lowest_.of(settings[S::frequency].at(n),
                             [](double hz) noexcept EVENFLOW_REALTIME {
                                 return std::log2(std::max(hz, PhaserNotches::lowest_hz)
                                                  / PhaserNotches::lowest_hz);
                             })
            + most_followed * settings[S::follow].at(n) * 0.01 * std::min(envelope_, 1.0);
        const double feedback = std::clamp(settings[S::feedback].at(n) * 0.01, -0.95, 0.95);
        const double mix = std::clamp(settings[S::mix].at(n) * 0.01, 0.0, 1.0);

        const double leaving = static_cast<double>(fade_left_) / static_cast<double>(fade_frames_);
        std::array<double, 2> wet{};
        for (std::size_t side = 0; side < 2; ++side) {
            const double at = octaves_[side].next(octaves + depth * moved[side]);
            const double in = sounds[side][n];
            wet[side] =
                now_.sides[side].next(in, notches_.at(now_.pairs, at), now_.pairs, feedback);
            if (fade_left_ != 0) {
                const double former = former_.sides[side].next(
                    in, notches_.at(former_.pairs, at), former_.pairs, feedback);
                wet[side] += leaving * (former - wet[side]);
            }
        }
        fade_left_ -= fade_left_ != 0 ? 1 : 0;
        lingering_.hear(left[n], right[n], wet[0], wet[1]);
        left[n] += mix * (wet[0] - left[n]);
        right[n] += mix * (wet[1] - right[n]);
    }
}

void PhaserEffect::skip(Settings settings, const ModulationTime& time,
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
    now_.pairs = pairs_of(settings[S::stages].at(frames - 1));
}

void PhaserEffect::rest() noexcept EVENFLOW_REALTIME
{
    now_ = {.pairs = now_.pairs};
    fade_left_ = 0;
    envelope_ = 0.0;
    for (Gliding& octaves : octaves_) {
        octaves.reset();
    }
}

// 50 ms: its filters have settled by then, also at the lowest notches.
std::size_t PhaserEffect::fills_in() const noexcept
{
    return 5 * fade_frames_;
}

void PhaserEffect::reset() noexcept EVENFLOW_REALTIME
{
    rest();
    lfo_.reset();
    lingering_.reset();
    started_ = false;
}

} // namespace evenflow::engine

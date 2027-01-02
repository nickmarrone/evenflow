// SPDX-License-Identifier: AGPL-3.0-or-later

#include "flanger_effect.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

using S = FlangerSetting;
constexpr double longest_ms = 30.0; // with all of the depth
constexpr double shortest_ms = 0.05;
// How late the dry sound is without Through Zero, and with it: half the longest way.
constexpr std::array<double, 2> dry_ms{0.0, 5.0};
constexpr double fade_seconds = 0.01; // FX-2

// What goes round is held at this, softly, however much of it does.
double held(double sound) noexcept EVENFLOW_REALTIME
{
    constexpr double straight = 2.0;
    const double size = std::abs(sound);
    return size <= straight ? sound : std::copysign(straight + std::tanh(size - straight), sound);
}

} // namespace

FlangerEffect::FlangerEffect(double sample_rate, std::uint64_t seed,
                             std::span<const double> settings)
    : sample_rate_(sample_rate),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate * fade_seconds)))),
      sides_{{{.line = SweptDelay(longest_ms * 1.0e-3 * sample_rate),
               .delay = Gliding(sample_rate)},
              {.line = SweptDelay(longest_ms * 1.0e-3 * sample_rate),
               .delay = Gliding(sample_rate)}}},
      dry_(sample_rate, dry_ms, settings.size() > S::through_zero ? settings[S::through_zero] : 0.0,
           fade_frames_),
      lfo_(seed, fade_frames_),
      lingering_(sample_rate, static_cast<std::size_t>(std::ceil(longest_ms * 1.0e-3 * sample_rate))
                                  + BetweenSamples::points)
{
}

void FlangerEffect::process(Settings settings, const ModulationTime& time, double* left,
                            double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    if (!started_) {
        lfo_.start(EffectLfo::read(settings, S::lfo_waveform, 0).config, time);
        started_ = true;
    }
    lfo_.begin_block(time);
    dry_.aim(settings[S::through_zero].at(0));
    const bool through = settings[S::through_zero].at(0) >= 0.5;
    const double per_ms = sample_rate_ * 1.0e-3;
    const double middle = std::round(dry_ms[1] * per_ms); // as late as the dry sound, exactly
    const double shortest = std::max(shortest_ms * per_ms, BetweenSamples::shortest);
    const bool lfo_steady = EffectLfo::steady(settings, S::lfo_waveform);
    EffectLfo::At lfo = EffectLfo::read(settings, S::lfo_waveform, 0);
    for (std::size_t n = 0; n < frames; ++n) {
        if (!lfo_steady) {
            lfo = EffectLfo::read(settings, S::lfo_waveform, n);
        }
        const double depth = settings[S::depth].at(n);
        const std::array<double, 2> moved = lfo_.next(lfo, time, n, depth != 0.0);
        const double feedback = settings[S::feedback].at(n) * 0.01;
        const double delay = through ? middle : settings[S::delay].at(n) * per_ms;
        const std::array<double, 2> in{left[n], right[n]};
        std::array<double, 2> wet{};
        for (std::size_t side = 0; side < 2; ++side) {
            Side& at = sides_[side];
            at.line.put(in[side] + at.back);
            const double late =
                std::max(shortest, at.delay.next(delay + depth * moved[side] * per_ms));
            wet[side] = at.line.ago(late, between_);
            at.back = held(feedback * wet[side]);
        }
        lingering_.hear(in[0], in[1], wet[0], wet[1]);
        const LookAheadDelay::Frame dry = dry_.next(in);
        const double mix = std::clamp(settings[S::mix].at(n) * 0.01, 0.0, 1.0);
        left[n] = dry[0] + mix * (wet[0] - dry[0]);
        right[n] = dry[1] + mix * (wet[1] - dry[1]);
    }
}

void FlangerEffect::skip(Settings settings, const ModulationTime& time,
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
    dry_.aim(settings[S::through_zero].at(frames - 1));
    dry_.skip(frames);
    for (Side& side : sides_) {
        side.back = 0.0;
        side.delay.reset();
    }
}

// Twice its longest delay: what goes round has died away by then too.
std::size_t FlangerEffect::fills_in() const noexcept
{
    return static_cast<std::size_t>(2.0 * longest_ms * 1.0e-3 * sample_rate_);
}

void FlangerEffect::reset() noexcept EVENFLOW_REALTIME
{
    for (Side& side : sides_) {
        side.line.reset();
        side.delay.reset();
        side.back = 0.0;
    }
    dry_.reset();
    lfo_.reset();
    lingering_.reset();
    started_ = false;
}

} // namespace evenflow::engine

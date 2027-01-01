// SPDX-License-Identifier: AGPL-3.0-or-later

#include "distortion_effect.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

constexpr double fade_seconds = 0.01; // FX-2
constexpr double direct_hz = 5.0;     // below it, what a lopsided curve makes is taken off
// Tightness cuts the lows between the stages from the first of these at 0 % to the second.
constexpr double loosest_hz = 20.0;
constexpr double tightest_hz = 800.0;

double gain_of(double db) noexcept EVENFLOW_REALTIME
{
    return std::pow(10.0, db / 20.0);
}

std::size_t place_of(double value, std::size_t count) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::size_t>(
        std::clamp(std::round(value), 0.0, static_cast<double>(count - 1)));
}

} // namespace

DistortionShape::DistortionShape(double sample_rate, std::size_t times)
    : sample_rate_(sample_rate), rate_(sample_rate * static_cast<double>(times)),
      fade_(static_cast<std::size_t>(std::lround(rate_ * fade_seconds))),
      fade_frames_(static_cast<std::size_t>(std::lround(sample_rate * fade_seconds))),
      direct_step_(1.0 - std::exp(-2.0 * std::numbers::pi * direct_hz / sample_rate))
{
    using Kind = BiquadShape::Kind;
    const auto part = [sample_rate](Kind kind, double hz, double q, double db) {
        return BiquadShape::of(kind, hz, q, db, sample_rate);
    };
    speakers_[DistortionSpeaker::small_box] = {
        part(Kind::low_cut, 220.0, 1.1, 0.0), part(Kind::high_cut, 5200.0, 0.8, 0.0),
        part(Kind::high_cut, 6500.0, 0.6, 0.0), part(Kind::bell, 1300.0, 1.2, 5.0),
        part(Kind::bell, 500.0, 1.0, -3.0)};
    speakers_[DistortionSpeaker::open_back] = {
        part(Kind::low_cut, 95.0, 0.9, 0.0), part(Kind::high_cut, 5000.0, 1.1, 0.0),
        part(Kind::high_cut, 5600.0, 0.6, 0.0), part(Kind::bell, 2600.0, 1.4, 5.0),
        part(Kind::bell, 420.0, 0.9, -3.5)};
    speakers_[DistortionSpeaker::tall_stack] = {
        part(Kind::low_cut, 75.0, 1.4, 0.0), part(Kind::high_cut, 4300.0, 1.2, 0.0),
        part(Kind::high_cut, 5000.0, 0.6, 0.0), part(Kind::bell, 3000.0, 1.8, 4.0),
        part(Kind::bell, 600.0, 0.8, -5.0)};
}

double DistortionShape::OnePole::high(double in, double step) noexcept EVENFLOW_REALTIME
{
    const double way = (in - low) * step;
    const double under = low + way;
    low = under + way;
    return in - under;
}

void DistortionShape::begin(BuiltInEffect::Settings settings, std::size_t n) noexcept
    EVENFLOW_REALTIME
{
    using S = DistortionSetting;
    const auto at = [settings, n](std::size_t setting) noexcept EVENFLOW_REALTIME {
        return settings[setting].at(n);
    };
    const double each = 0.5 * at(S::drive);
    gains_ = {stage_gain_[0].of(each + at(S::first_gain), gain_of),
              stage_gain_[1].of(each + at(S::second_gain), gain_of)};
    const auto step_of = [this](double hz) noexcept EVENFLOW_REALTIME {
        const double g = std::tan(std::numbers::pi * std::min(hz, 0.45 * rate_) / rate_);
        return g / (1.0 + g);
    };
    cut_steps_[0] = cut_step_[0].of(at(S::low_cut), step_of);
    cut_steps_[1] =
        cut_step_[1].of(at(S::tightness), [&](double percent) noexcept EVENFLOW_REALTIME {
            return step_of(loosest_hz * std::pow(tightest_hz / loosest_hz, percent * 0.01));
        });
    using Kind = BiquadShape::Kind;
    const auto tone = [&](std::size_t band, double db, Kind kind, double hz,
                          double q) noexcept EVENFLOW_REALTIME {
        if (db != tone_db_[band]) {
            tone_db_[band] = db;
            tones_[band] = db == 0.0 ? BiquadShape{} : BiquadShape::of(kind, hz, q, db, rate_);
        }
    };
    tone(0, at(S::low), Kind::low_shelf, 150.0, 0.7);
    tone(1, at(S::middle), Kind::bell, 700.0, 0.6);
    tone(2, at(S::high), Kind::high_shelf, 3200.0, 0.7);
    output_ = output_gain_.of(at(S::output), gain_of);

    crushes_.set_target(at(S::crush) >= 0.5 ? 1.0 : 0.0, fade_frames_);
    crush_ = crushes_.next();
    if (crush_ > 0.0) {
        steps_ = std::exp2(std::clamp(at(S::bits), 1.0, 16.0) - 1.0);
        hold_phase_ += std::min(1.0, at(S::rate) / sample_rate_);
        takes_ = hold_phase_ >= 1.0;
        hold_phase_ -= takes_ ? 1.0 : 0.0;
    } else {
        hold_phase_ = 1.0;
    }

    const std::size_t wanted = place_of(at(S::speaker), DistortionSpeaker::count);
    if (!begun_) {
        speaker_ = wanted;
    } else if (speaker_left_ != 0) {
        --speaker_left_; // one at a time
    } else if (wanted != speaker_) {
        former_speaker_ = speaker_;
        speaker_ = wanted;
        speaker_left_ = fade_frames_;
        for (Side& side : sides_) {
            side.former_speaker = side.speaker;
            side.speaker = {};
        }
    }
    begun_ = true;
    for (Side& side : sides_) {
        side.stages[0].aim(place_of(at(S::first_curve), ShapeCurve::count), fade_);
        side.stages[1].aim(place_of(at(S::second_curve), ShapeCurve::count), fade_);
    }
}

double DistortionShape::next(std::size_t side, double in) noexcept EVENFLOW_REALTIME
{
    Side& at = sides_[side];
    double out = in;
    for (std::size_t stage = 0; stage < at.stages.size(); ++stage) {
        out = at.stages[stage].next(gains_[stage] * at.cuts[stage].high(out, cut_steps_[stage]));
    }
    for (std::size_t band = 0; band < tones_.size(); ++band) {
        out = at.tone[band].next(out, tones_[band]);
    }
    return out;
}

double DistortionShape::after(std::size_t side, double in) noexcept EVENFLOW_REALTIME
{
    Side& at = sides_[side];
    at.direct += direct_step_ * (in - at.direct);
    double out = in - at.direct;
    if (crush_ > 0.0) {
        if (takes_) {
            at.held = std::round(out * steps_) / steps_;
        }
        out += crush_ * (at.held - out);
    }
    const auto through = [this](double sound, std::size_t which,
                                std::array<Biquad, speaker_parts>& parts) noexcept
                             EVENFLOW_REALTIME {
        if (which == DistortionSpeaker::off) {
            return sound;
        }
        for (std::size_t n = 0; n < speaker_parts; ++n) {
            sound = parts[n].next(sound, speakers_[which][n]);
        }
        return sound;
    };
    double heard = through(out, speaker_, at.speaker);
    if (speaker_left_ != 0) {
        const double share =
            static_cast<double>(speaker_left_) / static_cast<double>(fade_frames_);
        heard += share * (through(out, former_speaker_, at.former_speaker) - heard);
    }
    return heard * output_;
}

void DistortionShape::rest() noexcept EVENFLOW_REALTIME
{
    sides_ = {};
    begun_ = false;
    crushes_ = {};
    hold_phase_ = 1.0;
    speaker_left_ = 0;
}

} // namespace evenflow::engine

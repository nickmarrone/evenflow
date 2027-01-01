// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The distortion (DST-1 to DST-3): a low cut, two curves with a cut of the lows between them,
// a tone control of three bands, then fewer bits and samples if it crushes, and a loudspeaker.

#include "biquad.hpp"
#include "oversampled_effect.hpp"
#include "remembered.hpp"
#include "shaper.hpp"

#include <array>
#include <cstddef>

namespace evenflow::engine {

class DistortionShape {
public:
    static constexpr std::size_t quality = DistortionSetting::quality;
    static constexpr std::size_t mix = DistortionSetting::mix;

    DistortionShape(double sample_rate, std::size_t times);

    void begin(BuiltInEffect::Settings settings, std::size_t n) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Both next(Both in) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Both after(Both in) noexcept EVENFLOW_REALTIME;
    void rest() noexcept EVENFLOW_REALTIME;

    // What a loudspeaker is made of: a low cut, a high cut, and two bells.
    static constexpr std::size_t speaker_parts = 5;
    using Speaker = std::array<BiquadShape, speaker_parts>;

private:
    struct OnePole {
        Both low{};
        // What is above the cut that `step` is of.
        [[nodiscard]] Both high(Both in, double step) noexcept EVENFLOW_REALTIME;
    };
    // What it has of the sound.
    struct Held {
        std::array<OnePole, 2> cuts{};
        std::array<Shaper, 2> stages{};
        std::array<BiquadOf<Both>, 3> tone{};
        std::array<BiquadOf<Both>, speaker_parts> speaker{};
        std::array<BiquadOf<Both>, speaker_parts> former_speaker{};
        Both crushed{};
        Both direct{};
    };

    double sample_rate_;
    double rate_;
    std::size_t fade_;
    std::size_t fade_frames_;
    double direct_step_;
    std::array<Speaker, DistortionSpeaker::count> speakers_{};
    Held held_{};
    bool begun_ = false;

    std::array<double, 2> gains_{1.0, 1.0};
    std::array<double, 2> cut_steps_{};
    std::array<BiquadShape, 3> tones_{};
    std::array<double, 3> tone_db_{};
    std::array<Remembered, 2> stage_gain_{};
    std::array<Remembered, 2> cut_step_{};
    Remembered output_gain_{};
    double output_ = 1.0;

    GainRamp crushes_{};
    double crush_ = 0.0;
    double steps_ = 1.0;     // how many the word length has from 0 to 1
    double hold_phase_ = 1.0; // a new sample is taken when it comes to 1
    bool takes_ = true;

    std::size_t speaker_ = 0;
    std::size_t former_speaker_ = 0;
    std::size_t speaker_left_ = 0; // of the fade over from that one
};

using DistortionEffect = OversampledEffect<DistortionShape>;

} // namespace evenflow::engine

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the picture on an effect's card shows (FX-8, UI-81): the curve of the EQ and of the
// filter, the echoes of the delay, how the reverb dies away, what the saturator and the
// distortion make of a sound, the voices of the chorus, and the notches of the phaser and the
// flanger (UI-163). For the settings as their
// controls are, without what modulation adds.

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <span>
#include <string>
#include <vector>

namespace evenflow::app {

struct EffectPicture {
    // Heights from 0 to 1, at even steps from the left edge to the right one.
    std::vector<double> curve;
    std::vector<double> fainter_curve;
    // More of them, as faint: the further voices of the chorus.
    std::vector<std::vector<double>> voices;
    // For one that bends the sound: a cycle or two of a sine through it. The curve is then of
    // what comes out over what goes in, from the lowest to the highest, in a square at the left.
    std::vector<double> wave;
    // An upright bar: how far across it is and how high, from 0 to 1.
    struct Bar {
        double at = 0.0;
        double height = 0.0;
        bool faint = false;
        friend bool operator==(const Bar&, const Bar&) = default;
    };
    std::vector<Bar> bars;
    // Upright lines over the whole height, from 0 to 1 across.
    std::vector<double> marks;
    // The same in a few words.
    std::string words;
    friend bool operator==(const EffectPicture&, const EffectPicture&) = default;
};

// Whether there is one here for an effect of that kind.
[[nodiscard]] bool has_effect_picture(engine::EffectKind kind) noexcept;
[[nodiscard]] EffectPicture effect_picture(engine::EffectKind kind, std::span<const double> values,
                                           engine::Tempo tempo);

// How loud an effect passes on each of `frequencies`, in decibels, measured on what it makes
// of one click: so it says what the effect does.
[[nodiscard]] std::vector<double> effect_response_db(engine::EffectKind kind,
                                                     std::span<const double> values,
                                                     std::span<const double> frequencies);

} // namespace evenflow::app

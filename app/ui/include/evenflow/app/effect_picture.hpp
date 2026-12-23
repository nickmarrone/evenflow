// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the picture on an effect's card shows (FX-8, UI-81): the curve of the EQ and of the
// filter, the echoes of the delay, and how the reverb dies away. For the settings as their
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

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The presets that come with Evenflow for each effect (DEV-7). They are part of the program,
// not files, so nothing can overwrite them.

#include <evenflow/engine/effects.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace evenflow::engine {

struct BuiltInPreset {
    struct Value {
        std::size_t setting;
        double value;
    };
    std::string_view name;
    // The settings that are not as a new effect has them, without Mix.
    std::span<const Value> values;
};

// Those of an effect, in the order they are listed. Every effect has some.
[[nodiscard]] std::span<const BuiltInPreset> built_in_presets(EffectKind effect) noexcept;

// The effect's settings by the preset. Mix stays as it is in `now`, the settings it had: how
// much of an effect is wanted depends on where it is, on a Return or not (FX-4).
[[nodiscard]] std::vector<double> settings_of(EffectKind effect, const BuiltInPreset& preset,
                                              const std::vector<double>& now);

} // namespace evenflow::engine

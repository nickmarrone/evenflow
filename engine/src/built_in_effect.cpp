// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/built_in_effect.hpp>

#include "delay_effect.hpp"
#include "eq_effect.hpp"
#include "parametric_eq_effect.hpp"
#include "utility_effect.hpp"

#include <memory>

namespace evenflow::engine {

std::unique_ptr<BuiltInEffect> make_built_in_effect(EffectKind kind, double sample_rate)
{
    switch (kind) {
    case EffectKind::utility:
        return std::make_unique<UtilityEffect>(sample_rate);
    case EffectKind::eq:
        return std::make_unique<EqEffect>(sample_rate);
    case EffectKind::parametric_eq:
        return std::make_unique<ParametricEqEffect>(sample_rate);
    case EffectKind::delay:
        return std::make_unique<DelayEffect>(sample_rate);
    }
    return std::make_unique<UtilityEffect>(sample_rate);
}

} // namespace evenflow::engine

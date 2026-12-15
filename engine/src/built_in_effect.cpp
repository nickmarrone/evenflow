// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/built_in_effect.hpp>

#include "filter_effect.hpp"
#include "utility_effect.hpp"

namespace evenflow::engine {

std::unique_ptr<BuiltInEffect> make_built_in_effect(EffectKind kind, double sample_rate,
                                                    std::uint64_t seed)
{
    switch (kind) {
    case EffectKind::utility:
        return std::make_unique<UtilityEffect>(sample_rate);
    case EffectKind::filter:
        return std::make_unique<FilterEffect>(sample_rate, seed);
    }
    return nullptr;
}

} // namespace evenflow::engine

// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/built_in_effect.hpp>

#include "compressor_effect.hpp"
#include "utility_effect.hpp"

#include <vector>

namespace evenflow::engine {

std::unique_ptr<BuiltInEffect> make_built_in_effect(EffectKind kind, double sample_rate,
                                                    std::span<const double> settings)
{
    switch (kind) {
    case EffectKind::utility:
        return std::make_unique<UtilityEffect>(sample_rate);
    case EffectKind::compressor:
        return std::make_unique<CompressorEffect>(sample_rate, settings);
    }
    return nullptr;
}

std::unique_ptr<BuiltInEffect> make_built_in_effect(EffectKind kind, double sample_rate)
{
    const std::vector<double> values = effect_type(kind).initial();
    return make_built_in_effect(kind, sample_rate, values);
}

} // namespace evenflow::engine

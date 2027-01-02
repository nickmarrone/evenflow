// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/built_in_effect.hpp>

#include "chorus_effect.hpp"
#include "classic_filter_effect.hpp"
#include "compressor_effect.hpp"
#include "delay_effect.hpp"
#include "distortion_effect.hpp"
#include "eq_effect.hpp"
#include "filter_effect.hpp"
#include "flanger_effect.hpp"
#include "gate_effect.hpp"
#include "hardware_devices.hpp"
#include "limiter_effect.hpp"
#include "parametric_eq_effect.hpp"
#include "phaser_effect.hpp"
#include "reverb_effect.hpp"
#include "saturator_effect.hpp"
#include "utility_effect.hpp"

#include <memory>

namespace evenflow::engine {

std::unique_ptr<BuiltInEffect> make_built_in_effect(EffectKind kind, double sample_rate,
                                                    std::uint64_t seed,
                                                    std::span<const double> settings)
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
    case EffectKind::filter:
        return std::make_unique<FilterEffect>(sample_rate, seed);
    case EffectKind::compressor:
        return std::make_unique<CompressorEffect>(sample_rate, settings);
    case EffectKind::limiter:
        return std::make_unique<LimiterEffect>(sample_rate, settings);
    case EffectKind::gate:
        return std::make_unique<GateEffect>(sample_rate, settings);
    case EffectKind::saturator:
        return std::make_unique<SaturatorEffect>(sample_rate, settings);
    case EffectKind::distortion:
        return std::make_unique<DistortionEffect>(sample_rate, settings);
    case EffectKind::chorus:
        return std::make_unique<ChorusEffect>(sample_rate, seed);
    case EffectKind::phaser:
        return std::make_unique<PhaserEffect>(sample_rate, seed);
    case EffectKind::classic_filter:
        return std::make_unique<ClassicFilterEffect>(sample_rate, settings);
    case EffectKind::flanger:
        return std::make_unique<FlangerEffect>(sample_rate, seed, settings);
    case EffectKind::reverb:
        return std::make_unique<ReverbEffect>(sample_rate);
    case EffectKind::hardware_instrument:
        return std::make_unique<HardwareInstrument>(sample_rate);
    case EffectKind::hardware_effect:
        return std::make_unique<HardwareEffect>(sample_rate);
    case EffectKind::note_length:
    case EffectKind::arpeggiator:
    case EffectKind::chord:
    case EffectKind::scale:
    case EffectKind::random:
    case EffectKind::velocity:
        break; // it has no sound: make_note_effect()
    }
    return std::make_unique<UtilityEffect>(sample_rate);
}

} // namespace evenflow::engine

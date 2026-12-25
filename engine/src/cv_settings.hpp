// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The settings of a kind of Modulator as inputs of its CV module: the first `count` of them, in
// the order that the kind has them in, after Level and Bias.

#include <evenflow/engine/cv_kept_settings.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace evenflow::engine::detail {

inline constexpr std::size_t first_own_setting = ModulatorSetting::bias + 1;

// The inputs of a module, `inputs` of them, of which those in `choices` are lists and switches
// those in `gates` gates and those in `voltages` voltages. The rest are controls.
template <std::size_t inputs, std::size_t choices, std::size_t gates, std::size_t voltages = 0>
[[nodiscard]] constexpr std::array<CvInputPort, inputs>
cv_ports(const std::array<std::size_t, choices>& are_choices,
         const std::array<std::size_t, gates>& are_gates,
         const std::array<std::size_t, voltages>& are_voltages = {})
{
    std::array<CvInputPort, inputs> all{};
    all.fill({.kind = CvInputKind::control});
    for (const std::size_t n : are_choices) {
        all[n].kind = CvInputKind::choice;
    }
    for (const std::size_t n : are_gates) {
        all[n].kind = CvInputKind::gate;
    }
    for (const std::size_t n : are_voltages) {
        all[n].kind = CvInputKind::voltage;
    }
    return all;
}

// UI thread: what the inputs are set to.
template <typename Kind>
void put_settings(const Kind& kind, std::size_t count, std::vector<double>& inputs)
{
    const Modulator modulator{.kind = kind};
    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t setting = n + first_own_setting;
        inputs[n] = settings_of_kind<Kind>()[setting].range().travel_of(
            modulator_setting(modulator, setting));
    }
}

// The settings where the stretch begins, which is what a module reads first in every stretch.
template <typename Kind>
[[nodiscard]] const Kind& settings_from(const CvStretch& stretch, std::size_t count,
                                        CvKeptSettings<Kind>& kept) noexcept EVENFLOW_REALTIME
{
    if (kept.known && stretch.all_stand(count)) {
        return kept.from;
    }
    for (std::size_t n = 0; n < count; ++n) {
        if (kept.known && stretch.stands(n)) {
            continue;
        }
        const std::size_t setting = n + first_own_setting;
        set_modulator_setting(kept.from, setting,
                              settings_of_kind<Kind>()[setting].range().value_at(
                                  stretch.in(n).from));
    }
    kept.known = true;
    return kept.from;
}

// And where it ends, with those that move steadily.
template <typename Kind>
[[nodiscard]] const Kind& settings_to(const CvStretch& stretch, std::size_t count,
                                      CvKeptSettings<Kind>& kept) noexcept EVENFLOW_REALTIME
{
    if (stretch.all_stand(count)) {
        return kept.from;
    }
    bool moves = false;
    for (std::size_t n = 0; n < count; ++n) {
        const CvReading in = stretch.in(n);
        if (in.to == in.from) {
            continue;
        }
        const std::size_t setting = n + first_own_setting;
        const DestinationRange range = settings_of_kind<Kind>()[setting].range();
        if (range.steps > 0) {
            continue;
        }
        if (!moves) {
            kept.to = kept.from;
            moves = true;
        }
        set_modulator_setting(kept.to, setting, range.value_at(in.to));
    }
    return moves ? kept.to : kept.from;
}

} // namespace evenflow::engine::detail

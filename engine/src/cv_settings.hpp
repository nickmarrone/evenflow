// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The settings of a kind of Modulator as inputs of its CV module: the first `count` of them, in
// the order that the kind has them in, after Level and Bias.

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
// and those in `gates` gates. The rest are controls.
template <std::size_t inputs, std::size_t choices, std::size_t gates>
[[nodiscard]] constexpr std::array<CvInputPort, inputs>
cv_ports(const std::array<std::size_t, choices>& are_choices,
         const std::array<std::size_t, gates>& are_gates)
{
    std::array<CvInputPort, inputs> all{};
    all.fill({.kind = CvInputKind::control});
    for (const std::size_t n : are_choices) {
        all[n].kind = CvInputKind::choice;
    }
    for (const std::size_t n : are_gates) {
        all[n].kind = CvInputKind::gate;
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

// `kind` with the settings where the stretch begins; at its end, those that move steadily.
template <typename Kind>
[[nodiscard]] Kind read_settings(const CvStretch& stretch, std::size_t count, bool at_end,
                                 Kind kind = {}) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < count; ++n) {
        const CvReading in = stretch.in(n);
        const std::size_t setting = n + first_own_setting;
        const DestinationRange range = settings_of_kind<Kind>()[setting].range();
        set_modulator_setting(kind, setting,
                              range.value_at(at_end && range.steps == 0 ? in.to : in.from));
    }
    return kind;
}

} // namespace evenflow::engine::detail

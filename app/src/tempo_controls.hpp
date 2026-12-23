// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a control of a tempo or of the beats in a bar goes over: the transport bar's and
// a Scene's.

#include <evenflow/app/control_model.hpp>
#include <evenflow/engine/musical_time.hpp>

namespace evenflow::app {

[[nodiscard]] inline ControlSpec tempo_control()
{
    return {.min = engine::Tempo::min_hundredths_of_bpm / 100.0,
            .max = engine::Tempo::max_hundredths_of_bpm / 100.0,
            .default_value = engine::Tempo{}.bpm(),
            .unit = "BPM",
            .decimals = 2};
}

[[nodiscard]] inline ControlSpec beats_control()
{
    return {.min = engine::TimeSignature::min_numerator,
            .max = engine::TimeSignature::max_numerator,
            .default_value = static_cast<double>(engine::TimeSignature{}.numerator),
            .unit = "",
            .decimals = 0};
}

} // namespace evenflow::app

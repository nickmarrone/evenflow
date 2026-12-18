// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The curves the parametric EQ's panel draws (PEQ-7): what one band, and all of
// them with the Output gain, do to a sine at a frequency. They are the analogue
// curves the effect's filters follow within PEQ-6's tolerance, composed as the
// effect composes each band, so the picture is the sound.

#include <cstddef>
#include <span>

namespace evenflow::engine {

// The change one band makes, in dB, at `hz`. `settings` holds the effect's
// settings in the order of ParametricEqSetting, as numbers (the values the effect
// runs with). A band that is off changes nothing.
[[nodiscard]] double parametric_eq_band_db(std::span<const double> settings, std::size_t band,
                                           double hz) noexcept;

// The change all the bands and the Output gain make together, in dB, at `hz`.
[[nodiscard]] double parametric_eq_db(std::span<const double> settings, double hz) noexcept;

} // namespace evenflow::engine

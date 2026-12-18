// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The spectrum a parametric EQ's panel draws behind its curves (PEQ-7): how loud
// a stretch of sound is at each frequency of the picture.

#include <cstddef>
#include <span>
#include <vector>

namespace evenflow::app {

// The quietest level a spectrum shows, in dB of full scale.
inline constexpr double spectrum_floor_db = -120.0;

// `count` frequencies from 20 Hz to 20 kHz, the same ratio apart, lowest first.
[[nodiscard]] std::vector<double> picture_frequencies(std::size_t count);

// How loud `samples` is at each of `frequencies` (spaced as picture_frequencies()
// spaces them), in dB of full scale: a sine at full scale reads 0 dB. Each reads
// the loudest part of the spectrum that lies nearer to it than to its neighbours,
// so a sine between two of them still shows. The count of samples is a power of
// two; nothing is quieter than spectrum_floor_db.
[[nodiscard]] std::vector<double> spectrum_db(std::span<const float> samples,
                                              double sample_rate,
                                              std::span<const double> frequencies);

} // namespace evenflow::app

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>

namespace evenflow::kernels {

// The arithmetic on the spectra of a phase vocoder, as Rubber Band needs it
// (see cmake/ThirdParty.cmake). Outputs may not overlap inputs unless said
// otherwise. Real-time safe (RT-1).

// Magnitudes, and phases from -pi to pi that are exact to about 3e-7.
void to_polar(const float* real, const float* imag, float* magnitudes, float* phases,
              std::size_t count) noexcept;

// The reverse, for phases up to a few thousand either side of 0.
void from_polar(const float* magnitudes, const float* phases, float* real, float* imag,
                std::size_t count) noexcept;

// Brings phases into -pi to pi. In place if both are the same array.
void wrap_phases(const float* phases, float* wrapped, std::size_t count) noexcept;

// The phase that each bin arrives at by itself. Over one hop a bin is expected
// to turn by its number times `turn`; its `phases` tell what it really turned by
// since `previous`, and the result has turned by `ratio` times that since
// `previous_out`. `first` is the number of the first bin.
struct PhaseAdvance {
    const float* phases;
    const float* previous;
    const float* previous_out;
    float turn;
    float ratio;
    std::size_t first;
};

void advance_phases(const PhaseAdvance& advance, float* advanced, std::size_t count) noexcept;

} // namespace evenflow::kernels

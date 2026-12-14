// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace evenflow::engine {

// Whether every one of `count` samples is a number and not infinite (SIG-5). Looks
// at their bits, so a compiler can look at many at once.
template <typename Sample>
[[nodiscard]] bool all_finite(const Sample* samples, std::size_t count) noexcept EVENFLOW_REALTIME
{
    static_assert(std::is_same_v<Sample, float> || std::is_same_v<Sample, double>);
    using Bits = std::conditional_t<sizeof(Sample) == 4, std::uint32_t, std::uint64_t>;
    constexpr Bits exponent = sizeof(Sample) == 4 ? static_cast<Bits>(0x7f800000u)
                                                  : static_cast<Bits>(0x7ff0000000000000u);
    Bits broken = 0;
    for (std::size_t n = 0; n < count; ++n) {
        broken |= static_cast<Bits>((std::bit_cast<Bits>(samples[n]) & exponent) == exponent);
    }
    return broken == 0;
}

// Whether every one of `count` samples is a number between -`limit` and `limit`.
[[nodiscard]] inline bool all_within(const double* samples, std::size_t count,
                                     double limit) noexcept EVENFLOW_REALTIME
{
    bool within = true;
    for (std::size_t n = 0; n < count; ++n) {
        // Not so for what is not a number.
        within &= samples[n] >= -limit && samples[n] <= limit;
    }
    return within;
}

} // namespace evenflow::engine

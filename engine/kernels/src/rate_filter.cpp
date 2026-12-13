// SPDX-License-Identifier: AGPL-3.0-or-later

#include "dispatch.hpp"

#include <evenflow/kernels/rate_filter.hpp>

#include <cstring>

namespace evenflow::kernels {

namespace {

// The products summed at a time, to which taps() is rounded up.
constexpr std::size_t lanes = 16;

#if defined(__GNUC__) || defined(__clang__)

// Left to itself, GCC vectorises this sum across the wrong of its two loops, five
// times as slow. So the vectors are spelled out: four of four doubles.
using Floats = float __attribute__((vector_size(16)));
using Doubles = double __attribute__((vector_size(32)));

EVENFLOW_KERNEL_INLINE double weighed(const float* EVENFLOW_KERNEL_RESTRICT in,
                                      const float* EVENFLOW_KERNEL_RESTRICT weights,
                                      std::size_t taps) noexcept
{
    Doubles sums[4] = {};
    for (std::size_t tap = 0; tap < taps; tap += lanes) {
        for (std::size_t part = 0; part < 4; ++part) {
            Floats a;
            Floats b;
            std::memcpy(&a, in + tap + 4 * part, sizeof a);
            std::memcpy(&b, weights + tap + 4 * part, sizeof b);
            sums[part] += __builtin_convertvector(a, Doubles) * __builtin_convertvector(b, Doubles);
        }
    }
    const Doubles sum = sums[0] + sums[1] + sums[2] + sums[3];
    return sum[0] + sum[1] + sum[2] + sum[3];
}

#else

EVENFLOW_KERNEL_INLINE double weighed(const float* EVENFLOW_KERNEL_RESTRICT in,
                                      const float* EVENFLOW_KERNEL_RESTRICT weights,
                                      std::size_t taps) noexcept
{
    double sums[4] = {};
    for (std::size_t tap = 0; tap < taps; tap += 4) {
        for (std::size_t lane = 0; lane < 4; ++lane) {
            sums[lane] += static_cast<double>(in[tap + lane])
                          * static_cast<double>(weights[tap + lane]);
        }
    }
    return sums[0] + sums[1] + sums[2] + sums[3];
}

#endif

EVENFLOW_KERNEL_INLINE void filter(const float* EVENFLOW_KERNEL_RESTRICT in,
                                   const float* EVENFLOW_KERNEL_RESTRICT weights, std::size_t taps,
                                   std::size_t up, std::size_t down, std::size_t count,
                                   float* EVENFLOW_KERNEL_RESTRICT out) noexcept
{
    const std::size_t whole = down / up;
    const std::size_t rest = down % up;
    std::size_t phase = 0;
    for (std::size_t n = 0; n < count; ++n) {
        out[n] = static_cast<float>(weighed(in, weights + phase * taps, taps));
        in += whole;
        phase += rest;
        if (phase >= up) {
            phase -= up;
            ++in;
        }
    }
}

EVENFLOW_KERNEL_DISPATCH(dispatch_filter, filter)

} // namespace

RateFilter::RateFilter(std::size_t up, std::size_t down, std::size_t reach)
    : up_(up),
      down_(down),
      reach_(reach),
      taps_((2 * reach + 1 + lanes - 1) / lanes * lanes),
      weights_(up * taps_)
{
}

void RateFilter::run(const float* in, float* out, std::size_t count) const noexcept
{
    dispatch_filter(in - reach_, weights_.data(), taps_, up_, down_, count, out);
}

} // namespace evenflow::kernels

// SPDX-License-Identifier: AGPL-3.0-or-later

#include "dispatch.hpp"

#include <evenflow/kernels/phase.hpp>

#include <cmath>
#include <cstdint>

namespace evenflow::kernels {

namespace {

constexpr float pi = 3.14159265358979323846F;
constexpr float half_pi = 1.57079632679489661923F;

// The nearest whole number, for what fits an int: unlike std::round, every
// processor has an instruction for it that does several at once.
EVENFLOW_KERNEL_INLINE std::int32_t nearest(float x) noexcept
{
    return static_cast<std::int32_t>(x + (x < 0.0F ? -0.5F : 0.5F));
}

// 2 pi in two parts, the first with so few bits that `turns` times it is exact.
EVENFLOW_KERNEL_INLINE float wrapped(float phase) noexcept
{
    constexpr float per_turn = 0.159154943091895335769F;
    constexpr float high = 6.28125F;
    constexpr float low = 1.93530717958647692529e-3F;
    const float turns = static_cast<float>(nearest(phase * per_turn));
    return (phase - turns * high) - turns * low;
}

// atan(x) for x from 0 to 1.
EVENFLOW_KERNEL_INLINE float arctangent(float x) noexcept
{
    const float s = x * x;
    float p = 0x1.7ed1ccp-9F;
    p = p * s - 0x1.0c2c08p-6F;
    p = p * s + 0x1.61fdd0p-5F;
    p = p * s - 0x1.3556b2p-4F;
    p = p * s + 0x1.b4e128p-4F;
    p = p * s - 0x1.230ad2p-3F;
    p = p * s + 0x1.9978ecp-3F;
    p = p * s - 0x1.5554dcp-2F;
    return p * s * x + x;
}

EVENFLOW_KERNEL_INLINE void polar(const float* EVENFLOW_KERNEL_RESTRICT real,
                                  const float* EVENFLOW_KERNEL_RESTRICT imag,
                                  float* EVENFLOW_KERNEL_RESTRICT magnitudes,
                                  float* EVENFLOW_KERNEL_RESTRICT phases,
                                  std::size_t count) noexcept
{
    for (std::size_t i = 0; i < count; ++i) {
        const float re = real[i];
        const float im = imag[i];
        magnitudes[i] = std::sqrt(re * re + im * im);
        const float across = std::fabs(re);
        const float up = std::fabs(im);
        const float most = across < up ? up : across;
        const float least = across < up ? across : up;
        // 0 / 0 is the phase 0.
        const float ratio = least / (most > 0.0F ? most : 1.0F);
        const float angle = arctangent(ratio);
        const float quadrant = across < up ? half_pi - angle : angle;
        const float half = re < 0.0F ? pi - quadrant : quadrant;
        phases[i] = im < 0.0F ? -half : half;
    }
}

EVENFLOW_KERNEL_INLINE void cartesian(const float* EVENFLOW_KERNEL_RESTRICT magnitudes,
                                      const float* EVENFLOW_KERNEL_RESTRICT phases,
                                      float* EVENFLOW_KERNEL_RESTRICT real,
                                      float* EVENFLOW_KERNEL_RESTRICT imag,
                                      std::size_t count) noexcept
{
    constexpr float per_quarter = 0.636619772367581343076F;
    constexpr float high = 1.5703125F;
    constexpr float low = 4.8382679489661923e-4F;
    for (std::size_t i = 0; i < count; ++i) {
        const float phase = phases[i];
        const std::int32_t quarters = nearest(phase * per_quarter);
        const float turned = static_cast<float>(quarters);
        const float x = (phase - turned * high) - turned * low;
        const float s = x * x;
        // Within a quarter turn around 0.
        const float sine =
            x + x * s * (-1.6666654611e-1F + s * (8.3321608736e-3F - s * 1.9515295891e-4F));
        const float cosine =
            1.0F - 0.5F * s
            + s * s
                  * (4.166664568298827e-2F
                     + s * (-1.388731625493765e-3F + s * 2.443315711809948e-5F));
        const bool odd = (quarters & 1) != 0;
        const float along = odd ? sine : cosine;
        const float up = odd ? cosine : sine;
        const float magnitude = magnitudes[i];
        real[i] = magnitude * (((quarters + 1) & 2) != 0 ? -along : along);
        imag[i] = magnitude * ((quarters & 2) != 0 ? -up : up);
    }
}

EVENFLOW_KERNEL_INLINE void wrap(const float* phases, float* out, std::size_t count) noexcept
{
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = wrapped(phases[i]);
    }
}

EVENFLOW_KERNEL_INLINE void advance(const float* EVENFLOW_KERNEL_RESTRICT phases,
                                    const float* EVENFLOW_KERNEL_RESTRICT previous,
                                    const float* EVENFLOW_KERNEL_RESTRICT previous_out, float turn,
                                    float ratio, std::int32_t first,
                                    float* EVENFLOW_KERNEL_RESTRICT advanced,
                                    std::int32_t count) noexcept
{
    for (std::int32_t i = 0; i < count; ++i) {
        const float expected = turn * static_cast<float>(first + i);
        const float error = wrapped(phases[i] - previous[i] - expected);
        advanced[i] = previous_out[i] + ratio * (expected + error);
    }
}

EVENFLOW_KERNEL_DISPATCH(dispatch_polar, polar)
EVENFLOW_KERNEL_DISPATCH(dispatch_cartesian, cartesian)
EVENFLOW_KERNEL_DISPATCH(dispatch_wrap, wrap)
EVENFLOW_KERNEL_DISPATCH(dispatch_advance, advance)

} // namespace

void to_polar(const float* real, const float* imag, float* magnitudes, float* phases,
              std::size_t count) noexcept
{
    dispatch_polar(real, imag, magnitudes, phases, count);
}

void from_polar(const float* magnitudes, const float* phases, float* real, float* imag,
                std::size_t count) noexcept
{
    dispatch_cartesian(magnitudes, phases, real, imag, count);
}

void wrap_phases(const float* phases, float* wrapped_phases, std::size_t count) noexcept
{
    dispatch_wrap(phases, wrapped_phases, count);
}

void advance_phases(const PhaseAdvance& a, float* advanced, std::size_t count) noexcept
{
    dispatch_advance(a.phases, a.previous, a.previous_out, a.turn, a.ratio,
                     static_cast<std::int32_t>(a.first), advanced,
                     static_cast<std::int32_t>(count));
}

} // namespace evenflow::kernels

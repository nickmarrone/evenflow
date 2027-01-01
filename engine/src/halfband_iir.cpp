// SPDX-License-Identifier: AGPL-3.0-or-later

#include "halfband_iir.hpp"

#include <algorithm>
#include <cstddef>

namespace evenflow::engine {

namespace {

// Two allpass chains of a polyphase IIR halfband, each section a first-order
// allpass (a + z^-1) / (1 + a z^-1) in the square of the sampling rate. The
// chain of six is A0 and the chain of five A1 in H(z) = (A0(z^2) + z^-1
// A1(z^2)) / 2. Their coefficients were designed offline from the elliptic
// halfband phase equations (Valenzuela & Constantinides, "Digital signal
// processing schemes for efficient interpolation and decimation", 1983;
// Regalia, Mitra & Vaidyanathan, "The digital all-pass filter", 1988), by a
// least-squares fit of the phase difference to w/2 on the passband. At
// 44.1 kHz they are flat to 0.1 dB to 20 kHz and attenuate at least 90 dB
// from 24 kHz, with more than 110 dB in the stopband.
constexpr std::array<double, 6> halfband_a0{
    0.019560009542381077, 0.16045359223220648, 0.37709195939321266,
    0.59766378201948211,  0.78842198058005908, 0.95721202562737062};
constexpr std::array<double, 5> halfband_a1{
    0.075508246966811826, 0.264386972903696, 0.49008472468691094,
    0.69711903593268365,  0.87376239989248472};

template <typename Sample, std::size_t Count>
Sample allpass_chain(Sample value, std::array<Sample, Count>& states,
                     const std::array<double, Count>& coefficients) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < Count; ++n) {
        const Sample output = coefficients[n] * value + states[n];
        states[n] = value - coefficients[n] * output;
        value = output;
    }
    return value;
}

} // namespace

template <typename Sample>
std::array<Sample, 2> HalfbandIirOf<Sample>::up(Sample in) noexcept EVENFLOW_REALTIME
{
    const Sample first = allpass_chain(in, up_a0_, halfband_a0);
    return {first, allpass_chain(in, up_a1_, halfband_a1)};
}

template <typename Sample>
Sample HalfbandIirOf<Sample>::down(Sample first, Sample second) noexcept EVENFLOW_REALTIME
{
    const Sample even = allpass_chain(first, down_a0_, halfband_a0);
    const Sample out = 0.5 * (even + down_a1_previous_);
    down_a1_previous_ = allpass_chain(second, down_a1_, halfband_a1);
    return out;
}

template <typename Sample>
bool HalfbandIirOf<Sample>::rings(double threshold) const noexcept EVENFLOW_REALTIME
{
    const auto any = [threshold](const auto& states) noexcept EVENFLOW_REALTIME {
        return std::ranges::any_of(states, [threshold](Sample state) noexcept EVENFLOW_REALTIME {
            return loudest(state) > threshold;
        });
    };
    return any(up_a0_) || any(up_a1_) || any(down_a0_) || any(down_a1_)
           || loudest(down_a1_previous_) > threshold;
}

template class HalfbandIirOf<double>;
template class HalfbandIirOf<Both>;

} // namespace evenflow::engine

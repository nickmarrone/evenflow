// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hardware_instrument.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr double ramp_seconds = 0.005;
constexpr double close_seconds = 0.02;

std::size_t frames_in(double seconds, double sample_rate) noexcept
{
    return static_cast<std::size_t>(std::max(1L, std::lround(seconds * sample_rate)));
}

} // namespace

HardwareInstrument::HardwareInstrument(double sample_rate)
    : ramp_frames_(frames_in(ramp_seconds, sample_rate)),
      close_frames_(frames_in(close_seconds, sample_rate))
{
}

void HardwareInstrument::process(Settings settings, const ModulationTime& /*time*/, double* left,
                                 double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    // Where it is closed only for the first of them.
    const std::size_t waits = std::min(closed_, frames);
    closed_ -= waits;
    heard_.follow(from_, waits == 0, ramp_frames_);
    heard_.add_to(left, right, inputs_, frames);
    const DestinationBlock& gain = settings[HardwareInstrumentSetting::gain];
    for (std::size_t n = 0; n < frames; ++n) {
        left[n] *= gain.at(n);
        right[n] *= gain.at(n);
    }
}

void HardwareInstrument::skip(Settings /*settings*/, const ModulationTime& /*time*/,
                              std::size_t frames) noexcept EVENFLOW_REALTIME
{
    closed_ -= std::min(closed_, frames);
}

void HardwareInstrument::reset() noexcept EVENFLOW_REALTIME
{
    heard_ = {};
    closed_ = close_frames_;
}

} // namespace evenflow::engine

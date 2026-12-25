// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hardware_devices.hpp"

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

GearReturn::GearReturn(double sample_rate)
    : ramp_frames_(frames_in(ramp_seconds, sample_rate)),
      close_frames_(frames_in(close_seconds, sample_rate))
{
}

double GearReturn::bring(double* left, double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    std::fill_n(left, frames, 0.0);
    std::fill_n(right, frames, 0.0);
    // Where it is closed only for the first of them.
    const std::size_t waits = std::min(closed_, frames);
    closed_ -= waits;
    heard_.follow(from_, waits == 0, ramp_frames_);
    heard_.add_to(left, right, inputs_, frames);
    double loudest = 0.0;
    for (std::size_t n = 0; n < frames; ++n) {
        loudest = std::max({loudest, std::abs(left[n]), std::abs(right[n])});
    }
    return loudest;
}

void GearReturn::skip(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    closed_ -= std::min(closed_, frames);
}

void GearReturn::clear() noexcept EVENFLOW_REALTIME
{
    heard_ = {};
    closed_ = close_frames_;
}

void HardwareInstrument::process(Settings settings, const ModulationTime& /*time*/, double* left,
                                 double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    *came_in_ = return_.bring(left, right, frames);
    const DestinationBlock& gain = settings[HardwareInstrumentSetting::gain];
    for (std::size_t n = 0; n < frames; ++n) {
        left[n] *= gain.at(n);
        right[n] *= gain.at(n);
    }
}

void HardwareEffect::process(Settings settings, const ModulationTime& /*time*/, double* left,
                             double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const DestinationBlock& send = settings[HardwareEffectSetting::send];
    for (std::size_t n = 0; n < frames; ++n) {
        sound_.send_left[n] = left[n] * send.at(n);
        sound_.send_right[n] = right[n] * send.at(n);
    }
    *sound_.came_in = return_.bring(left, right, frames);
    const DestinationBlock& gain = settings[HardwareEffectSetting::back];
    const DestinationBlock& mix = settings[HardwareEffectSetting::mix];
    for (std::size_t n = 0; n < frames; ++n) {
        const double wet = mix.at(n) / 100.0;
        left[n] = wet * gain.at(n) * left[n] + (1.0 - wet) * sound_.dry_left[n];
        right[n] = wet * gain.at(n) * right[n] + (1.0 - wet) * sound_.dry_right[n];
    }
}

} // namespace evenflow::engine

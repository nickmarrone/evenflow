// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/input_meters.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::engine {

void InputMeters::measure(std::span<const float* const> channels, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t count = std::min(channels.size(), max_channels);
    for (std::size_t n = 0; n < count; ++n) {
        const float* const in = channels[n];
        if (in == nullptr) {
            continue;
        }
        Channel& channel = channels_[n];
        float peak = 0.0f;
        double sum = 0.0;
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const float magnitude = std::fabs(in[frame]);
            sum += magnitude <= std::numeric_limits<float>::max()
                       ? static_cast<double>(in[frame])
                       : 0.0;
            // What is not a number, or infinite, is silence (SIG-5).
            const bool counts =
                magnitude > peak && magnitude <= std::numeric_limits<float>::max();
            peak = counts ? magnitude : peak;
        }
        if (frames > 0) {
            const auto over = static_cast<double>(frames);
            const double before = channel.steady.load(std::memory_order_relaxed);
            channel.steady.store(before
                                     + (sum / over - before)
                                           * (1.0 - std::exp(-over / steady_samples)),
                                 std::memory_order_relaxed);
        }
        for (std::atomic<float>& kept : channel.peaks) {
            if (peak > kept.load(std::memory_order_relaxed)) {
                kept.store(peak, std::memory_order_relaxed);
            }
        }
        if (peak < full_scale) {
            channel.run = 0;
            continue;
        }
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const float magnitude = std::fabs(in[frame]);
            const bool full =
                magnitude >= full_scale && magnitude <= std::numeric_limits<float>::max();
            channel.run = full ? std::min(channel.run + 1, clip_samples) : 0;
            if (channel.run == clip_samples) {
                channel.clipped.store(true, std::memory_order_relaxed);
            }
        }
    }
}

double InputMeters::take_peak(std::uint32_t channel, Reader reader) noexcept
{
    return channel < max_channels
               ? static_cast<double>(
                   channels_[channel].peaks[static_cast<std::size_t>(reader)].exchange(
                       0.0f, std::memory_order_relaxed))
               : 0.0;
}

bool InputMeters::clipped(std::uint32_t channel) const noexcept
{
    return channel < max_channels && channels_[channel].clipped.load(std::memory_order_relaxed);
}

void InputMeters::clear_clip(std::uint32_t channel) noexcept
{
    if (channel < max_channels) {
        channels_[channel].clipped.store(false, std::memory_order_relaxed);
    }
}

} // namespace evenflow::engine

// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/output_latency.hpp>

#include <cmath>

namespace evenflow::app {

namespace {

double ms_of(double frames, double sample_rate) noexcept
{
    return sample_rate > 0.0 ? 1000.0 * frames / sample_rate : 0.0;
}

// Tenths of a millisecond, without the locale's decimal sign.
std::string ms_text(long tenths)
{
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " ms";
}

} // namespace

double OutputLatency::total_ms() const noexcept
{
    return ms_of(static_cast<double>(device_frames) + static_cast<double>(compensation_frames),
                 sample_rate);
}

std::string latency_text(const OutputLatency& latency)
{
    const long total = std::lround(10.0 * latency.total_ms());
    if (latency.compensation_frames == 0) {
        return ms_text(total);
    }
    // The second part is what is left of the total, so that the parts add up.
    const long device = std::lround(
        10.0 * ms_of(static_cast<double>(latency.device_frames), latency.sample_rate));
    return ms_text(total) + " (device " + ms_text(device) + ", plugins " + ms_text(total - device)
           + ")";
}

} // namespace evenflow::app

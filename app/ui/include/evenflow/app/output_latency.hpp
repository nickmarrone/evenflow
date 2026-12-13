// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

namespace evenflow::app {

// How long after its musical time a sound is heard (LAT-3): what the device
// adds, and how late every path is so that those with latent plugins are
// together with the rest (LAT-1).
struct OutputLatency {
    double sample_rate = 0.0;
    std::uint32_t device_frames = 0;
    std::uint32_t compensation_frames = 0;

    [[nodiscard]] double total_ms() const noexcept;

    friend bool operator==(const OutputLatency&, const OutputLatency&) = default;
};

// "12.3 ms (device 5.3 ms, plugins 7.0 ms)", or only the total while no plugin
// is latent.
[[nodiscard]] std::string latency_text(const OutputLatency& latency);

} // namespace evenflow::app

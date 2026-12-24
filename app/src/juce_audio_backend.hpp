// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/audio_session.hpp>
#include <evenflow/engine/performance_monitor.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace evenflow::app {

// What the audio settings page shows about one device.
struct DeviceInfo {
    std::string name;
    std::vector<double> sample_rates;         // supported by Evenflow (IO-3) and the device
    std::vector<std::uint32_t> buffer_sizes;  // within 16 to 4096 (IO-3)
    std::size_t input_channels = 0;
    std::size_t output_channels = 0;
};

// The plain ALSA fallback (IO-1), through JUCE's ALSA back end (ADR 0011).
// Opens the settings' device (the system default when none is named) at its
// rate and buffer size, with as many of the named channels as the device has.
// Throws, with the reason, if nothing can be opened. Linux only.
[[nodiscard]] BackendCandidate alsa_candidate(engine::PerformanceMonitor* monitor = nullptr);

// The ALSA devices, for the settings page. Opens each briefly to ask what it
// offers, so call it when the page opens, not while painting.
[[nodiscard]] std::vector<DeviceInfo> list_alsa_devices();

} // namespace evenflow::app

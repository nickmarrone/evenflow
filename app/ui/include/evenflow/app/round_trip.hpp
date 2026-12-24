// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/audio_settings.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace evenflow::app {

// How long a sound takes from an output of the device, straight into an input of it
// (LAT-6): what the device tells of both, and the correction the user measured or typed.
struct RoundTrip {
    double sample_rate = 0.0;
    std::uint32_t buffer_frames = 0;
    std::uint32_t output_frames = 0;
    std::uint32_t input_frames = 0;
    // That of another rate or buffer size where there is none for these (LAT-7).
    std::optional<LatencyCorrection> correction{};

    [[nodiscard]] std::int64_t device_frames() const noexcept;
    [[nodiscard]] std::int64_t correction_frames() const noexcept;
    // Never below 0.
    [[nodiscard]] std::int64_t total_frames() const noexcept;
    // How late what comes in is, with the correction: all of it is the input's, since what
    // goes out leaves as late as the device tells.
    [[nodiscard]] std::int64_t corrected_input_frames() const noexcept;
    // Whether the correction is that of this rate and buffer size.
    [[nodiscard]] bool is_measured() const noexcept;

    friend bool operator==(const RoundTrip&, const RoundTrip&) = default;
};

// "10.7 ms, 513 samples", for any number of frames; "+0.7 ms, 33 samples" with a sign.
[[nodiscard]] std::string frames_text(std::int64_t frames, double sample_rate,
                                      bool with_sign = false);
// "10.7 ms, 513 samples. The device says 10.0 ms, and the correction adds 0.7 ms", and
// where that comes from if it was made for another rate or buffer size.
[[nodiscard]] std::string round_trip_text(const RoundTrip& trip);

} // namespace evenflow::app

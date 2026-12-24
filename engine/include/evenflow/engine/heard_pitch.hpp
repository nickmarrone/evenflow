// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <optional>
#include <span>

namespace evenflow::engine {

// The pitch of a steady sound (TUN-4), whatever its waveform.
struct HeardPitch {
    static constexpr double lowest_hz = 16.0;
    static constexpr double highest_hz = 8'000.0;
    // Quieter than this it is not listened to; -40 dBFS is to be heard.
    static constexpr double least_db = -55.0;
    // What it takes to tell it within 0.2 cents.
    static constexpr double least_periods = 20.0;
    static constexpr double least_seconds = 0.1;
    // A sound that moves by more than this while it is heard is not steady.
    static constexpr double steady_cents = 3.0;

    double hz = 0.0;
    // How far apart its pitch was in the parts of what was heard.
    double moves_cents = 0.0;

    [[nodiscard]] bool steady() const noexcept { return moves_cents <= steady_cents; }
};

// The pitch of all of `sound`, or nothing if it is too quiet, or has none. Over fewer than
// HeardPitch::least_periods it is told less exactly; with fewer than four, not at all. Not
// for the audio thread: it takes some milliseconds.
[[nodiscard]] std::optional<HeardPitch> hear_pitch(std::span<const float> sound,
                                                   double sample_rate);

// How far `hz` is above `wanted`, in cents.
[[nodiscard]] double cents_above(double hz, double wanted) noexcept;

} // namespace evenflow::engine

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The tempo and the beats that the transients of a file tell (AUD-54 to AUD-57). Nothing here
// is for the audio thread. `transients` are those that count, in order.

#include <evenflow/engine/transients.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// The tempo of a piece whose beat is steady.
struct FoundTempo {
    double bpm = 0.0;
    // The first beat, in frames: 0 or later.
    double first_beat = 0.0;
    // Whether the transients agree on it, all along the file.
    bool sure = false;
};

// `frames`: how long the file is. Nothing if there are too few transients to tell one. The
// tempo can be half or double what a listener would say (AUD-55).
[[nodiscard]] std::optional<FoundTempo> find_tempo(std::span<const Transient> transients,
                                                   std::size_t frames, std::uint32_t sample_rate);

struct Beat {
    double frame = 0.0;
    // There is a transient at it; otherwise it is where one would be, between those that have.
    bool told = false;

    friend bool operator==(const Beat&, const Beat&) = default;
};

// The beats of a piece whose tempo wanders around `bpm`, in order, as far as the transients
// tell them (AUD-57): from the first told one to the last.
[[nodiscard]] std::vector<Beat> follow_beats(std::span<const Transient> transients,
                                             std::size_t frames, std::uint32_t sample_rate,
                                             double bpm);

// Whether a file that is taken as a clean loop of `beats` quarter notes has its transients on
// the sixteenths of them, straight or swung (AUD-54).
[[nodiscard]] bool fits_beats(std::span<const Transient> transients, std::size_t frames,
                              std::uint32_t sample_rate, double beats);

} // namespace evenflow::engine

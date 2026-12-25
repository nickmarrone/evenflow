// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The clock of a modular (SYNC-17, SYNC-18), heard on Hardware CV ins.

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/hardware_cv_in.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

// A CvClockSource with the inputs it names.
struct CvClockInputs {
    CvInput clock;
    std::optional<CvInput> reset{};
    std::optional<CvInput> run{};
    CvClockSource source{};

    friend bool operator==(const CvClockInputs&, const CvClockInputs&) = default;
};

// What the transport follows (SYNC-10).
struct ClockSource {
    std::optional<std::size_t> midi_input{}; // by its index
    std::uint64_t modular = 0;               // the number of its clock, or 0

    [[nodiscard]] bool is_modular() const noexcept { return modular > 0; }
    [[nodiscard]] bool exists() const noexcept { return midi_input || is_modular(); }
    friend bool operator==(const ClockSource&, const ClockSource&) = default;
};

// Tells its gates as the messages of a MIDI clock: a pulse as a clock, reset as a start, and run
// as continue and stop. What they do to the transport is a little different (IncomingClock).
class CvClockGates {
public:
    void prepare(double sample_rate) noexcept EVENFLOW_REALTIME;
    // Of what comes on one frame, the pulse is the last.
    void hear(const CvClockInputs& inputs, std::span<const float* const> channels,
              std::uint32_t frames, MidiBuffer& messages) noexcept EVENFLOW_REALTIME;

private:
    double keeps_ = 0.99;
    HeardGate clock_;
    HeardGate reset_;
    HeardGate run_;
};

} // namespace evenflow::engine

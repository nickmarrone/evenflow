// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The MIDI effects that make of each note another one, or none, as it starts: Scale (SCA-1),
// Random (NRN-1) and Velocity (NRN-2).

#include "note_chance.hpp"
#include "note_effect.hpp"

#include <evenflow/engine/effects.hpp>

#include <optional>

namespace evenflow::engine {

class NoteChanger : public NoteEffect {
public:
    void process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                 std::span<const double> settings,
                 NoteWriter& out) noexcept EVENFLOW_REALTIME final;
    void reset() noexcept EVENFLOW_REALTIME override { made_ = {}; }

protected:
    struct Note {
        int pitch = 0; // out of the range of notes, it is none
        double velocity = 0.0;
    };
    [[nodiscard]] virtual std::optional<Note>
    change(const Note& note, std::span<const double> settings) noexcept EVENFLOW_REALTIME = 0;

    NoteChance chance_;

private:
    // What each key plays.
    std::array<std::optional<std::uint8_t>, MidiNote::max_pitch + 1U> made_{};
};

class ScaleEffect final : public NoteChanger {
    [[nodiscard]] std::optional<Note>
    change(const Note& note, std::span<const double> settings) noexcept EVENFLOW_REALTIME override;
};

class RandomEffect final : public NoteChanger {
    [[nodiscard]] std::optional<Note>
    change(const Note& note, std::span<const double> settings) noexcept EVENFLOW_REALTIME override;
};

class VelocityEffect final : public NoteChanger {
    [[nodiscard]] std::optional<Note>
    change(const Note& note, std::span<const double> settings) noexcept EVENFLOW_REALTIME override;
};

} // namespace evenflow::engine

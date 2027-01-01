// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Chord (CHD-1): adds up to six notes to each, together with it or one after the other.

#include "note_effect.hpp"

#include <evenflow/engine/effects.hpp>

namespace evenflow::engine {

class ChordEffect final : public NoteEffect {
public:
    void process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                 std::span<const double> settings,
                 NoteWriter& out) noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override { chords_ = {}; }

private:
    struct Note {
        enum class State : std::uint8_t { none, waits, sounds };
        State state = State::none;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        double wait = 0.0; // seconds from the first frame of the block
    };
    // What one key plays, the first to come first.
    struct Chord {
        std::array<Note, ChordSetting::most_notes + 1> notes{};
        double tune = 0.0;
        double ticks = 0.0;
        bool waits = false; // some of them do
    };

    [[nodiscard]] static Chord made(const LiveMidiEvent& event,
                                    std::span<const double> settings) noexcept EVENFLOW_REALTIME;
    // Starts those whose time is before `frame`, in the order of their frames.
    void start_until(std::uint32_t frame, const NoteTime& time, NoteWriter& out) noexcept
        EVENFLOW_REALTIME;

    std::array<Chord, MidiNote::max_pitch + 1U> chords_{};
};

} // namespace evenflow::engine

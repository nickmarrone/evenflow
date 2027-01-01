// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Note Length (LEN-1): gives each note a length of its own, or a share of the one it has; or
// starts notes as their keys are let go.
//
// How long a clip's note is, is known as it starts. A live one's is not: so a share of less than
// all of it changes only the notes of clips *(proposed)*.

#include "note_effect.hpp"

namespace evenflow::engine {

class NoteLengthEffect final : public NoteEffect {
public:
    void process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                 std::span<const double> settings,
                 NoteWriter& out) noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override { notes_ = {}; }

private:
    struct Note {
        bool held = false;   // its key is down
        bool sounds = false;
        bool ends = false;   // at `left`, else with its key
        bool in_ticks = true; // what `left` counts: else seconds
        std::uint8_t velocity = 0;
        double tune = 0.0;
        double ticks = 0.0; // the length it was given, if that is known
        double left = 0.0;  // from the first frame of the block
        double down = 0.0;  // in ticks from there: when its key went down
    };

    void play(std::uint8_t pitch, std::uint32_t frame, NoteWriter& out) noexcept
        EVENFLOW_REALTIME;
    void stop(std::uint8_t pitch, std::uint32_t frame, NoteWriter& out) noexcept
        EVENFLOW_REALTIME;
    // Ends those whose time is up on or before `frame`.
    void end_up_to(std::uint32_t frame, const NoteTime& time, NoteWriter& out) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] static double per_frame(const Note& note, const NoteTime& time) noexcept
        EVENFLOW_REALTIME
    {
        return note.in_ticks ? time.ticks_per_frame : time.seconds_per_frame;
    }

    std::array<Note, MidiNote::max_pitch + 1U> notes_{};
};

} // namespace evenflow::engine

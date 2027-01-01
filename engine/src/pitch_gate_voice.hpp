// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// One voice of the pitch and gate device (CV-10..CV-14, CV-16): one note at a
// time, turned into its pitch, gate and velocity, sample by sample: what its CV
// outputs send and what it puts out as a Modulation Source (CV-17). Which voice plays a note is PitchGateVoices' to say. Audio
// thread only, once made. It holds no memory of its own beyond fixed arrays, so
// taking over another's state allocates nothing.
//
// Notes reach it as the MIDI player sends them to an Instrument: on a frame of
// the device block, in order. They change the voice's held notes at once and
// are kept as segments: the state the voice is in from a frame on. render()
// then walks the frames of the block, takes each segment on its frame, and
// writes what the voice puts out.
//
// Last-note priority (CV-16): the notes held are kept in the order they were
// pressed, and the voice plays the last of them. Releasing it returns to the
// one before, with the gate held high (no gap); a note pressed while another
// is held is a retrigger. A note that begins on the frame another note ended
// on, with none else held, is a retrigger too: the notes were moving straight
// from one to the other. A retrigger drops the gate for the retrigger gap
// from its frame (CV-13), or not at all with a gap of 0.

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/note_voices.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class PitchGateVoice {
public:
    // The pitch, in volts, of `note` with the device's settings and `bend`
    // (-1 to +1 of the bend range): 1 V per octave from the reference note
    // (CV-11, CV-12).
    [[nodiscard]] static double pitch_volts(double note, const PitchGateDevice& settings,
                                            double bend) noexcept EVENFLOW_REALTIME;
    // How far a velocity is from the lowest to the highest (CV-14): 0 for 1, and 1
    // for 127.
    [[nodiscard]] static double velocity_level(std::uint8_t velocity) noexcept EVENFLOW_REALTIME;

    // A device block begins: what was not rendered of the last one is dropped.
    void begin_block() noexcept EVENFLOW_REALTIME;
    // A note starts or ends on `frame` of the device block; frames come in
    // order. `voice` is the note's among those of its track, if it has one.
    void note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 NoteVoices::Place voice = {}) noexcept EVENFLOW_REALTIME;
    void note_off(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    // Holds the last note pressed and no other: the others' ends do nothing,
    // and none of them comes back when it ends.
    void forget_others() noexcept EVENFLOW_REALTIME;
    // The pitch bend, -1 to +1 of the range, from the next frame rendered on.
    void set_bend(double bend) noexcept EVENFLOW_REALTIME;
    // The same from a frame of the device block on; these come in order too.
    void bend_from(double bend, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    // The expression of a note that it holds, from there on (MPE-7). Another that it plays in
    // the meantime has its own.
    void express(const NoteExpression& now, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    // The gate falls at once and nothing is held: the engine stopped (CV-7).
    // The pitch stays where it was.
    void silence() noexcept EVENFLOW_REALTIME;

    // Writes frames [first, first + count) of the device block (which
    // begin_block() began), with the retrigger gap in frames: the pitch in volts,
    // the gate as 1 while it is high and 0 while it is low, the velocity_level(), and the
    // note's Pressure and Slide, from 0 to 1. And whose note it plays, or played last: with a `began` of 0 for none.
    void render(std::uint32_t first, std::size_t count, const PitchGateDevice& settings,
                std::uint32_t retrigger_frames, double* pitch, double* gate,
                double* velocity, double* pressure, double* slide, NoteVoices::Place* played) noexcept EVENFLOW_REALTIME;

    // How many notes the voice holds, and whether `pitch` is one of them.
    [[nodiscard]] std::size_t held_count() const noexcept EVENFLOW_REALTIME
    {
        return held_count_;
    }
    [[nodiscard]] bool holds(std::uint8_t pitch) const noexcept EVENFLOW_REALTIME;

private:
    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    // A device block holds at most this many changes of state; past that the
    // last one takes the newest (its final state is right).
    static constexpr std::size_t segment_capacity = 512;
    static constexpr std::int32_t no_frame = -1;

    using Expression = std::array<double, note_expression_kinds>;
    static constexpr Expression at_rest{neutral(NoteExpressionKind::bend),
                                        neutral(NoteExpressionKind::pressure),
                                        neutral(NoteExpressionKind::slide)};

    struct Held {
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        NoteVoices::Place voice{};
        Expression expression = at_rest;
    };
    struct Segment {
        std::uint32_t frame = 0;
        std::uint8_t note = 0;
        std::uint8_t velocity = 0;
        bool gate = false;
        bool retrigger = false;
        NoteVoices::Place voice{};
    };

    void add_segment(std::uint32_t frame, bool retrigger) noexcept EVENFLOW_REALTIME;

    // The held notes, the first pressed first; at most one of each pitch.
    std::array<Held, pitches> held_{};
    std::size_t held_count_ = 0;
    // The note the voice plays and its velocity: the last held, or, when none
    // is, the last that was (the pitch and velocity hold).
    std::uint8_t note_ = 0;
    std::uint8_t velocity_ = 1;
    NoteVoices::Place voice_{};
    // The frame of this device block on which the held notes last became none,
    // or no_frame.
    std::int32_t emptied_at_ = no_frame;

    std::array<Segment, segment_capacity> segments_{};
    std::size_t segment_count_ = 0;
    std::size_t next_segment_ = 0;

    // What is being sent: the state of the segments taken so far, and the
    // frames left of the retrigger gap, in which the gate is low.
    std::uint8_t out_note_ = 0;
    std::uint8_t out_velocity_ = 1;
    NoteVoices::Place out_voice_{};
    bool out_has_note_ = false;
    bool out_gate_ = false;
    std::uint32_t gap_left_ = 0;
    double bend_ = 0.0;
    // Where it changes in this device block; past the last, that takes the newest.
    struct Bend {
        std::uint32_t frame = 0;
        double bend = 0.0;
    };
    static constexpr std::size_t bend_capacity = 256;
    std::array<Bend, bend_capacity> bends_{};
    std::size_t bend_count_ = 0;
    std::size_t next_bend_ = 0;
    // The same of the note's own, all of it each time.
    void express_from(const Expression& now, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    Expression expression_ = at_rest;
    struct Moved {
        std::uint32_t frame = 0;
        Expression expression{};
    };
    static constexpr std::size_t moved_capacity = 512;
    std::array<Moved, moved_capacity> moved_{};
    std::size_t moved_count_ = 0;
    std::size_t next_moved_ = 0;
};

} // namespace evenflow::engine

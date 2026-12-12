// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The notes of a MIDI Track on their way to the one place the track sends them
// (TRK-12): a MIDI output port, its Instrument, or its pitch and gate device.
//
// More than one source plays them at once: the track's clips, the notes the user
// plays from the note editor, and those that come in on the track's MIDI input.
// Each source only says when its notes start and end. What they share is here: their events reach the destination in the
// order of their frames, a pitch that two sources play sounds once, and a note
// that started where the track no longer sends is ended there (MID-11).

#include "live_midi.hpp"

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

class HostedPlugin;
class InstrumentNotes;
class PitchGateVoices;

// Where a MIDI Track sends its notes: an index into the device's MIDI output
// ports (Engine::set_midi_outputs()) and a channel from 0, as on the wire; or,
// with an Instrument, the plugin instance that plays them. With neither (no
// output, a port the device does not have, or an Instrument that did not load),
// the notes go nowhere.
struct MidiDestination {
    std::int32_t port = -1;
    std::uint8_t channel = 0;
    // Which instance, only ever compared.
    const HostedPlugin* instrument = nullptr;
    // The notes are for the track's pitch and gate device (CV-10).
    bool pitch_gate = false;
    friend bool operator==(const MidiDestination&, const MidiDestination&) noexcept = default;
};

// Where a MIDI Track's notes can be put in a block: the buffers of the device's
// MIDI output ports, and the notes of the track's Instrument, if it has one:
// a plugin's, or the voices of its pitch and gate device.
struct NoteOutputs {
    std::span<MidiBuffer* const> ports;
    InstrumentNotes* instrument = nullptr;
    PitchGateVoices* pitch_gate = nullptr;
};

enum class NoteSource : std::uint8_t { clips, preview, input };

// What sounds on a track. Trivially copyable, so it is carried from one graph
// to the next without allocating. Audio thread only.
class TrackNotes {
public:
    // The track sends to `to` from the first frame of this block on. Notes
    // sounding elsewhere end there, now, and their sources' ends for them
    // then do nothing.
    void begin_block(const MidiDestination& to, const NoteOutputs& out) noexcept EVENFLOW_REALTIME;

    // A note of `source` starts or ends on `frame`; frames come in order over
    // all sources. A pitch that sounds is ended before it starts again, and
    // ends when the last source that plays it ends it. The end of a note that
    // `source` does not play does nothing.
    void note_on(NoteSource source, std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    void note_off(NoteSource source, std::uint8_t pitch, std::uint32_t frame,
                  const NoteOutputs& out) noexcept EVENFLOW_REALTIME;

    // Ends the notes `source` plays, on the block's first frame.
    void end_all_of(NoteSource source, const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    // Ends every note, whoever plays it, on the block's first frame.
    void end_all(const NoteOutputs& out) noexcept EVENFLOW_REALTIME;

private:
    // Notes of an Instrument that `out` no longer holds are let go of: it plays
    // no more.
    void send_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 const NoteOutputs& out) const noexcept EVENFLOW_REALTIME;
    void send_off(std::uint8_t pitch, std::uint32_t frame, const NoteOutputs& out) const noexcept
        EVENFLOW_REALTIME;

    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    // For each pitch, the sources playing it, a bit each.
    std::array<std::uint8_t, pitches> played_by_{};
    // Where the sounding notes were sent.
    MidiDestination sent_to_{};
};

// Previewed notes (MID-28): notes the user plays from the editor, apart from
// the clips and whether or not the transport runs. Each lasts a fixed time.
// Trivially copyable. Audio thread only.
class NotePreviews {
public:
    // Asks for `pitch` to start on the first frame of the next block, and to
    // end `frames` frames after it; one asked for again while it sounds is
    // ended and started again. Not a pitch, or velocity 0: asks for nothing.
    void play(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frames) noexcept
        EVENFLOW_REALTIME;

    // In a block: starts what was asked for; then ends, in order, the notes
    // that end on or before `frame`; then, at the block's end, counts its
    // `frames` frames.
    void start(TrackNotes& notes, const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    void end_up_to(std::uint32_t frame, TrackNotes& notes, const NoteOutputs& out) noexcept
        EVENFLOW_REALTIME;
    void end_block(std::uint32_t frames) noexcept EVENFLOW_REALTIME;

private:
    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    static constexpr std::uint32_t not_sounding = 0xFFFF'FFFF;
    static constexpr std::array<std::uint32_t, pitches> make_not_sounding() noexcept
    {
        std::array<std::uint32_t, pitches> frames{};
        for (std::uint32_t& left : frames) {
            left = not_sounding;
        }
        return frames;
    }

    // By pitch: a velocity above 0 is a note waiting to start, with its length;
    // the frame of the block on which one that sounds ends.
    std::array<std::uint8_t, pitches> waiting_{};
    std::array<std::uint32_t, pitches> length_{};
    std::array<std::uint32_t, pitches> ends_at_ = make_not_sounding();
    // The earliest of them, so that a block with none costs nothing.
    std::uint32_t next_end_ = not_sounding;
    bool any_waiting_ = false;
};

// What a track hears of a block's live input (MID-40): the notes among `events`
// that `heard` lets through. Audio thread only.
class LiveNotes {
public:
    LiveNotes(std::span<const LiveMidiEvent> events, const HeardMidi& heard) noexcept
        EVENFLOW_REALTIME : events_(events),
                            heard_(heard)
    {
    }

    // Takes the next note start or end on or before `frame`; null if there is
    // none.
    [[nodiscard]] const LiveMidiEvent* next_up_to(std::uint32_t frame) noexcept EVENFLOW_REALTIME;

private:
    std::span<const LiveMidiEvent> events_; // those not looked at yet
    HeardMidi heard_;
};

// One block of a track's notes while it is rendered: the clips' notes as the
// player gives them, with the other sources' events put in between on their
// frames.
class BlockNotes {
public:
    BlockNotes(TrackNotes& notes, NotePreviews& previews, const LiveNotes& live,
               const MidiDestination& to, const NoteOutputs& out) noexcept EVENFLOW_REALTIME;

    // The clips' notes, in the order of their frames.
    void note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame) noexcept
        EVENFLOW_REALTIME;
    void note_off(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME;

    // After the last of them: the rest of the block of `frames` frames.
    void finish(std::uint32_t frames) noexcept EVENFLOW_REALTIME;

private:
    // The other sources' events up to `frame`, that one included.
    void others_up_to(std::uint32_t frame) noexcept EVENFLOW_REALTIME;

    TrackNotes& notes_;
    NotePreviews& previews_;
    LiveNotes live_;
    const NoteOutputs& out_;
};

} // namespace evenflow::engine

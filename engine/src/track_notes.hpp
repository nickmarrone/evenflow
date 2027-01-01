// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The notes of a MIDI Track on their way to the one place the track sends them
// (TRK-12): a MIDI output port, or what plays notes in a track's chain: its Instrument, or
// all there are in its Instrument Stack (STK-1), pitch and gate devices among them.
//
// More than one source plays them at once: the track's clips, the notes the user
// plays from the note editor, those that come in on the track's MIDI input, and those
// that CV makes for it (TOOL-52).
// Each source only says when its notes start and end. What they share is here: their events reach the destination in the
// order of their frames, a pitch that two sources play sounds once, and a note
// that started where the track no longer sends is ended there (MID-11).

#include "bend_channels.hpp"
#include "live_midi.hpp"
#include "waiting_notes.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/mpe_output.hpp>
#include <evenflow/engine/note_voices.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/tuning.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

class InstrumentNotes;
class PitchGateVoices;
class TakenNotes;

// Where a MIDI Track sends its notes: an index into the device's MIDI output
// ports (DeviceConnections::midi_outputs) and a channel from 0, as on the wire; or the
// Instruments of a track. With neither (no output, or a port the device does not
// have), or Instruments that did not load, the notes go nowhere.
struct MidiDestination {
    std::int32_t port = -1;
    std::uint8_t channel = 0;
    // The track whose Instruments play them: the track itself, with its pitch and gate
    // devices (CV-10), or another (TRK-26). An edit of what is in that chain leaves the
    // notes that sound where they are.
    std::optional<TrackId> instruments{};
    // The track whose notes these are: what a port's events carry (MidiEvent::source), and
    // what an Instrument tells the notes of several tracks apart by.
    TrackId source{};
    friend bool operator==(const MidiDestination&, const MidiDestination&) noexcept = default;
};

// What a MIDI Track sends in a block, for the tracks that take their notes from it
// (TRK-26): starts and ends as if they came in on the first port and channel, in the
// order of their frames. Full, it leaves out new notes whole. Audio thread only, once
// made.
class NoteTape {
public:
    // Off the audio thread: without it, there is room for nothing.
    void prepare()
    {
        events_.resize(capacity);
        voices_.resize(capacity);
    }

    void begin_block() noexcept EVENFLOW_REALTIME { size_ = 0; }
    // `voice` is the note's among those of the track, if it has one.
    void note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 NoteVoices::Place voice = {}, double ticks = 0.0) noexcept EVENFLOW_REALTIME;
    // Whether a note that starts finds room.
    [[nodiscard]] bool has_room() const noexcept EVENFLOW_REALTIME;
    void note_off(std::uint8_t pitch, std::uint32_t frame,
                  std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;
    void control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] std::span<const LiveMidiEvent> events() const noexcept EVENFLOW_REALTIME
    {
        return std::span<const LiveMidiEvent>(events_.data(), size_);
    }
    // The voice of the note that events()[n] starts.
    [[nodiscard]] NoteVoices::Place voice(std::size_t n) const noexcept EVENFLOW_REALTIME
    {
        return voices_[n];
    }

private:
    static constexpr std::size_t capacity = 2048;

    // Puts it after those of its frame. There is room.
    void add(const LiveMidiEvent& event, NoteVoices::Place voice) noexcept EVENFLOW_REALTIME;

    std::vector<LiveMidiEvent> events_;
    std::vector<NoteVoices::Place> voices_;
    std::size_t size_ = 0;
};

// The notes of a plugin Instrument, the track whose chain it is in, and the zones of the
// Layers it is in, the outermost first (STK-20).
struct TrackInstrument {
    TrackId track{};
    InstrumentNotes* notes = nullptr;
    // Or, in place of an Instrument, the MIDI effects of a Layer, which play what is behind
    // them (MFX-1).
    TakenNotes* taken = nullptr;
    // It stands behind some: from here it is only told of ends, those of notes that started
    // before they were there.
    bool behind_effects = false;
    std::vector<NoteZones> through{};
    std::vector<LayerId> layers{}; // those Layers, in the same order

    // Whether it is given notes from here.
    [[nodiscard]] bool plays() const noexcept EVENFLOW_REALTIME { return !behind_effects; }
    [[nodiscard]] bool note_on(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                               std::uint8_t velocity, std::uint32_t frame,
                               std::optional<NoteVoices::Place> voice, double tune,
                               double ticks) const noexcept EVENFLOW_REALTIME;
    void note_off(TrackId from, std::uint8_t channel, std::uint8_t pitch, std::uint32_t frame,
                  std::uint8_t release = MidiNote::usual_release) const noexcept
        EVENFLOW_REALTIME;
    void control(const MidiMessage& message, std::uint32_t frame) const noexcept EVENFLOW_REALTIME;
};

// The voices of a pitch and gate device, and the zones of the Layers it is in. With
// `waiting` the notes go on that tape instead, until the voices are rendered: by then it is
// known which of them the Layer Selectors let in (STK-22).
struct TrackVoices {
    PitchGateVoices* voices = nullptr;
    std::vector<NoteZones> through{};
    NoteTape* waiting = nullptr;
    std::vector<LayerId> layers{}; // those Layers, in the same order
    // As a TrackInstrument's: then it is told of nothing from here.
    bool behind_effects = false;

    void begin_block() const noexcept EVENFLOW_REALTIME;
    void note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 NoteVoices::Place voice) const noexcept EVENFLOW_REALTIME;
    void note_off(std::uint8_t pitch, std::uint32_t frame) const noexcept EVENFLOW_REALTIME;
    void control(const MidiMessage& message, std::uint32_t frame) const noexcept EVENFLOW_REALTIME;
};

// Where a MIDI Track's notes can be put in a block: the buffers of the device's
// MIDI output ports, the notes of every plugin Instrument there is, the voices of the
// track's own pitch and gate devices, and the tape of those that take its notes, if any
// do.
struct NoteOutputs {
    std::span<MidiBuffer* const> ports;
    std::span<const TrackInstrument> instruments;
    std::span<const TrackVoices> pitch_gates;
    NoteTape* tape = nullptr;
    // The track's voices, for the per-voice Sources (VOX-1), if any hears them.
    NoteVoices* voices = nullptr;
    // For the ports: what leaves keys out (SCL-2), and with a range, in semitones, has notes
    // go by pitch bend (SCL-6).
    const Tuning* tuning = nullptr;
    std::optional<double> bend_range{};
    // Or has them go as MPE, in tune too.
    std::optional<MpeOutput> mpe{};
    // The part of `instruments` that has all of this track's, for those that send to it.
    std::optional<TrackId> sends_to{};
    std::span<const TrackInstrument> its_part{};

    // Looks for that part, as every note and every value of its expression goes there.
    void keep_near(std::optional<TrackId> track) noexcept EVENFLOW_REALTIME
    {
        sends_to = track;
        const auto is_its = [&](const TrackInstrument& each) noexcept EVENFLOW_REALTIME {
            return each.track == track;
        };
        const auto first = std::ranges::find_if(instruments, is_its);
        auto end = instruments.end();
        while (end != first && !is_its(*(end - 1))) {
            --end;
        }
        its_part = {first, end};
    }
    // Those of this track, and maybe others.
    [[nodiscard]] std::span<const TrackInstrument>
    instruments_near(TrackId track) const noexcept EVENFLOW_REALTIME
    {
        return sends_to == track ? its_part : instruments;
    }

    // Each note goes on a channel of its own then, with this range.
    [[nodiscard]] std::optional<double> own_channels() const noexcept EVENFLOW_REALTIME
    {
        return mpe ? std::optional(static_cast<double>(mpe->range))
               : tuning != nullptr ? bend_range
                                   : std::nullopt;
    }
};

enum class NoteSource : std::uint8_t { clips, preview, input, made };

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
    // `tune` is how far above the pitch it is, in semitones, for what can play that.
    void note_on(NoteSource source, std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 const NoteOutputs& out, double tune = 0.0,
                 double ticks = 0.0) noexcept EVENFLOW_REALTIME;
    void note_off(NoteSource source, std::uint8_t pitch, std::uint32_t frame,
                  const NoteOutputs& out,
                  std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;

    // What a controller sends goes where the notes go (MID-41), in one order with them.
    // Of two sources that move one, the last counts (CV-34).
    void control(NoteSource source, const MidiMessage& message, std::uint32_t frame,
                 const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    // Puts back on the block's first frame what `source` left hanging where they went: the
    // pitch bend, the pressure and the pedal.
    void rest_controllers_of(NoteSource source, const NoteOutputs& out) noexcept
        EVENFLOW_REALTIME;

    // Ends the notes `source` plays, on the block's first frame.
    void end_all_of(NoteSource source, const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    // Ends every note, whoever plays it, on the block's first frame, and rests the controllers.
    void end_all(const NoteOutputs& out) noexcept EVENFLOW_REALTIME;

private:
    // Notes of an Instrument that `out` no longer holds are let go of: it plays
    // no more. False if it has no room for the note.
    [[nodiscard]] bool send_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                               std::optional<NoteVoices::Place> voice, double tune, double ticks,
                               const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    void send_off(std::uint8_t pitch, std::uint32_t frame, const NoteOutputs& out,
                  std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;
    // To the port the notes go to, if there is one.
    [[nodiscard]] MidiBuffer* port_of(const NoteOutputs& out) const noexcept EVENFLOW_REALTIME;
    // Tells the port which zone it is, if it is another than it was told of (MPE-9).
    void tell_zone(const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    void start_at_port(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame, double tune,
                       const NoteOutputs& out) noexcept EVENFLOW_REALTIME;
    void end_at_port(std::uint8_t pitch, std::uint32_t frame, const NoteOutputs& out,
                     std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;

    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    // For each pitch, the sources playing it, a bit each.
    std::array<std::uint8_t, pitches> played_by_{};
    // Where the sounding notes were sent.
    MidiDestination sent_to_{};
    // Which source has moved these from where they rest, if one has, as a bit.
    std::uint8_t bent_by_ = 0;
    std::uint8_t pressed_by_ = 0;
    std::uint8_t pedal_by_ = 0;
    // Of a port, by pitch.
    std::bitset<pitches> at_port_;
    BendChannels bends_;
    std::optional<MpeOutput> told_zone_{};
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

// What a track hears of a block's live input (MID-40, MID-41): the notes among `events`,
// and what controllers send, that `heard` lets through. Audio thread only.
class LiveNotes {
public:
    LiveNotes(std::span<const LiveMidiEvent> events, const HeardMidi& heard) noexcept
        EVENFLOW_REALTIME : events_(events),
                            heard_(heard)
    {
    }

    // Takes the next of them on or before `frame`; null if there is none.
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
    // `made` are those that CV makes.
    BlockNotes(TrackNotes& notes, NotePreviews& previews, const LiveNotes& live,
               std::span<const LiveMidiEvent> made, const MidiDestination& to, const NoteOutputs& out, bool clips_rest,
               WaitingNotes& waiting) noexcept EVENFLOW_REALTIME;

    // The clips' notes, in the order of their frames, which leave as late as `waiting` says.
    // While the clips rest they are dropped.
    // `ticks`: how long it is.
    void note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 double ticks) noexcept EVENFLOW_REALTIME;
    void note_off(std::uint8_t pitch, std::uint32_t frame,
                  std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;
    void control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool clips_rest() const noexcept EVENFLOW_REALTIME { return clips_rest_; }

    // After the last of them: the rest of the block of `frames` frames.
    void finish(std::uint32_t frames) noexcept EVENFLOW_REALTIME;

private:
    // What of the clips leaves now, on `frame`.
    void leave(const MidiMessage& message, std::uint32_t frame, double ticks) noexcept
        EVENFLOW_REALTIME;
    // Whether it waits instead.
    [[nodiscard]] bool waits(const MidiMessage& message, std::uint32_t frame,
                             double ticks = 0.0) noexcept EVENFLOW_REALTIME;
    // The other sources' events up to `frame`, that one included.
    void others_up_to(std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void made_up_to(std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void play(NoteSource source, const LiveMidiEvent& event) noexcept EVENFLOW_REALTIME;

    TrackNotes& notes_;
    NotePreviews& previews_;
    LiveNotes live_;
    std::span<const LiveMidiEvent> made_; // those not played yet
    const NoteOutputs& out_;
    bool clips_rest_;
    WaitingNotes& waiting_;
};

} // namespace evenflow::engine

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The notes on their way from the MIDI Tracks that play an Instrument to its plugin in
// the Sandbox (PLG-24): its own track's, and those of other tracks, each on a channel
// (TRK-26). The tracks write a device block's notes, one track after the other; the
// graph then sends them with each part of the block the Sandbox takes, on their frames,
// each note's on and off under one id.
//
// With an Instrument Stack a track's notes go to the Instrument of each of its Layers
// (STK-1), each of which has its own of these. A note ends only where it started: each
// knows which track's notes it holds, so an end that comes to one that was not given the
// start does nothing.
//
// Whether a Layer Selector lets a note into the Layer (STK-22) is known only as it is
// sent, when the selector's value on its frame is: one that it keeps out was never started,
// so its end does nothing either (STK-23).
//
// What tracks share of a channel sounds once: a pitch that one of them starts while it
// sounds is ended first, and it ends with the last that plays it.
//
// A note the plugin was told to start it is also told to end, whatever happens
// on the way:
//
// - The queue keeps room for the end of every note it holds the start of, so
//   when it is full it leaves out new notes whole. Full, it and the ends owed
//   from before still fit in what a Sandbox takes in a block.
// - A part of a block the Sandbox does not take (it is late, PLG-12) loses the
//   notes that start in it, whole. The ends it would have carried of notes the
//   plugin is playing are owed, and go first in the next part it takes. So does the last of
//   what each controller sent meanwhile (MID-41), or a bend or a pedal would hang.

#include "bend_channels.hpp"
#include "hardware_notes.hpp"
#include "note_zones.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/note_voices.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sandbox.hpp>
#include <evenflow/engine/tuning.hpp>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

// Audio thread only, once made. Holds no memory of its own elsewhere, so
// taking over another's state allocates nothing.
class InstrumentNotes {
    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    static constexpr std::int32_t no_note = -1;

public:
    explicit InstrumentNotes(const HostedPlugin& plugin) noexcept
        : way_(plugin.expression_way()), plugin_(&plugin)
    {
    }
    // Those of a Hardware Instrument (HWD-1), which go to a MIDI port.
    explicit InstrumentNotes(DeviceId hardware) noexcept : hardware_(hardware) {}

    // Whether these are the notes of that plugin instance. Only compared,
    // never dereferenced.
    [[nodiscard]] bool play(const HostedPlugin* plugin) const noexcept { return plugin == plugin_; }

    [[nodiscard]] bool play(DeviceId hardware) const noexcept { return hardware_ == hardware; }

    // Notes that start from now on are in this tuning (SCL-5, SCL-7), which outlives this; none
    // is equal temperament. One that it has no pitch for is left out (SCL-2).
    // With `bend_range` they go out on channels of their own with a bend of up to so many
    // semitones (SCL-6).
    void set_tuning(const Tuning* tuning, std::optional<double> bend_range = {}) noexcept
    {
        tuning_ = tuning;
        bend_range_ = tuning != nullptr ? bend_range : std::nullopt;
    }
    // Goes on from those of the graph before, in the tuning of this one.
    void take_over_from(const InstrumentNotes& before) noexcept EVENFLOW_REALTIME;

    // A device block begins. What was not sent of the last one counts as not
    // taken.
    void begin_block() noexcept EVENFLOW_REALTIME;
    // A note of the track `from` starts or ends on `frame` of the device block, on a
    // channel from 0. Each track's frames come in order, and its pitches end before they
    // start again. False if there is no room for the note: it is left out. The end of one
    // that was left out, or never came, does nothing.
    [[nodiscard]] bool note_on(TrackId from, std::uint8_t channel, std::uint8_t pitch,
                               std::uint8_t velocity, std::uint32_t frame,
                               std::optional<NoteVoices::Place> voice = std::nullopt,
                               double tune = 0.0) noexcept EVENFLOW_REALTIME;
    void note_off(TrackId from, std::uint8_t channel, std::uint8_t pitch, std::uint32_t frame,
                  std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;
    // What a controller sends, with the channel it is to come on. Left out if there is no room.
    void control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME;

    // Sends the notes of the `frames` frames of the device block from `first`
    // on to the plugin in `slot`, which add_to_block() has put in the Sandbox's
    // block. Only those that `choices` let in, by where `values` have the selectors in
    // these frames.
    void send(Sandbox& sandbox, SandboxSlot slot, std::uint32_t first, std::uint32_t frames,
              std::span<const LayerChoice> choices,
              const DestinationValues& values) noexcept EVENFLOW_REALTIME;
    // The same to a MIDI port.
    void send(PortNotes& port, std::uint32_t first, std::uint32_t frames,
              std::span<const LayerChoice> choices,
              const DestinationValues& values) noexcept EVENFLOW_REALTIME;
    // The Sandbox does not take that part of the block.
    void skip(std::uint32_t first, std::uint32_t frames) noexcept EVENFLOW_REALTIME;

    // A note of the plugin that has a voice, until the voice is another note's or in use no
    // more: what has a value for each note goes to it (VOX-3).
    struct Sounding {
        bool in_use = false;
        // The plugin said it has ended.
        bool ended = false;
        // It started in the frames last sent, at `offset` in them.
        bool started = false;
        std::uint32_t offset = 0;
        TrackId from{};
        std::uint8_t voice = 0;
        std::uint64_t began = 0;
        std::int32_t id = no_note;
        std::uint16_t key = 0;

        [[nodiscard]] std::uint8_t channel() const noexcept EVENFLOW_REALTIME
        {
            return static_cast<std::uint8_t>(key / pitches);
        }
        [[nodiscard]] std::uint8_t pitch() const noexcept EVENFLOW_REALTIME
        {
            return static_cast<std::uint8_t>(key % pitches);
        }
    };
    static constexpr std::size_t max_sounding = 128;
    // Each stays at its place.
    [[nodiscard]] const std::array<Sounding, max_sounding>& sounding() const noexcept
        EVENFLOW_REALTIME
    {
        return sounding_;
    }
    // The plugin says these have ended.
    void end(std::span<const EndedNote> notes) noexcept EVENFLOW_REALTIME;
    // Before a block's notes: lets go of those whose voice of the track is not theirs any
    // more. Puts in `known` the voices of which the plugin tells when they end, which it is
    // taken to once it has told so of any note (VOX-7), and in `plays` those of them that it
    // still plays.
    void follow(TrackId from, const NoteVoices& voices, std::bitset<NoteVoices::count>& known,
                std::bitset<NoteVoices::count>& plays) noexcept EVENFLOW_REALTIME;

    // The Layer it is in rests (STK-25): no note gets in until wake(), at `first` of the
    // device block.
    void rest() noexcept EVENFLOW_REALTIME { resting_ = true; }
    void wake(std::uint32_t first) noexcept EVENFLOW_REALTIME;
    // Whether the plugin plays none of them, and is owed no end.
    [[nodiscard]] bool silent() const noexcept EVENFLOW_REALTIME;

private:
    static constexpr std::size_t channels = 16;
    // How many notes the tracks can hold at once, all channels together.
    static constexpr std::size_t max_held = 256;
    // And how many controllers can be owed: past that the newest are lost.
    static constexpr std::size_t max_owed_controls = 128;
    static constexpr std::size_t capacity =
        Sandbox::event_capacity - max_held - max_owed_controls;
    static_assert(Sandbox::event_capacity >= 2 * max_held + max_owed_controls);

    // A pitch on a channel.
    using Key = std::uint16_t;
    static constexpr std::size_t keys = channels * pitches;

    // A note that a track has queued to start, and not yet to end.
    struct Held {
        TrackId from{};
        Key key = 0;
        friend bool operator==(const Held&, const Held&) noexcept = default;
    };

    struct Event {
        std::uint32_t frame = 0;
        std::uint16_t order = 0; // in which the tracks wrote them
        Key key = 0;
        std::uint8_t velocity = 0; // 0: it ends
        std::uint8_t release = MidiNote::usual_release; // and with that
        TrackId from{};
        std::optional<NoteVoices::Place> voice{}; // of one that starts
        double tune = 0.0; // of that, in semitones above its pitch (TOOL-53)
        MidiMessage control{}; // with a status, this and no note
    };

    static constexpr std::array<std::int32_t, keys> make_no_notes() noexcept
    {
        std::array<std::int32_t, keys> notes{};
        for (std::int32_t& id : notes) {
            id = no_note;
        }
        return notes;
    }

    // Hands each of the events that send() sends to `add`, as the plugin would get it.
    template <typename Add>
    void send_through(const Add& add, std::uint32_t first, std::uint32_t frames,
                      std::span<const LayerChoice> choices,
                      const DestinationValues& values) noexcept EVENFLOW_REALTIME;
    void push(std::uint32_t frame, const Held& note, std::uint8_t velocity,
              std::optional<NoteVoices::Place> voice = std::nullopt) noexcept EVENFLOW_REALTIME;
    void add_sounding(const Event& event, std::uint32_t offset) noexcept EVENFLOW_REALTIME;
    // The note that the event starts is kept out; and whether the one it ends was, which is
    // then forgotten.
    void keep_out(const Event& event) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool take_kept_out(const Event& event) noexcept EVENFLOW_REALTIME;
    // The next queued event, if it falls before frame `end`.
    [[nodiscard]] const Event* take(std::uint64_t end) noexcept EVENFLOW_REALTIME;
    // The same as skip(), for events before frame `end`.
    void skip_to(std::uint64_t end) noexcept EVENFLOW_REALTIME;
    // The plugin must still be told this, unless something newer of that controller comes.
    void owe_control(const MidiMessage& message) noexcept EVENFLOW_REALTIME;
    // The plugin must still be told to end the note it plays there, if any.
    void owe_end(Key key) noexcept EVENFLOW_REALTIME;

    const Tuning* tuning_ = nullptr;
    std::optional<double> bend_range_{};
    // How what single notes have goes to it (MPE-5).
    static constexpr double mpe_range = 48.0; // in semitones, of a note on a channel of its own
    static constexpr double usual_range = 2.0; // of a pitch bend, where nobody says
    ExpressionWay way_ = ExpressionWay::most_recent;
    // The bend that notes on channels of their own have, if they go so.
    [[nodiscard]] std::optional<double> channel_range() const noexcept EVENFLOW_REALTIME
    {
        return bend_range_                           ? bend_range_
               : way_ == ExpressionWay::channels ? std::optional(mpe_range)
                                                     : std::nullopt;
    }
    BendChannels bends_; // by the key of `playing_`
    // Of each that plays, how far above its key it started.
    std::array<float, keys> tuned_{};
    // Where there is only one for all notes: whose it is, and what it was told of it.
    Key recent_ = 0;
    double all_bent_ = 0.0;   // by the controller that is for all, of its range
    double recent_bent_ = 0.0; // and by that note, in semitones
    bool recent_moved_ = false; // its Pressure or Slide
    std::size_t bends_due_ = 0; // that this block's events bring with them, at most
    const HostedPlugin* plugin_ = nullptr;
    std::optional<DeviceId> hardware_{};
    // This device block's notes, and how far they have been sent. Always
    // size_ + held_ <= capacity.
    std::array<Event, capacity> events_{};
    std::size_t size_ = 0;
    std::size_t next_ = 0;
    bool in_order_ = true; // of their frames
    std::array<Held, max_held> held_notes_{}; // the first held_ of them
    std::size_t held_ = 0;
    // As far as the events were taken: the notes kept out that have yet to end, and how
    // many tracks play each key.
    std::array<Held, max_held> kept_out_{}; // the first kept_out_count_ of them
    std::size_t kept_out_count_ = 0;
    bool resting_ = false;
    std::array<std::uint16_t, keys> players_{};
    // The notes the plugin plays, and which of them it must still be told to end.
    std::array<std::int32_t, keys> playing_ = make_no_notes();
    std::array<bool, keys> owed_{};
    std::size_t owed_count_ = 0;
    std::array<MidiMessage, max_owed_controls> owed_controls_{};
    std::size_t owed_control_count_ = 0;
    std::int32_t next_id_ = 0;
    std::array<Sounding, max_sounding> sounding_{};
    std::size_t sounds_ = 0; // those of them in use
    // The track that they are all from, or none if they are from several.
    std::optional<TrackId> sounds_from_{};
    bool tells_ends_ = false;
};

} // namespace evenflow::engine

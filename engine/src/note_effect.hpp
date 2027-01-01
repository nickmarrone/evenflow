// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A MIDI effect (MFX-1): a Device that changes notes on their way to the Instrument. It takes
// a block's notes in the order of their frames and writes what it makes of them, which the next
// one takes, or what plays them (note_effects.hpp).
//
// What goes in is in order: a pitch starts only while it does not sound, and ends only while it
// does. So is what comes out, which the NoteWriter sees to.

#include "key_expression.hpp"
#include "live_midi.hpp"
#include "pitch_set.hpp"
#include "track_notes.hpp"

#include <evenflow/engine/effect_type.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace evenflow::engine {

// The time that passes in a block. While the transport stands still the ticks go on at its
// tempo (MFX-3).
struct NoteTime {
    std::uint32_t frames = 0;
    double seconds_per_frame = 1.0 / 48000.0;
    double ticks_per_frame = 3.36;
    Tick ticks_per_bar = 4 * ticks_per_quarter_note;
    bool playing = false;
    // The transport stopped, or went on from another place.
    bool halts = false;
    // Where the block begins, in ticks, and the first of the bars, while it plays.
    double tick = 0.0;
    Tick first_bar = 0;
};

// What an effect makes of a block's notes. A pitch that several of its notes have sounds once,
// and ends with the last of them (CHD-1). Its calls come in the order of their frames.
class NoteWriter {
public:
    // Off the audio thread.
    void prepare() { tape_.prepare(); }

    void begin_block() noexcept EVENFLOW_REALTIME
    {
        tape_.begin_block();
        started_at_.fill(not_now);
    }
    // A key goes down, whose expression begins anew. Before any note that is made from it.
    void press(std::uint8_t key) noexcept EVENFLOW_REALTIME { keys_[key] = {}; }
    // One more note there, made from `key`, whose expression it has (MFX-5). False if there is
    // no room: it is left out, and is not to be ended.
    [[nodiscard]] bool start(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                             std::uint8_t key, double tune = 0.0,
                             double ticks = 0.0) noexcept EVENFLOW_REALTIME;
    // One less.
    void end(std::uint8_t pitch, std::uint32_t frame,
             std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;
    // What a controller sends, or the expression of a key that goes in.
    void control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool sounds(std::uint8_t pitch) const noexcept EVENFLOW_REALTIME
    {
        return holds_[pitch] != 0;
    }
    [[nodiscard]] std::span<const LiveMidiEvent> events() const noexcept EVENFLOW_REALTIME
    {
        return tape_.events();
    }
    // Forgets all that sounds.
    void forget() noexcept EVENFLOW_REALTIME
    {
        holds_ = {};
        sounding_ = {};
    }
    void take_over_from(const NoteWriter& old) noexcept EVENFLOW_REALTIME
    {
        holds_ = old.holds_;
        sounding_ = old.sounding_;
        made_from_ = old.made_from_;
        keys_ = old.keys_;
    }

private:
    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    static constexpr std::uint32_t not_now = 0xFFFF'FFFF;

    NoteTape tape_;
    std::array<std::uint16_t, pitches> holds_{};
    PitchSet sounding_; // that holds_ has any of
    std::array<std::uint8_t, pitches> made_from_{}; // of each that sounds
    std::array<KeyExpression, pitches> keys_{};     // of those that go in
    std::array<std::uint32_t, pitches> started_at_{};
};

class NoteEffect {
public:
    NoteEffect() = default;
    NoteEffect(const NoteEffect&) = delete;
    NoteEffect& operator=(const NoteEffect&) = delete;
    virtual ~NoteEffect() = default;

    // `settings`: a value for each of its table, the same for the whole block. `in`: also what
    // controllers send, which it passes on.
    virtual void process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                         std::span<const double> settings,
                         NoteWriter& out) noexcept EVENFLOW_REALTIME = 0;
    // Of a pattern, the step that it is on, while it plays.
    [[nodiscard]] virtual std::optional<std::size_t> step() const noexcept EVENFLOW_REALTIME
    {
        return std::nullopt;
    }
    // Forgets all notes. What it had started is ended for it.
    virtual void reset() noexcept EVENFLOW_REALTIME = 0;
};

// Of a kind that changes notes (EffectType::notes); null for any other.
[[nodiscard]] std::unique_ptr<NoteEffect> make_note_effect(EffectKind kind);

[[nodiscard]] inline bool starts_note(const LiveMidiEvent& event) noexcept EVENFLOW_REALTIME
{
    return event.message.is_note_on() && event.message.data2 != 0;
}

// Of one that ends a note.
[[nodiscard]] inline std::uint8_t release_of(const LiveMidiEvent& event) noexcept
    EVENFLOW_REALTIME
{
    return event.message.is_note_off() ? event.message.data2 : MidiNote::usual_release;
}

} // namespace evenflow::engine

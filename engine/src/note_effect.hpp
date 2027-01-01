// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A MIDI effect (MFX-1): a Device that changes notes on their way to the Instrument. It takes
// a block's notes in the order of their frames and writes what it makes of them, which the next
// one takes, or what plays them (note_effects.hpp).
//
// What goes in is in order: a pitch starts only while it does not sound, and ends only while it
// does. So is what comes out, which the NoteWriter sees to.

#include "live_midi.hpp"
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
    // One more note there. False if there is no room: it is left out, and is not to be ended.
    [[nodiscard]] bool start(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                             double tune = 0.0, double ticks = 0.0) noexcept EVENFLOW_REALTIME;
    // One less.
    void end(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME
    {
        tape_.control(message, frame);
    }
    [[nodiscard]] bool sounds(std::uint8_t pitch) const noexcept EVENFLOW_REALTIME
    {
        return holds_[pitch] != 0;
    }
    [[nodiscard]] std::span<const LiveMidiEvent> events() const noexcept EVENFLOW_REALTIME
    {
        return tape_.events();
    }
    // Forgets all that sounds.
    void forget() noexcept EVENFLOW_REALTIME { holds_ = {}; }
    void take_over_from(const NoteWriter& old) noexcept EVENFLOW_REALTIME { holds_ = old.holds_; }

private:
    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    static constexpr std::uint32_t not_now = 0xFFFF'FFFF;

    NoteTape tape_;
    std::array<std::uint16_t, pitches> holds_{};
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

} // namespace evenflow::engine

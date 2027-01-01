// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The voices of the pitch and gate device (CV-10) and which of them plays each
// note (CV-15, CV-16). The MIDI player sends a track's notes here, and
// run_modulation() renders each voice (PitchGateVoice).
//
// With one voice, every note goes to it: it is monophonic, with last-note
// priority. With more, a voice plays one note at a time. A new note goes to a
// free voice, chosen by the device's allocation; with none free it takes the
// voice held longest, whose note is then forgotten: it does not come back, and
// its end does nothing. A pitch is held by one voice at a time, so a note whose
// pitch is already sounding goes to the voice that holds it and retriggers it.
//
// Made on the UI thread with the voices it will have; everything after that is
// the audio thread's and allocates nothing.

#include "pitch_gate_voice.hpp"

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/tuning.hpp>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

class PitchGateVoices {
public:
    // `count` voices, 1 to PitchGateDevice::max_voices.
    PitchGateVoices(std::size_t count, VoiceAllocation allocation);

    // Goes on from `before`, the same track's voices until an edit (RT-2): each
    // voice keeps its notes, its gate and its place in the turn. The voices an
    // edit took away are dropped with their notes; those it added are free.
    void take_over_from(const PitchGateVoices& before) noexcept EVENFLOW_REALTIME;

    // Notes that start from now on are in this tuning (SCL-4, SCL-7), which outlives this; none
    // is equal temperament. One that it has no pitch for is left out (SCL-2).
    void set_tuning(const Tuning* tuning) noexcept { tuning_ = tuning; }

    // As PitchGateVoice's, for the track's notes as a whole.
    void begin_block() noexcept EVENFLOW_REALTIME;
    void note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                 NoteVoices::Place voice = {}) noexcept EVENFLOW_REALTIME;
    void note_off(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void set_bend(double bend) noexcept EVENFLOW_REALTIME;
    // Pitch bend (CV-34), and the sustain pedal: while it is down the end of a note waits for
    // it to come up (MID-42). Any other controller does nothing.
    void control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void silence() noexcept EVENFLOW_REALTIME;

    // The voices, in voice order, to render.
    [[nodiscard]] std::span<PitchGateVoice> voices() noexcept EVENFLOW_REALTIME
    {
        return voices_;
    }

private:
    void bend_from(double bend, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void set_pedal(bool down, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::size_t voice_for(std::uint8_t pitch) const noexcept EVENFLOW_REALTIME;
    // The next free voice from `from` on, round to it again; voices_.size() if
    // none is free.
    [[nodiscard]] std::size_t free_from(std::size_t from) const noexcept EVENFLOW_REALTIME;

    const Tuning* tuning_ = nullptr;
    VoiceAllocation allocation_;
    std::vector<PitchGateVoice> voices_;
    // For each voice, when its last note began: the count of notes by then.
    std::vector<std::uint64_t> began_;
    std::uint64_t notes_ = 0;
    // The voice whose turn is next.
    std::size_t turn_ = 0;
    // For each pitch, the voice that last played it.
    static constexpr std::uint8_t no_voice = 0xFF;
    std::array<std::uint8_t, MidiNote::max_pitch + 1U> last_played_by_;
    double bend_ = 0.0;
    bool pedal_down_ = false;
    // The pitches whose keys are up, and which only the pedal holds.
    std::bitset<MidiNote::max_pitch + 1U> by_pedal_;
};

} // namespace evenflow::engine

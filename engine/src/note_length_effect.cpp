// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_length_effect.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {

using S = NoteLengthSetting;

void NoteLengthEffect::play(std::uint8_t pitch, std::uint32_t frame, NoteWriter& out) noexcept
    EVENFLOW_REALTIME
{
    Note& note = notes_[pitch];
    stop(pitch, frame, out);
    note.sounds = out.start(pitch, note.velocity, frame, pitch, note.tune,
                            note.ends && note.in_ticks ? note.left : 0.0);
}

void NoteLengthEffect::stop(std::uint8_t pitch, std::uint32_t frame, NoteWriter& out) noexcept
    EVENFLOW_REALTIME
{
    if (notes_[pitch].sounds) {
        notes_[pitch].sounds = false;
        out.end(pitch, frame);
    }
}

void NoteLengthEffect::end_up_to(std::uint32_t frame, const NoteTime& time,
                                 NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    for (std::size_t pitch = 0; pitch < notes_.size(); ++pitch) {
        const Note& note = notes_[pitch];
        if (!note.sounds || !note.ends) {
            continue;
        }
        // The first frame at or after its end; a hair before one is that one.
        const double at = std::max(0.0, std::ceil(note.left / per_frame(note, time) - 1.0e-6));
        if (at <= static_cast<double>(frame)) {
            stop(static_cast<std::uint8_t>(pitch), static_cast<std::uint32_t>(at), out);
        }
    }
}

void NoteLengthEffect::process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                               std::span<const double> settings,
                               NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    const auto unit = static_cast<std::size_t>(settings[S::unit]);
    const bool at_release = settings[S::at_release] >= 0.5;
    const double share = settings[S::share] / 100.0;
    // From `frame` on, for one that is or was `own` ticks long.
    const auto end_after = [&](Note& note, std::uint32_t frame, double own) noexcept
                               EVENFLOW_REALTIME {
        note.ends = true;
        note.in_ticks = unit != S::by_time;
        const double length =
            unit == S::by_time ? settings[S::milliseconds] / 1000.0
            : unit == S::by_note
                ? static_cast<double>(
                      lfo_cycle_words[static_cast<std::size_t>(settings[S::note]) + S::first_note]
                          .value.ticks(time.ticks_per_bar))
                : own * share;
        note.left = frame * per_frame(note, time) + length;
    };

    // What goes on by itself does not outlive the transport (MFX-2): after what the clips ended
    // as it stopped, and before anything else.
    bool halted = !time.halts;
    const auto halt_once = [&]() noexcept EVENFLOW_REALTIME {
        if (std::exchange(halted, true)) {
            return;
        }
        for (std::size_t pitch = 0; pitch < notes_.size(); ++pitch) {
            if (!notes_[pitch].held) {
                stop(static_cast<std::uint8_t>(pitch), 0, out);
            }
        }
    };

    for (const LiveMidiEvent& event : in) {
        if (event.frame > 0) {
            halt_once();
        }
        end_up_to(event.frame, time, out);
        if (!event.message.is_note()) {
            out.control(event.message, event.frame);
            continue;
        }
        const std::uint8_t pitch = event.message.data1;
        Note& note = notes_[pitch];
        const double now = event.frame * time.ticks_per_frame;
        if (starts_note(event)) {
            out.press(pitch);
            note.held = true;
            note.velocity = event.message.data2;
            note.tune = event.tune;
            note.ticks = event.ticks;
            note.down = now;
            if (at_release) {
                continue;
            }
            if (unit != S::by_share || note.ticks > 0.0) {
                end_after(note, event.frame, note.ticks);
            } else {
                note.ends = false;
            }
            play(pitch, event.frame, out);
            continue;
        }
        note.held = false;
        const double was = now - note.down;
        if (note.sounds && !note.ends) {
            // A live one, which can only become longer.
            note.ends = true;
            note.in_ticks = true;
            note.left = now + std::max(0.0, share - 1.0) * was;
            if (note.left <= now) {
                stop(pitch, event.frame, out);
            }
        } else if (at_release && !(time.halts && event.frame == 0)) {
            end_after(note, event.frame, was);
            play(pitch, event.frame, out);
        }
    }
    halt_once();
    if (time.frames == 0) {
        return;
    }
    end_up_to(time.frames - 1, time, out);
    for (Note& note : notes_) {
        note.left -= time.frames * per_frame(note, time);
        note.down -= time.frames * time.ticks_per_frame;
    }
}

} // namespace evenflow::engine

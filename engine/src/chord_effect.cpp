// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chord_effect.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

using S = ChordSetting;

ChordEffect::Chord ChordEffect::made(const LiveMidiEvent& event,
                                     std::span<const double> settings) noexcept EVENFLOW_REALTIME
{
    Chord chord{.notes = {}, .tune = event.tune, .ticks = event.ticks, .waits = false};
    std::size_t count = 0;
    const auto add = [&](std::uint8_t pitch, double velocity) noexcept EVENFLOW_REALTIME {
        chord.notes[count++] = {
            .state = Note::State::waits,
            .pitch = pitch,
            .velocity =
                static_cast<std::uint8_t>(std::clamp<long>(std::lround(velocity), 1, 127))};
    };
    const std::uint8_t root = event.message.data1;
    add(root, event.message.data2);
    const bool in_scale = settings[S::in_scale] >= 0.5;
    const Scale scale = scale_of(settings.subspan(S::scale));
    for (std::size_t n = 0; n < S::most_notes; ++n) {
        const auto its = settings.subspan(S::of_note(n, 0), S::note_values);
        if (its[S::note_on] < 0.5) {
            continue;
        }
        const auto away = static_cast<int>(std::lround(its[S::note_interval]));
        const int semitones = root + away;
        const std::optional<std::uint8_t> pitch =
            in_scale ? moved_in(scale, root, away)
            : semitones >= 0 && semitones <= MidiNote::max_pitch
                ? std::optional(static_cast<std::uint8_t>(semitones))
                : std::nullopt;
        if (pitch) { // else it is no note
            add(*pitch, event.message.data2 * its[S::note_velocity] / 100.0);
        }
    }
    const double strum = settings[S::strum] / 1000.0;
    if (count > 1 && strum > 0.0) {
        const bool downward = settings[S::direction] >= 0.5;
        // Seven at most, each put where it belongs among those before it.
        for (std::size_t n = 1; n < count; ++n) {
            const Note note = chord.notes[n];
            std::size_t at = n;
            for (; at > 0; --at) {
                const Note& before = chord.notes[at - 1];
                if (downward ? before.pitch >= note.pitch : before.pitch <= note.pitch) {
                    break;
                }
                chord.notes[at] = before;
            }
            chord.notes[at] = note;
        }
        for (std::size_t n = 0; n < count; ++n) {
            chord.notes[n].wait = strum * static_cast<double>(n) / static_cast<double>(count - 1);
        }
    }
    return chord;
}

void ChordEffect::start_until(std::uint32_t frame, const NoteTime& time, NoteWriter& out) noexcept
    EVENFLOW_REALTIME
{
    while (true) {
        double first = frame;
        Chord* of = nullptr;
        Note* next = nullptr;
        for (Chord& chord : chords_) {
            if (!chord.waits) {
                continue;
            }
            chord.waits = false;
            for (Note& note : chord.notes) {
                if (note.state != Note::State::waits) {
                    continue;
                }
                chord.waits = true;
                const double at =
                    std::max(0.0, std::ceil(note.wait / time.seconds_per_frame - 1.0e-6));
                if (at < first) {
                    first = at;
                    of = &chord;
                    next = &note;
                }
            }
        }
        if (next == nullptr) {
            return;
        }
        next->state = out.start(next->pitch, next->velocity, static_cast<std::uint32_t>(first),
                                static_cast<std::uint8_t>(of - chords_.data()), of->tune, of->ticks)
                          ? Note::State::sounds
                          : Note::State::none;
    }
}

void ChordEffect::process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                          std::span<const double> settings,
                          NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    for (const LiveMidiEvent& event : in) {
        start_until(event.frame, time, out);
        if (!event.message.is_note()) {
            out.control(event.message, event.frame);
            continue;
        }
        Chord& chord = chords_[event.message.data1];
        if (starts_note(event)) {
            out.press(event.message.data1);
            chord = made(event, settings);
            chord.waits = true;
            for (Note& note : chord.notes) {
                note.wait += event.frame * time.seconds_per_frame;
            }
            continue;
        }
        for (const Note& note : chord.notes) {
            if (note.state == Note::State::sounds) {
                out.end(note.pitch, event.frame, release_of(event));
            }
        }
        chord = {}; // those that wait still are left out
    }
    start_until(time.frames, time, out);
    for (Chord& chord : chords_) {
        if (chord.waits) {
            for (Note& note : chord.notes) {
                note.wait -= time.frames * time.seconds_per_frame;
            }
        }
    }
}

} // namespace evenflow::engine

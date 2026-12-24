// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a clip on a Timeline plays, one time round its loop after the other.

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>

namespace evenflow::engine {

// Calls `pass(place, at, length)` for each time round that a clip plays in `lasts` of its own
// ticks: from `place` in it, `at` ticks after its start.
template <class Pass>
void for_each_pass(Tick start, bool loops, Tick loop_begin, Tick loop_end, Tick lasts, Pass&& pass)
{
    Tick place = start;
    for (Tick at = 0; at < lasts;) {
        const Tick length = loops ? std::min(loop_end - place, lasts - at) : lasts - at;
        if (length <= 0) {
            return;
        }
        pass(place, at, length);
        at += length;
        place = loop_begin;
    }
}

// Calls `visit(note, from, to)` for each note that a MIDI clip plays in its first `length`
// ticks, with the ticks of the Timeline that it is heard from and up to.
template <class Visit>
void for_each_note(const TimelineClip& clip, const TempoMap& song, Tick length, Visit&& visit)
{
    const ClipPath path = path_of(clip, song);
    for_each_pass(path.start, path.loops, path.loop_begin, path.loop_end, length,
                  [&](Tick place, Tick at, Tick pass) {
                      const Tick starts = clip.position + at;
                      for (const MidiNote& note : clip.clip.midi()->notes) {
                          if (note.start >= place && note.start < place + pass) {
                              const Tick from = starts + note.start - place;
                              visit(note, from, std::min(from + note.length, starts + pass));
                          }
                      }
                  });
}

} // namespace evenflow::engine

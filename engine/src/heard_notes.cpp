// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/heard_notes.hpp>

#include "clip_passes.hpp"

namespace evenflow::engine {

std::vector<MidiNote> heard_notes(const TimelineClip& clip, const TempoMap& song, Tick length)
{
    std::vector<MidiNote> heard;
    if (clip.clip.midi() == nullptr) {
        return heard;
    }
    for_each_note(clip, song, length, [&](const MidiNote& note, Tick from, Tick to) {
        if (!note.off) {
            MidiNote& there = heard.emplace_back(note);
            there.start = from - clip.position;
            there.length = to - from;
        }
    });
    return heard;
}

} // namespace evenflow::engine

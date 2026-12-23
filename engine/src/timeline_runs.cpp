// SPDX-License-Identifier: AGPL-3.0-or-later

#include "timeline_runs.hpp"

#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace evenflow::engine {
namespace {

// Where a clip that starts at `start` is `after` ticks later.
Tick place_after(Tick start, Tick after, bool loop, Tick loop_begin, Tick loop_end) noexcept
{
    const Tick place = start + after;
    return loop && place >= loop_end
               ? loop_begin + (place - loop_begin) % (loop_end - loop_begin)
               : place;
}

Tick loop_begin(const AudioClip& clip) noexcept
{
    return clip.loop_start.value_or(clip.start_tick);
}

Tick loop_end(const AudioClip& clip)
{
    const Tick begin = loop_begin(clip);
    return begin + clip.loop_length.value_or(clip.region_end_tick() - begin);
}

// Where a MIDI clip begins to play: one whose start marker is not before its loop's end
// begins with the loop.
Tick first_tick(const MidiClip& clip) noexcept
{
    return clip.loop && clip.start >= clip.loop_end() ? clip.loop_begin() : clip.start;
}

// Whether `next` goes on with the notes of `clip`.
bool goes_on(const MidiClip& clip, Tick plays_for, const MidiClip& next)
{
    return clip.loop == next.loop
           && (!clip.loop
               || (clip.loop_begin() == next.loop_begin() && clip.loop_end() == next.loop_end()
                   && clip.loop_end() > clip.loop_begin()))
           && next.start
                  == place_after(clip.start, plays_for, clip.loop, clip.loop_begin(),
                                 clip.loop_end())
           && clip.notes == next.notes;
}

// Whether `next` goes on with the audio of `clip`, with the same settings.
bool goes_on(const AudioClip& clip, std::int64_t plays_for, const AudioClip& next)
{
    if (clip.audio != next.audio || clip.stretch != next.stretch || clip.gain_db != next.gain_db
        || clip.declick != next.declick) {
        return false;
    }
    if (!clip.stretch) {
        return clip.region_end() == next.start;
    }
    return clip.stretch_mode == next.stretch_mode && clip.transpose == next.transpose
           && clip.detune_cents == next.detune_cents
           && clip.preserve_formants == next.preserve_formants
           && clip.source_tempo == next.source_tempo && clip.anchors == next.anchors
           && clip.loop == next.loop
           && (!clip.loop
               || (loop_begin(clip) == loop_begin(next) && loop_end(clip) == loop_end(next)
                   && loop_end(clip) > loop_begin(clip)))
           && next.start_tick
                  == place_after(clip.start_tick, plays_for, clip.loop, loop_begin(clip),
                                 loop_end(clip));
}

// Whether `next` begins where the last sample of `clip` ends.
bool touch(const TimelineClip& clip, const TimelineClip& next, Tempo tempo)
{
    if (clip.by_ticks()) {
        return clip.position + clip.plays_for() == next.position;
    }
    const TickRate rate(clip.clip->audio->sample_rate(), tempo);
    // Each starts on a sample, somewhat after its tick, so the pieces of a clip that was cut
    // can be one sample off, counted from the start of the one or the other. As they are one
    // again here, that is not heard.
    return std::abs(rate.samples_until({.tick = clip.position}, next.position) - clip.plays_for())
           <= 1;
}

bool joins(const TimelineClip& clip, const TimelineClip& next, Tempo tempo)
{
    if (clip.midi_clip.has_value() != next.midi_clip.has_value() || !touch(clip, next, tempo)) {
        return false;
    }
    return clip.midi_clip ? goes_on(*clip.midi_clip, clip.plays_for(), *next.midi_clip)
                          : goes_on(*clip.clip, clip.plays_for(), *next.clip);
}

// Whether it is on, and its file is there (TLN-9).
bool sounds(const TimelineClip& one)
{
    return one.midi_clip ? one.midi_clip->active
                         : one.clip && one.clip->active && !one.clip->offline();
}

void take_in(TimelineClip& clip, const TimelineClip& next)
{
    if (clip.loops()) {
        clip.length += next.length;
    } else if (clip.midi_clip) {
        clip.midi_clip->end = next.midi_clip->region_end();
        clip.midi_clip->length = std::max(clip.midi_clip->length, next.midi_clip->length);
    } else {
        clip.clip->end = next.clip->end;
        clip.clip->end_tick = next.clip->end_tick;
    }
}

} // namespace

bool plays_on_into(const TimelineClip& clip, const TimelineClip& next, Tempo tempo)
{
    const TimelineClip both[] = {clip, next};
    return joined_clips(both, tempo).size() == 1 && sounds(clip) && sounds(next);
}

std::vector<TimelineClip> joined_clips(std::span<const TimelineClip> clips, Tempo tempo)
{
    std::vector<TimelineClip> joined;
    bool whole = false; // the last of them ends where the clip before does
    for (const TimelineClip& one : clips) {
        if (!sounds(one)) {
            whole = false;
            continue;
        }
        TimelineClip clip = one;
        if (clip.midi_clip) {
            clip.midi_clip->start = first_tick(*clip.midi_clip);
        }
        if (whole && joins(joined.back(), clip, tempo)) {
            take_in(joined.back(), clip);
        } else {
            joined.push_back(std::move(clip));
            whole = true;
        }
    }
    return joined;
}

void TimelineRuns::finish()
{
    by_id_.clear();
    by_id_.reserve(runs_.size());
    for (std::size_t n = 0; n < runs_.size(); ++n) {
        by_id_.emplace_back(runs_[n].clip.id, n);
        if (n + 1 < runs_.size() && runs_[n].end != TimelineRun::by_itself) {
            runs_[n].end = std::min(runs_[n].end, runs_[n + 1].start);
        }
    }
    std::ranges::sort(by_id_);
}

std::size_t TimelineRuns::first_from(Tick tick) const noexcept EVENFLOW_REALTIME
{
    return static_cast<std::size_t>(std::ranges::lower_bound(runs_, tick, {}, &TimelineRun::start)
                                    - runs_.begin());
}

const TimelineRun* TimelineRuns::at(Tick tick) const noexcept EVENFLOW_REALTIME
{
    const std::size_t next = first_from(tick + 1);
    return next > 0 && tick < runs_[next - 1].end ? &runs_[next - 1] : nullptr;
}

const ClipNode* TimelineRuns::find(ClipId id) const noexcept EVENFLOW_REALTIME
{
    const auto found =
        std::ranges::lower_bound(by_id_, id, {}, &std::pair<ClipId, std::size_t>::first);
    return found != by_id_.end() && found->first == id ? &runs_[found->second].clip : nullptr;
}

} // namespace evenflow::engine

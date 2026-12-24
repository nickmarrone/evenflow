// SPDX-License-Identifier: AGPL-3.0-or-later

#include "timeline_runs.hpp"

#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <utility>
#include <variant>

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
           && clip.notes == next.notes && clip.controllers == next.controllers;
}

// Whether `next` goes on with the audio of `clip`, with the same settings.
bool goes_on(const AudioClip& clip, std::int64_t plays_for, const AudioClip& next)
{
    if (clip.audio != next.audio || clip.reversed.has_value() != next.reversed.has_value()
        || clip.stretch != next.stretch || clip.gain_db != next.gain_db
        || clip.declick != next.declick) {
        return false;
    }
    if (!clip.stretch) {
        return clip.region_end() == next.start;
    }
    return clip.stretch_mode == next.stretch_mode && clip.slices == next.slices
           && clip.transient_sensitivity == next.transient_sensitivity
           && clip.added_transients == next.added_transients
           && clip.removed_transients == next.removed_transients
           && clip.transpose == next.transpose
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

bool joins(const TimelineClip& clip, const TimelineClip& next, const TempoMap& song)
{
    if (clip.clip.is_midi() != next.clip.is_midi()
        || !clips_touch(clip, next, song)) {
        return false;
    }
    // Fades part them, and so does a crossfade but for one that only gives the clip again.
    if (clip.fade_out.length > 0 || next.fade_in.length > 0
        || (clip.crossfade && clip.crossfade->shape != Crossfade::Shape::equal_gain)) {
        return false;
    }
    return clip.clip.midi() ? goes_on(*clip.clip.midi(), clip.plays_for(), *next.clip.midi())
                          : goes_on(*clip.clip.audio(), clip.plays_for(), *next.clip.audio());
}

// Whether it is on, and its file is there (TLN-9).
bool sounds(const TimelineClip& one)
{
    return one.clip.midi() ? one.clip.midi()->active
                         : one.clip.audio() && one.clip->active && !one.clip.audio()->offline();
}

void take_in(TimelineClip& clip, const TimelineClip& next)
{
    clip.fade_out = next.fade_out;
    clip.crossfade = next.crossfade;
    if (clip.loops()) {
        clip.length += next.length;
    } else if (clip.clip.midi()) {
        clip.clip.midi()->end = next.clip.midi()->region_end();
        clip.clip.midi()->length = std::max(clip.clip.midi()->length, next.clip.midi()->length);
    } else {
        clip.clip.audio()->end = next.clip.audio()->end;
        clip.clip.audio()->end_tick = next.clip.audio()->end_tick;
    }
}

} // namespace

bool plays_on_into(const TimelineClip& clip, const TimelineClip& next, const TempoMap& song)
{
    const TimelineClip both[] = {clip, next};
    return joined_clips(both, song).size() == 1 && sounds(clip) && sounds(next);
}

std::vector<TimelineClip> joined_clips(std::span<const TimelineClip> clips, const TempoMap& song)
{
    std::vector<TimelineClip> joined;
    bool whole = false; // the last of them ends where the clip before does
    for (const TimelineClip& one : clips) {
        if (!sounds(one)) {
            whole = false;
            continue;
        }
        TimelineClip clip = one;
        if (clip.clip.midi()) {
            clip.clip.midi()->start = first_tick(*clip.clip.midi());
        }
        if (whole && joins(joined.back(), clip, song)) {
            take_in(joined.back(), clip);
        } else {
            joined.push_back(std::move(clip));
            whole = true;
        }
    }
    return joined;
}

std::vector<ClipPiece> pieces_of(std::span<const TimelineClip> timeline,
                                 const TimelineClip& joined, const TimelineClip& placed,
                                 const TempoMap& song)
{
    const Tick end = joined.end(song);
    std::vector<ClipPiece> pieces;
    bool curves = false;
    for (const TimelineClip& one : timeline) {
        const bool first = one.id() == joined.id();
        if (!first && (pieces.empty() || !sounds(one) || one.position >= end)) {
            continue;
        }
        // What plays by its frames is as far on as those say, whatever the tempo.
        const double start =
            one.by_ticks()
                ? static_cast<double>(one.position - placed.position)
                : (static_cast<double>(one.clip.audio()->start) - static_cast<double>(placed.clip.audio()->start))
                      * static_cast<double>(ClipAutomation::ticks_per_second)
                      / static_cast<double>(one.clip.audio()->audio->sample_rate());
        pieces.push_back({.clip = one.id(), .from = first ? 0.0 : start, .start = start});
        curves = curves || !one.clip->curves.empty();
    }
    if (!curves) {
        pieces.clear();
    }
    return pieces;
}

std::vector<CrossfadedClip> with_crossfades(std::vector<TimelineClip> clips, const TempoMap& song)
{
    std::vector<CrossfadedClip> all;
    all.reserve(clips.size());
    for (const TimelineClip& clip : clips) {
        all.push_back({.clip = clip});
        all.back().clip.limit_fades();
    }
    for (std::size_t n = 0; n + 1 < clips.size(); ++n) {
        const Tick reach = crossfade_reach(clips, n, song);
        const Tick cut = clips[n + 1].position;
        if (reach <= 0) {
            continue;
        }
        const auto longer = with_edges(all[n].clip, all[n].clip.position, cut + reach, song);
        const auto earlier =
            with_edges(all[n + 1].clip, cut - reach, all[n + 1].clip.end(song), song);
        if (!longer || !earlier) {
            continue;
        }
        all[n].clip = *longer;
        all[n].clip.fade_out = {};
        all[n].gives_way = true;
        all[n + 1].clip = *earlier;
        all[n + 1].clip.fade_in = {};
        all[n + 1].over = 2 * reach;
        all[n + 1].shape = clips[n].crossfade->shape;
    }
    return all;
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
    from_disk_ = std::ranges::any_of(runs_, [](const TimelineRun& run) {
        const auto* const audio = std::get_if<AudioClipNode>(&run.clip.content);
        return audio != nullptr && audio->audio != nullptr && audio->audio->disk() != nullptr;
    });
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

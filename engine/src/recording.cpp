// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/recording.hpp>

#include <evenflow/engine/automation_span.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace evenflow::engine {
namespace {

// The clip as it is now, or nothing if it is gone or how long it is cannot be known.
std::optional<TimelineClip> clip_of(const Project& project, ClipId id)
{
    if (!project.find_clip(id)) {
        return std::nullopt;
    }
    try {
        return project.as_on_timeline(id);
    } catch (const std::exception&) {
        return std::nullopt; // its file is missing: it is silent
    }
}

double in_curve_ticks(const TimelineClip& clip, double place)
{
    return clip.by_ticks() ? place
                           : place * static_cast<double>(ClipAutomation::ticks_per_second);
}

// What a clip that is at `place` comes to be at, `on` ticks of the Timeline later.
double later(const TimelineClip& clip, double place, Tick from, Tick on, const TempoMap& song)
{
    TimelineClip there = clip;
    there.position = from;
    return place + path_of(there, song).curve_at(static_cast<double>(on));
}

} // namespace

std::optional<TimelineClip> played_part(const TimelineClip& clip, double place, Tick at,
                                        Tick until, const TempoMap& song)
{
    if (until <= at) {
        return std::nullopt;
    }
    TimelineClip part = clip;
    part.position = at;
    part.fade_in = {};
    part.fade_out = {};
    part.crossfade.reset();
    AudioClip* const audio = part.clip.audio();
    if (!part.by_ticks()) {
        const double rate = audio->audio ? audio->audio->sample_rate() : 48'000.0;
        const double frame =
            std::round(place * rate / static_cast<double>(ClipAutomation::ticks_per_second));
        audio->start = static_cast<std::size_t>(std::max(frame, 0.0));
        if (audio->start >= audio->region_end()) {
            return std::nullopt;
        }
        return with_edges(part, at, std::min(until, part.end(song)), song);
    }

    const ClipPath path = path_of(part, song);
    auto start = static_cast<Tick>(std::llround(place));
    const Tick lasts = until - at;
    if (path.loops) {
        if (start >= path.loop_end) {
            start = path.loop_begin
                    + (start - path.loop_begin) % (path.loop_end - path.loop_begin);
        }
        part.length = lasts;
        // Which else begins where the clip does.
        part.clip->loop_start = path.loop_begin;
        part.clip->loop_length = path.loop_end - path.loop_begin;
    }
    if (audio != nullptr) {
        const Tick end = audio->end_tick.value_or(start);
        audio->start_tick = start;
        if (!path.loops) {
            audio->end_tick = std::min(end, start + lasts);
        }
        return path.loops || *audio->end_tick > start ? std::optional(std::move(part))
                                                      : std::nullopt;
    }
    MidiClip& midi = *part.clip.midi();
    const Tick end = midi.region_end();
    midi.start = start;
    if (!path.loops) {
        midi.end = std::min(end, start + lasts);
        part.length = std::max<Tick>(*midi.end - start, 0);
    }
    return path.loops || *midi.end > start ? std::optional(std::move(part)) : std::nullopt;
}

Recording::Span* Recording::open(TrackId track)
{
    const auto span = std::find_if(spans_.rbegin(), spans_.rend(), [track](const Span& each) {
        return each.track == track && !each.until;
    });
    return span != spans_.rend() ? &*span : nullptr;
}

void Recording::close(Span& span, Tick at)
{
    if (!span.pieces.empty() && !span.pieces.back().until) {
        span.pieces.back().until = at;
    }
}

void Recording::start(Span& span, const Project& project, const RecordedEvent& event)
{
    close(span, event.tick);
    std::optional<TimelineClip> clip = clip_of(project, event.clip);
    if (!clip) {
        return;
    }
    double place = in_curve_ticks(*clip, event.place);
    if (event.kind == RecordedEvent::Kind::starts) {
        place += static_cast<double>(path_of(*clip, project.tempo_map()).start);
    }
    span.pieces.push_back(
        {.source = event.clip, .clip = std::move(*clip), .place = place, .from = event.tick});
}

void Recording::take(const RecordedEvent& event, const Project& project)
{
    using Kind = RecordedEvent::Kind;
    if (ended_ || (!begun_ && event.kind != Kind::begins)) {
        return; // or it is still of the one before
    }
    Span* const span = open(event.track);
    switch (event.kind) {
    case Kind::begins: begun_ = true; break;
    case Kind::breaks:
        for (Span& each : spans_) {
            if (!each.until) {
                close(each, event.tick);
                each.until = event.tick;
            }
        }
        break;
    case Kind::ends: end(event.tick); break;
    case Kind::with_grid:
        if (span == nullptr) {
            spans_.push_back({.track = event.track, .from = event.tick});
        }
        break;
    case Kind::starts:
    case Kind::goes_on:
        if (span != nullptr) {
            start(*span, project, event);
        }
        break;
    case Kind::stops:
        if (span != nullptr) {
            close(*span, event.tick);
        }
        break;
    case Kind::with_timeline:
        if (span != nullptr) {
            close(*span, event.tick);
            span->until = event.tick;
        }
        break;
    }
}

void Recording::follow(const Project& project, Tick now)
{
    for (Span& span : spans_) {
        if (span.until || span.pieces.empty() || span.pieces.back().until
            || span.pieces.back().from > now) {
            continue;
        }
        Piece& last = span.pieces.back();
        std::optional<TimelineClip> clip = clip_of(project, last.source);
        if (!clip || *clip == last.clip) {
            continue; // one that is gone is heard to stop
        }
        Piece next{.source = last.source, .clip = std::move(*clip), .from = now};
        const double reached =
            later(last.clip, last.place, last.from, now - last.from, project.tempo_map());
        // It is another place in the file, or in the notes, once Stretch is switched.
        next.place = next.clip.by_ticks() == last.clip.by_ticks()
                         ? reached
                         : static_cast<double>(path_of(next.clip, project.tempo_map()).start);
        if (now == last.from) {
            last = std::move(next);
        } else {
            last.until = now;
            span.pieces.push_back(std::move(next));
        }
    }
}

void Recording::end(Tick at)
{
    for (Span& span : spans_) {
        if (!span.until) {
            close(span, at);
            span.until = at;
        }
    }
    ended_ = true;
}

std::vector<TrackId> Recording::write(Project& project, const DestinationSurroundings& around,
                                      Tick now) const
{
    std::vector<TrackId> written;
    for (const Span& span : spans_) {
        const Tick until = span.until.value_or(now);
        if (until <= span.from
            || std::ranges::none_of(project.tracks(), [&](const Track& track) {
                   return track.id == span.track;
               })) {
            continue;
        }
        project.clear_timeline(span.track, span.from, until);
        for (const LanePart& lane :
             automation_of(project, around, span.track, span.from, until)) {
            if (const auto reach = destination_reach(project, around, lane.destination)) {
                AutomationPoints own;
                own.push_back({.tick = 0, .value = reach->base_value});
                put_automation(project, around, lane.destination, span.from, until, own);
            }
        }
        for (const Piece& piece : span.pieces) {
            if (auto part = played_part(piece.clip, piece.place, piece.from,
                                        std::min(piece.until.value_or(until), until),
                                        project.tempo_map())) {
                const Tick at = part->position;
                (void)project.place_clip(span.track, std::move(*part), at);
            }
        }
        if (std::ranges::find(written, span.track) == written.end()) {
            written.push_back(span.track);
        }
    }
    return written;
}

} // namespace evenflow::engine

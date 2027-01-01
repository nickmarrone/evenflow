// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/consolidate.hpp>

#include "clip_passes.hpp"
#include "timeline_runs.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace evenflow::engine {
namespace {

// Where each clip is heard up to: its end, or where the next begins (TLN-5).
Tick heard_until(const std::vector<TimelineClip>& clips, std::size_t n, const TempoMap& song)
{
    const Tick end = clips[n].end(song);
    return n + 1 < clips.size() ? std::min(end, clips[n + 1].position) : end;
}

// What the clips of the part have for each Clip Modulation Source (CLM-1), one after the other;
// where one has nothing the Source is at 0 (CLM-3).
std::vector<ClipCurve> curves_over(const Project& project, const TrackSpan& span)
{
    const TempoMap& song = project.tempo_map();
    std::vector<TimelineClip> clips = project.track(span.track).timeline;
    constexpr Tick far = std::numeric_limits<Tick>::max() / 2;
    const auto no_id = [] { return ClipId{}; };
    clear_span(clips, 0, span.from, song, no_id);
    clear_span(clips, span.to, far, song, no_id);

    std::map<ModulatorId, AutomationPoints> all;
    for (const TimelineClip& clip : clips) {
        if (clip.clip->active) {
            for (const ClipCurve& curve : clip.clip->curves) {
                all.try_emplace(curve.source);
            }
        }
    }
    const AutomationPoints nothing{{.tick = 0, .value = 0.0, .hold = true}};
    for (auto& [source, points] : all) {
        Tick done = 0; // from the start of the part
        for (std::size_t n = 0; n < clips.size(); ++n) {
            const TimelineClip& clip = clips[n];
            const auto curve = std::ranges::find(clip.clip->curves, source, &ClipCurve::source);
            if (!clip.clip->active || curve == clip.clip->curves.end()) {
                continue;
            }
            const Tick starts = clip.position - span.from;
            if (starts > done || done == 0) {
                append_part(points, nothing, done);
            }
            const ClipPath path = path_of(clip, song);
            const Tick length = std::min(path.lasts, heard_until(clips, n, song) - clip.position);
            const auto lasts = static_cast<Tick>(
                std::ceil(path.curve_at(static_cast<double>(length)) - 1.0e-6));
            AutomationPoints heard;
            const auto add = [&](Tick place, Tick at, Tick pass) {
                append_part(heard, part_of(*curve->points, ClipCurve::range, place, place + pass),
                            at);
            };
            if (curve->length) {
                for_each_pass(0, true, 0, *curve->length, lasts, add);
            } else {
                for_each_pass(path.start, path.loops, path.loop_begin, path.loop_end, lasts, add);
            }
            if (path.per_tick != 1.0 || path.song) {
                heard = with_ticks(std::move(heard), [&](Tick at) {
                    return std::min(static_cast<Tick>(
                                        std::llround(path.on_at(static_cast<double>(at)))),
                                    length);
                });
            }
            append_part(points, heard, starts);
            done = starts + length;
        }
        if (done < span.to - span.from) {
            append_part(points, nothing, done);
        }
    }
    std::vector<ClipCurve> curves;
    // In the order of the track's Sources.
    for (const ModulatorId source : project.clip_modulation(span.track)) {
        if (const auto found = all.find(source); found != all.end()) {
            curves.push_back(
                {.source = source,
                 .points = std::make_shared<const AutomationPoints>(std::move(found->second))});
        }
    }
    return curves;
}

// What the MIDI clips of the part have for each controller (MID-43), one after the other. Where
// one has nothing it is at rest, or stays where it was (MID-44).
std::vector<ControllerCurve> controllers_over(const Project& project, const TrackSpan& span)
{
    const TempoMap& song = project.tempo_map();
    const std::vector<TimelineClip> clips = clips_in(project, span);
    std::map<MidiController, AutomationPoints> all;
    for (const TimelineClip& clip : clips) {
        if (clip.clip->active) {
            for (const ControllerCurve& curve : clip.clip.midi()->controllers) {
                all.try_emplace(curve.controller);
            }
        }
    }
    std::vector<ControllerCurve> curves;
    for (auto& [controller, points] : all) {
        const auto leave = [&, &made = points, which = controller](Tick at) {
            const double value = which.rests() || made.empty() ? 0.0 : made.back().value;
            if (which.rests() || !made.empty()) {
                append_part(made, {{.tick = 0, .value = value, .hold = true}}, at);
            }
        };
        Tick done = 0; // from the start of the part
        for (std::size_t n = 0; n < clips.size(); ++n) {
            const TimelineClip& clip = clips[n];
            const std::vector<ControllerCurve>& own = clip.clip.midi()->controllers;
            const auto curve = std::ranges::find(own, controller, &ControllerCurve::controller);
            if (!clip.clip->active || curve == own.end()) {
                continue;
            }
            const Tick starts = std::max(clip.position, span.from);
            const Tick ends = std::min(heard_until(clips, n, song), span.to);
            if (starts - span.from > done || points.empty()) {
                leave(done);
            }
            const ClipPath path = path_of(clip, song);
            for_each_pass(path.start, path.loops, path.loop_begin, path.loop_end,
                          ends - clip.position, [&](Tick place, Tick at, Tick pass) {
                              const Tick late = std::max(starts - clip.position - at, Tick{0});
                              if (late < pass) {
                                  append_part(points,
                                              part_of(curve->points(), controller.range(),
                                                      place + late, place + pass),
                                              clip.position + at + late - span.from);
                              }
                          });
            done = ends - span.from;
            leave(done);
        }
        for (AutomationPoint& point : points) {
            point.value = std::round(point.value); // where a slope was cut
        }
        if (!points.empty()) {
            curves.emplace_back(controller, std::move(points));
        }
    }
    return curves;
}

// What the new clip has of the first of the old ones.
void take_looks(ClipBasics& made, const Project& project, const TrackSpan& span)
{
    const std::vector<TimelineClip> clips = clips_in(project, span);
    if (!clips.empty()) {
        if (made.name.empty()) { // that of an audio clip is its file's (AUD-45)
            made.name = clips.front().clip->name;
        }
        made.colour = clips.front().clip->colour;
        made.time_signature = clips.front().clip->time_signature;
    }
    made.curves = curves_over(project, span);
}

// An Anchor `per_tick` frames a tick after `from`, as far as `most` ticks on: at whole frames and
// ticks that give that speed as exactly as playing directly asks (AUD-32), if there are any.
std::optional<Anchor> anchor_at_speed(const Anchor& from, double per_tick, Tick most)
{
    // The convergents of the continued fraction, each the best there is with ticks as few.
    std::int64_t frames[2] = {0, 1};
    std::int64_t ticks[2] = {1, 0};
    double rest = per_tick;
    for (int n = 0; n < 40; ++n) {
        const double whole = std::floor(rest);
        const auto part = static_cast<std::int64_t>(whole);
        const std::int64_t next_frames = part * frames[1] + frames[0];
        const std::int64_t next_ticks = part * ticks[1] + ticks[0];
        frames[0] = std::exchange(frames[1], next_frames);
        ticks[0] = std::exchange(ticks[1], next_ticks);
        if (ticks[1] > most) {
            return std::nullopt;
        }
        const double ratio = static_cast<double>(frames[1]) / static_cast<double>(ticks[1]);
        if (frames[1] > 0 && std::abs(ratio / per_tick - 1.0) < 1.0e-10) {
            const std::int64_t times = most / ticks[1];
            return Anchor{.sample = from.sample + static_cast<std::size_t>(times * frames[1]),
                          .tick = from.tick + times * ticks[1]};
        }
        rest = 1.0 / (rest - whole);
        if (!std::isfinite(rest)) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<TrackSpan> span_of(const Project& project, TrackId track,
                                 const std::vector<ClipId>& clips)
{
    const TempoMap& song = project.tempo_map();
    const std::vector<TimelineClip>& timeline = project.track(track).timeline;
    std::optional<TrackSpan> span;
    for (std::size_t n = 0; n < timeline.size(); ++n) {
        const TimelineClip& clip = timeline[n];
        if (std::ranges::find(clips, clip.id()) == clips.end()) {
            continue;
        }
        if (!span) {
            // All of a crossfade is in it, or it could not go on as it was.
            const Tick into = n > 0 ? crossfade_reach(timeline, n - 1, song) : 0;
            span = TrackSpan{.track = track, .from = clip.position - into, .to = 0};
        }
        span->to = heard_until(timeline, n, song) + crossfade_reach(timeline, n, song);
    }
    return span;
}

std::vector<TimelineClip> clips_in(const Project& project, const TrackSpan& span)
{
    std::vector<TimelineClip> found;
    for (const TimelineClip& clip : project.track(span.track).timeline) {
        if (clip.position < span.to && clip.end(project.tempo_map()) > span.from) {
            found.push_back(clip);
        }
    }
    return found;
}

TimelineClip consolidated_notes(const Project& project, const TrackSpan& span)
{
    const TempoMap& song = project.tempo_map();
    MidiClip made;
    made.length = span.to - span.from;
    // Joined where they go on from one to the next, so that notes over a cut stay whole.
    const std::vector<TimelineClip> clips =
        joined_clips(project.track(span.track).timeline, song);
    std::map<std::tuple<std::size_t, Tick, std::uint16_t>, std::uint16_t> groups;
    for (std::size_t n = 0; n < clips.size(); ++n) {
        const TimelineClip& clip = clips[n];
        const Tick length = heard_until(clips, n, song) - clip.position;
        for_each_note(clip, song, length, [&](const MidiNote& note, Tick from, Tick to) {
            const Tick start = std::max(from, span.from);
            const Tick end = std::min(to, span.to);
            if (start < end) {
                MidiNote& there = made.notes.emplace_back(note);
                there.start = from;
                there.length = to - from;
                there.cut_front(start - from);
                there.start = start - span.from;
                there.length = end - start;
                // Of one that is cut, as many repeats as are left.
                there.repeats = static_cast<std::uint8_t>(
                    std::max<Tick>((note.repeats * there.length + note.length - 1) / note.length, 1));
                if (note.group != 0) {
                    // Each pass still chooses for itself (NOTE-7).
                    there.group = groups
                                      .try_emplace({n, from - note.start, note.group},
                                                   static_cast<std::uint16_t>(groups.size() + 1))
                                      .first->second;
                }
            }
        });
    }
    std::ranges::sort(made.notes, note_order);
    made.controllers = controllers_over(project, span);
    if (const auto first = clips_in(project, span); !first.empty() && first.front().clip.is_midi()) {
        made.scale = first.front().clip.midi()->scale;
    }
    take_looks(made, project, span);
    TimelineClip placed;
    placed.length = made.length;
    placed.clip = std::move(made);
    return placed;
}

ConsolidatingRender render_of(const Project& project, const TrackSpan& span,
                              const std::filesystem::path& file, std::uint32_t sample_rate,
                              std::uint32_t block_frames)
{
    Project part(project.folder(), 1);
    part.set_tempo_changes(project.tempo_map().tempos());
    const TrackId track = part.add_audio_track("Consolidate");
    std::vector<std::pair<ClipId, Crossfade>> crossfades;
    for (TimelineClip& clip : clips_in(project, span)) {
        const Tick position = clip.position;
        const std::optional<Crossfade> crossfade = std::exchange(clip.crossfade, std::nullopt);
        const ClipId placed = part.place_clip(track, std::move(clip), position);
        if (crossfade) {
            crossfades.emplace_back(placed, *crossfade);
        }
    }
    // Once the clips they go into are there.
    for (const auto& [clip, crossfade] : crossfades) {
        const std::vector<TimelineClip>& timeline = part.track(track).timeline;
        const auto from = std::ranges::find(timeline, clip, &TimelineClip::id);
        if (from + 1 != timeline.end() && clips_touch(*from, *(from + 1), part.tempo_map())) {
            part.set_crossfade(clip, crossfade);
        }
    }
    ExportSettings settings;
    settings.files = {{.path = file, .track = track, .before_strip = true}};
    settings.from = span.from;
    settings.to = span.to;
    settings.format = {.kind = AudioFileKind::wav, .bits = 32};
    settings.sample_rate = sample_rate;
    settings.block_frames = block_frames;
    return {.project = std::move(part), .settings = std::move(settings)};
}

std::vector<Anchor> anchors_of_part(const TempoMap& song, Tick from_tick, Tick to_tick,
                                    std::uint32_t sample_rate, std::size_t frames)
{
    const double rate = sample_rate;
    const Tick length = to_tick - from_tick;
    const double begins = song.seconds_at(static_cast<double>(from_tick));
    const auto frame_at = [&](Tick tick) {
        const double seconds = song.seconds_at(static_cast<double>(from_tick + tick)) - begins;
        return std::min(static_cast<std::size_t>(std::llround(seconds * rate)),
                        frames);
    };

    // Where the tempo changes, and each beat of a ramp.
    const auto& tempos = song.tempos();
    std::vector<std::pair<Tick, bool>> parts; // from where, and whether the tempo stays there
    for (std::size_t n = 0; n < tempos.size(); ++n) {
        const Tick next = n + 1 < tempos.size() ? tempos[n + 1].tick - from_tick : length;
        const Tick from = std::max<Tick>(tempos[n].tick - from_tick, 0);
        const Tick to = std::min(next, length);
        if (from >= to) {
            continue;
        }
        const bool ramps = tempos[n].ramps && n + 1 < tempos.size();
        parts.emplace_back(from, !ramps);
        for (Tick beat = from + ticks_per_quarter_note; ramps && beat < to;
             beat += ticks_per_quarter_note) {
            parts.emplace_back(beat, false);
        }
    }
    std::vector<Anchor> anchors;
    const auto add = [&anchors](const Anchor& anchor) {
        if (anchors.empty()
            || (anchor.tick > anchors.back().tick && anchor.sample > anchors.back().sample)) {
            anchors.push_back(anchor);
        }
    };
    for (std::size_t n = 0; n < parts.size(); ++n) {
        const auto [from, steady] = parts[n];
        const Tick to = n + 1 < parts.size() ? parts[n + 1].first : length;
        const Anchor start{.sample = frame_at(from), .tick = from};
        add(start);
        const double tempo = song.tempo_at(from_tick + from).bpm();
        const double per_tick =
            rate * 60.0 / (tempo * static_cast<double>(ticks_per_quarter_note));
        // At exactly the speed it has here, whole frames and ticks do not always come to the
        // end: from there to the next change it is a fraction of a frame off.
        const bool last = n + 1 == parts.size();
        auto exact = steady ? anchor_at_speed(start, per_tick, to - from) : std::nullopt;
        if (constexpr Tick near = ticks_per_quarter_note / 16;
            exact && !last && exact->tick < to && to - exact->tick < near) {
            exact = anchor_at_speed(start, per_tick, to - from - near);
        }
        if (exact && exact->sample <= frames) {
            add(*exact);
        } else if (last) {
            add({.sample = frame_at(to), .tick = to});
        }
    }
    return anchors;
}

TimelineClip consolidated_audio(Project& project, const TrackSpan& span,
                                const std::filesystem::path& file)
{
    TimelineClip made = project.read_audio_clip(file, false, MediaStorage::copy);
    AudioClip& clip = *made.clip.audio();
    const TempoMap& song = project.tempo_map();
    const Tick length = span.to - span.from;
    clip.stretch = true;
    clip.anchors = anchors_of_part(song, span.from, span.to, clip.audio->sample_rate(),
                                   clip.audio->frames());
    clip.source_tempo = song.tempo_at(span.from);
    clip.start_tick = 0;
    clip.end_tick = length;
    clip.declick = false; // its ends are as they were rendered
    // It keeps the sound of its clips at another tempo too.
    clip.stretch_mode = StretchMode::high_quality;
    const std::vector<TimelineClip> before = clips_in(project, span);
    if (const AudioClip* const first = before.empty() ? nullptr : before.front().clip.audio();
        first != nullptr && std::ranges::all_of(before, [first](const TimelineClip& each) {
            const AudioClip* const audio = each.clip.audio();
            return audio != nullptr && audio->stretch
                   && audio->stretch_mode == first->stretch_mode && audio->slices == first->slices;
        })) {
        clip.stretch_mode = first->stretch_mode;
        clip.slices = first->slices;
    }
    take_looks(clip, project, span);
    made.length = length;
    return made;
}

} // namespace evenflow::engine

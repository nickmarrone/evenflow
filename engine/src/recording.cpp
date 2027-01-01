// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/recording.hpp>

#include "clip_passes.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/automation_span.hpp>
#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <memory>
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

// How far a curve of its own length has come when the clip is at `place`.
Tick gone_round(const TimelineClip& clip, double place, const TempoMap& song)
{
    const double gone = place - static_cast<double>(path_of(clip, song).start);
    return std::max<Tick>(static_cast<Tick>(std::llround(gone)), 0);
}

// `there` with what was set in the stretch from `from` to `until`; what is after it is as it was,
// or, if not `returns`, as it was left. `at` makes a change, and `was` says what the song has.
template <class Change, class Value, class Make, class Was>
std::vector<Change> with_set(const std::vector<Change>& there,
                             const std::vector<std::pair<Tick, std::optional<Value>>>& set,
                             Tick until, std::optional<Tick> returns, const Make& make,
                             const Was& was)
{
    std::vector<Change> changes;
    const auto put = [&changes](const Change& change) {
        if (!changes.empty() && changes.back().tick == change.tick) {
            changes.back() = change;
        } else {
            changes.push_back(change);
        }
    };
    const auto keep = [&](Tick from, Tick to) {
        for (const Change& change : there) {
            if (change.tick >= from && change.tick < to) {
                put(change);
            }
        }
    };
    bool by_hand = false;
    Tick reached = 0;
    for (const auto& [tick, value] : set) {
        if (!by_hand) {
            keep(reached, tick);
            if (value && tick > 0) {
                put(was(tick - 1)); // where a ramp was cut short
            }
        }
        if (value) {
            put(make(tick, *value));
        } else if (by_hand) {
            put(was(tick));
        }
        by_hand = value.has_value();
        reached = tick;
    }
    if (!by_hand) {
        keep(reached, last_tempo_tick + 1);
    } else if (returns && *returns <= last_tempo_tick) {
        put(was(std::max(*returns, until)));
        keep(std::max(*returns, until) + 1, last_tempo_tick + 1);
    }
    return changes;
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
    for (ClipCurve& curve : part.clip->curves) {
        if (const Tick by = curve.length ? gone_round(clip, place, song) : 0; by > 0) {
            curve.points = std::make_shared<const AutomationPoints>(
                turned_by(*curve.points, ClipCurve::range, *curve.length, by % *curve.length));
        }
    }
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

Recording::Hand* Recording::hand_on(const ModulationDestination& destination)
{
    const auto hand = std::find_if(hands_.rbegin(), hands_.rend(), [&](const Hand& each) {
        return each.destination == destination && !each.until;
    });
    return hand != hands_.rend() ? &*hand : nullptr;
}

void Recording::close_all(Tick at)
{
    for (Span& span : spans_) {
        if (!span.until) {
            close(span, at);
            span.until = at;
        }
    }
    for (Hand& hand : hands_) {
        if (!hand.until) {
            hand.until = at;
        }
    }
    for (SoundSpan& sound : sound_spans_) {
        if (!sound.until) {
            sound.until = at;
        }
    }
    for (NoteSpan& notes : note_spans_) {
        if (!notes.until) {
            notes.until = at;
        }
    }
    if (!stretches_.empty() && !stretches_.back().until) {
        stretches_.back().until = at;
    }
}

void Recording::mark(std::vector<Stretch::Mark>& marks, const RecordedEvent& event)
{
    const Stretch::Mark here{.tick = event.tick,
                             .frame = event.frame,
                             .tempo = event.tempo.value_or(marks.empty() ? Tempo{}
                                                                         : marks.back().tempo)};
    if (!marks.empty() && marks.back().tick >= event.tick) {
        marks.back().tempo = here.tempo;
    } else {
        marks.push_back(here);
    }
}

double Recording::frame_at(const Stretch& stretch, Tick tick, std::uint32_t sample_rate)
{
    const auto next = std::ranges::upper_bound(stretch.marks, tick, {}, &Stretch::Mark::tick);
    const Stretch::Mark& before =
        next == stretch.marks.begin() ? stretch.marks.front() : *std::prev(next);
    const double frame = static_cast<double>(before.frame);
    const double on = static_cast<double>(tick - before.tick);
    if (next == stretch.marks.end() || next == stretch.marks.begin()) {
        return frame + std::round(on * frames_per_tick(sample_rate, before.tempo));
    }
    return frame
           + on * static_cast<double>(next->frame - before.frame)
                 / static_cast<double>(std::max<Tick>(next->tick - before.tick, 1));
}

std::size_t Recording::first_of(const Sound& sound) const
{
    return static_cast<std::size_t>(
        std::ranges::find(sound_spans_, sound.take, &SoundSpan::take) - sound_spans_.begin());
}

bool Recording::has_sound(std::uint32_t take) const noexcept
{
    return std::ranges::find(sounds_, take, &Sound::take) != sounds_.end();
}

std::vector<RecordedPart> Recording::parts_of(std::uint32_t take, std::uint64_t late,
                                              std::uint32_t sample_rate, std::uint64_t frames,
                                              Tick now) const
{
    std::vector<RecordedPart> parts;
    const auto sound = std::ranges::find(sounds_, take, &Sound::take);
    if (sound == sounds_.end()) {
        return parts;
    }
    for (std::size_t each = 0; each < sound_spans_.size(); ++each) {
        const SoundSpan& span = sound_spans_[each];
        if (span.take != take) {
            continue;
        }
        const Stretch& stretch = stretches_[span.stretch];
        const auto in_file = [&](Tick tick) {
            return frame_at(stretch, tick, sample_rate) + static_cast<double>(late)
                   - static_cast<double>(sound->file_frame);
        };
        Tick until = span.until.value_or(now);
        if (in_file(until) > static_cast<double>(frames)) {
            // It broke off, or goes on still: up to the last tick that is there.
            Tick there = span.from;
            while (there + 1 < until) {
                const Tick middle = there + (until - there) / 2;
                (in_file(middle) <= static_cast<double>(frames) ? there : until) = middle;
            }
            until = there;
        }
        const auto sample = [&](Tick tick) {
            return static_cast<std::size_t>(std::max(std::llround(in_file(tick)), 0LL));
        };
        if (until <= span.from || sample(until) <= sample(span.from)) {
            continue;
        }
        RecordedPart part{.track = sound->track,
                          .from = span.from,
                          .until = until,
                          .frame = sample(span.from),
                          .beside = span.beside,
                          .broken_off = stretch.broken_off()};
        std::vector<Tick> ticks{span.from};
        std::vector<Tick> ahead;
        bool steady = true; // before it
        for (const Stretch::Mark& mark : stretch.marks) {
            if (mark.tick <= span.from) {
                steady = steady && (ahead.empty() || mark.tempo == part.tempo);
                part.tempo = mark.tempo;
                ahead.push_back(mark.tick);
            } else if (mark.tick < until) {
                ticks.push_back(mark.tick);
            }
        }
        ticks.push_back(until);
        // An Anchor only where the song did not go on as it had: each place is known to within
        // a frame, so the speeds that fit all since the last one lie between two.
        if (sound->ahead && each == first_of(*sound)) {
            part.before = std::max<Tick>(
                static_cast<Tick>(std::floor(
                    static_cast<double>(span.from)
                    - tick_at(stretch,
                              static_cast<double>(sound->file_frame) - static_cast<double>(late),
                              sample_rate))),
                0);
        }
        const auto add = [&](Tick tick) {
            const Anchor anchor{.sample = sample(tick), .tick = tick - span.from + part.before};
            if (part.anchors.empty() || anchor.sample > part.anchors.back().sample) {
                part.anchors.push_back(anchor);
            }
        };
        const auto follow = [&](const std::vector<Tick>& places) {
            add(places.front());
            std::size_t last = 0;
            double slowest = 0.0;
            double fastest = std::numeric_limits<double>::infinity();
            for (std::size_t n = 1; n < places.size(); ++n) {
                const double begun = in_file(places[last]);
                const auto on = static_cast<double>(places[n] - places[last]);
                const double speed = (in_file(places[n]) - begun) / on;
                if (speed < slowest || speed > fastest) {
                    add(places[n - 1]);
                    last = n - 1;
                    slowest = 0.0;
                    fastest = std::numeric_limits<double>::infinity();
                }
                const double from = in_file(places[last]);
                const auto by = static_cast<double>(places[n] - places[last]);
                slowest = std::max(slowest, (in_file(places[n]) - from - 1.0) / by);
                fastest = std::min(fastest, (in_file(places[n]) - from + 1.0) / by);
            }
            // The end is where it is, whatever came just before it.
            if (part.anchors.size() > 1 && part.anchors.back().sample >= sample(places.back())) {
                part.anchors.pop_back();
            }
            add(places.back());
        };
        if (part.before > 0 && !steady) {
            // At one tempo, that before the first Anchor goes on as it is.
            std::erase_if(ahead, [&](Tick tick) { return tick <= span.from - part.before; });
            ahead.insert(ahead.begin(), span.from - part.before);
            if (ahead.back() != span.from) {
                ahead.push_back(span.from);
            }
            follow(ahead);
        }
        follow(ticks);
        for (const Stretch::Mark& gap : stretch.gaps) {
            if (gap.tick >= span.from && gap.tick < until && gap.frame >= sound->file_frame) {
                part.gaps.push_back({.frame = static_cast<std::size_t>(gap.frame - sound->file_frame),
                                     .lost = gap.lost});
            }
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

void Recording::open_notes(TrackId track, Tick at, bool first, bool beside)
{
    note_spans_.push_back(
        {.stretch = stretches_.size() - 1, .track = track, .from = at, .first = first,
         .beside = beside});
}

void Recording::close_notes(TrackId track, Tick at)
{
    for (NoteSpan& span : note_spans_) {
        if (span.track == track && !span.until) {
            span.until = at;
        }
    }
}

void Recording::change_side(TrackId track, Tick at, bool beside)
{
    // What has only just begun did so on the other side.
    const auto turn = [&](auto& spans, const auto& is_of_track, const auto& open_again) {
        for (std::size_t n = 0, many = spans.size(); n < many; ++n) {
            if (spans[n].until || !is_of_track(spans[n])) {
                continue;
            }
            if (spans[n].from == at) {
                spans[n].beside = beside;
            } else {
                spans[n].until = at;
                open_again(n);
            }
        }
    };
    turn(
        sound_spans_,
        [&](const SoundSpan& span) {
            return std::ranges::any_of(sounds_, [&](const Sound& sound) {
                return sound.take == span.take && sound.track == track;
            });
        },
        [&](std::size_t n) {
            SoundSpan next{.stretch = sound_spans_[n].stretch, .take = sound_spans_[n].take};
            next.from = at;
            next.beside = beside;
            sound_spans_.push_back(next);
        });
    turn(
        note_spans_, [&](const NoteSpan& span) { return span.track == track; },
        [&](std::size_t n) {
            NoteSpan next{.stretch = note_spans_[n].stretch, .track = track};
            next.from = at;
            next.beside = beside;
            note_spans_.push_back(next);
        });
}

double Recording::tick_at(const Stretch& stretch, double frame, std::uint32_t sample_rate)
{
    const auto next = std::ranges::upper_bound(
        stretch.marks, frame, {},
        [](const Stretch::Mark& mark) { return static_cast<double>(mark.frame); });
    const Stretch::Mark& before =
        next == stretch.marks.begin() ? stretch.marks.front() : *std::prev(next);
    const double on = frame - static_cast<double>(before.frame);
    const auto tick = static_cast<double>(before.tick);
    if (next == stretch.marks.end() || next == stretch.marks.begin()) {
        return tick + on / frames_per_tick(sample_rate, before.tempo);
    }
    return tick
           + on * static_cast<double>(next->tick - before.tick)
                 / static_cast<double>(std::max<std::uint64_t>(next->frame - before.frame, 1));
}

std::uint64_t Recording::notes_until() const
{
    return stretches_.empty() ? 0 : stretches_.back().marks.back().frame + notes_late_;
}

std::vector<Recording::SpanNotes::Moved>
Recording::controllers_of(const NoteSpan& span, Tick until, Tick before) const
{
    const Stretch& stretch = stretches_[span.stretch];
    const double begins = frame_at(stretch, span.from, sample_rate_);
    const double ends = frame_at(stretch, until, sample_rate_);
    ControllerTake take;
    struct Range {
        Tick from = 0;
        Tick to = 0;
    };
    std::map<MidiController, Range> moved;
    for (const Played& played : played_) {
        const auto controller = MidiController::of(played.message);
        const auto frame = static_cast<double>(played.frame);
        if (played.track != span.track || !controller || frame >= ends) {
            continue;
        }
        if (frame < begins) {
            take.add(0, played.message); // where it was as this began
            continue;
        }
        const Tick at = std::clamp<Tick>(std::llround(tick_at(stretch, frame, sample_rate_)),
                                         span.from, until - 1)
                        - span.from + before;
        take.add(at, played.message);
        moved.try_emplace(*controller, Range{.from = at}).first->second.to = at + 1;
    }
    std::vector<SpanNotes::Moved> all;
    for (ControllerCurve& curve : take.curves()) {
        // One that is held is moved all along: a wheel that is not at rest, or a pedal.
        const bool held = curve.controller.rests() && curve.value_at(0) != 0;
        const auto found = moved.find(curve.controller);
        if (found == moved.end() && !held) {
            continue;
        }
        const MidiController which = curve.controller;
        const Tick last = before + until - span.from;
        const bool stays = which.rests() && curve.steps().back().value != 0;
        all.push_back({.curve = std::move(curve),
                       .from = held ? 0 : found->second.from,
                       .to = stays || found == moved.end() ? last : found->second.to});
    }
    return all;
}

Recording::SpanNotes Recording::notes_of(const NoteSpan& span, Tick until, bool with_held) const
{
    const Stretch& stretch = stretches_[span.stretch];
    const double begins = frame_at(stretch, span.from, sample_rate_);
    const double ends = frame_at(stretch, until, sample_rate_);
    struct Key {
        std::uint8_t channel = 0;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        double from = 0.0;
        double to = std::numeric_limits<double>::infinity();
        std::uint8_t release = MidiNote::usual_release;
        std::vector<std::pair<double, NoteExpression>> expression{}; // and its frames
    };
    std::vector<Key> keys;
    // Of each pitch on each channel the key that is down, if one is, counted from 1.
    std::array<std::size_t, 16 * (MidiNote::max_pitch + 1U)> down{};
    const auto down_at = [&down](const MidiMessage& message) -> std::size_t& {
        return down[message.channel() * (MidiNote::max_pitch + 1U) + message.data1];
    };
    for (const Played& played : played_) {
        const MidiMessage& message = played.message;
        if (played.track == span.track && message.is_note_expression()) {
            if (const std::size_t key = down_at(message); key != 0) {
                keys[key - 1].expression.emplace_back(static_cast<double>(played.frame),
                                                      message.note_expression());
            }
            continue;
        }
        const bool on = message.is_note_on() && message.data2 > 0;
        if (played.track != span.track || (!on && !message.is_note_on() && !message.is_note_off())) {
            continue;
        }
        const auto frame = static_cast<double>(played.frame);
        // It ends, or is pressed again without a word of its end.
        std::size_t& held = down_at(message);
        if (held != 0) {
            keys[held - 1].to = frame;
            if (message.is_note_off()) {
                keys[held - 1].release = message.data2;
            }
            held = 0;
        }
        if (on) {
            keys.push_back({.channel = message.channel(),
                            .pitch = message.data1,
                            .velocity = message.data2,
                            .from = frame});
            held = keys.size();
        }
    }
    const double early = early_note * sample_rate_;
    std::erase_if(keys, [&](Key& key) {
        if (!with_held && std::isinf(key.to)) {
            return true;
        }
        if (key.from < begins && key.from >= begins - early && span.first) {
            key.to = std::max(key.to, begins + 1.0);
            key.from = begins;
        }
        if (key.from < begins && !span.first) {
            return true;
        }
        const bool ahead =
            stretch.ahead && key.from >= static_cast<double>(*stretch.ahead); // it lies there
        return key.from >= ends || (key.to <= begins && !ahead);
    });
    SpanNotes made;
    const auto tick_of = [&](double frame) {
        return frame == begins ? span.from // which is seldom on a whole frame
                               : static_cast<Tick>(
                                     std::llround(tick_at(stretch, frame, sample_rate_)));
    };
    for (const Key& key : keys) {
        made.before = std::max(made.before, span.from - tick_of(key.from));
    }
    for (const Key& key : keys) {
        const Tick start = std::max<Tick>(tick_of(key.from) - span.from, -made.before);
        const Tick end = std::min(key.to < ends ? tick_of(key.to) : until, until) - span.from;
        std::vector<NoteCurves::Heard> heard;
        for (const auto& [frame, expression] : key.expression) {
            heard.push_back({.tick = tick_of(frame) - span.from - start,
                             .seconds = frame / sample_rate_,
                             .now = expression});
        }
        made.notes.push_back({.pitch = key.pitch,
                              .start = start + made.before,
                              .length = std::max<Tick>(end - start, 1),
                              .velocity = key.velocity,
                              .release = key.release,
                              .curves = NoteCurves::heard(heard)});
    }
    normalize_notes(made.notes);
    made.controllers = controllers_of(span, until, made.before);
    return made;
}

std::vector<RecordedNotes> Recording::notes_so_far(Tick now) const
{
    std::vector<RecordedNotes> all;
    for (const NoteSpan& span : note_spans_) {
        const Tick until = span.until.value_or(now);
        if (until <= span.from) {
            continue;
        }
        SpanNotes made = notes_of(span, until);
        for (MidiNote& note : made.notes) {
            note.start -= made.before;
            if (note.start < 0) {
                note.cut_front(-note.start);
                note.length = std::max<Tick>(note.length, 1);
            }
        }
        std::vector<ControllerCurve> controllers;
        for (const SpanNotes::Moved& moved : made.controllers) {
            AutomationPoints points =
                part_of(moved.curve, made.before,
                        made.before + until - span.from);
            controllers.emplace_back(moved.curve.controller, std::move(points));
        }
        all.push_back({.track = span.track,
                       .from = span.from,
                       .until = until,
                       .notes = std::move(made.notes),
                       .controllers = std::move(controllers),
                       .beside = span.beside});
    }
    return all;
}

void Recording::write_notes(Project& project, const NoteSpan& span, Tick until,
                            Written& written, bool meanwhile) const
{
    const auto on = std::ranges::find(project.tracks(), span.track, &Track::id);
    if (until <= span.from || on == project.tracks().end()) {
        return;
    }
    const SpanNotes made = notes_of(span, until, !meanwhile || span.until.has_value());
    if (!made.any_heard() && made.controllers.empty()) {
        return; // nothing was played, and what is there stays
    }
    // Controllers alone go to the notes that are there, and do not take their place.
    const bool adds = adds_notes_ || !made.any_heard();
    // "Keys 3", as a file would be named.
    const auto unused_name = [&] {
        for (int number = 1;; ++number) {
            std::string name = on->name + " " + std::to_string(number);
            const auto has_it = [&name](const TimelineClip& clip) {
                return clip.clip->name == name;
            };
            if (std::ranges::none_of(on->timeline, has_it)
                && std::ranges::none_of(on->takes, [&](const std::vector<TimelineClip>& row) {
                       return std::ranges::any_of(row, has_it);
                   })) {
                return name;
            }
        }
    };
    const std::string name = unused_name();
    // A clip from `from` up to `to` with those notes that begin there, if any is heard.
    const auto clip_over = [&](Tick from, Tick to, Tick before) -> std::optional<TimelineClip> {
        SpanNotes there{.before = before};
        const Tick length = before + to - from;
        const Tick first = from - span.from + made.before - before;
        for (MidiNote note : made.notes) {
            note.start -= first;
            if (note.start >= 0 && note.start < length) {
                note.length = std::min(note.length, length - note.start);
                there.notes.push_back(note);
            }
        }
        std::vector<ControllerCurve> controllers;
        for (const SpanNotes::Moved& moved : made.controllers) {
            AutomationPoints points = part_of(moved.curve, first, first + length);
            if (moved.from < first + length && moved.to > first && !points.empty()) {
                controllers.emplace_back(moved.curve.controller, std::move(points));
            }
        }
        if (!there.any_heard() && controllers.empty()) {
            return std::nullopt;
        }
        MidiClip clip;
        clip.name = name;
        clip.loop = false;
        clip.start = before;
        clip.length = length;
        clip.notes = std::move(there.notes);
        clip.controllers = std::move(controllers);
        clip.scale = project.scale();
        TimelineClip placed;
        placed.position = from;
        placed.length = to - from;
        placed.clip = std::move(clip);
        return placed;
    };
    const auto place = [&](Tick from, Tick to, Tick before) {
        if (auto clip = clip_over(from, to, before)) {
            (void)project.place_clip(span.track, std::move(*clip), from);
        }
    };
    const Stretch& stretch = stretches_[span.stretch];
    if (!meanwhile && !(adds_notes_ && goes_round())) {
        if (auto take = clip_over(span.from, until, made.before)) {
            take->broken_off = stretch.broken_off();
            (void)project.add_takes(span.track, {std::move(*take)});
        }
    }
    if (span.beside || (stretch.broken_off() && !adds)) {
        // The track has the clips that it played there (REC-11), or a pass that is whole (TAKE-3).
    } else if (!adds) {
        project.clear_timeline(span.track, span.from, until);
        place(span.from, until, made.before);
    } else {
        // Into the clips there are, and into new ones between them.
        const std::vector<TimelineClip> there = project.track(span.track).timeline;
        Tick reached = span.from;
        for (const TimelineClip& clip : there) {
            const TempoMap& song = project.tempo_map();
            const Tick end = clip.end(song);
            if (end <= span.from || clip.position >= until) {
                continue;
            }
            if (clip.position > reached) {
                place(reached, clip.position, reached == span.from ? made.before : 0);
            }
            reached = std::max(reached, end);
            const ClipPath path = path_of(clip, song);
            for (MidiNote note : made.notes) {
                const Tick at = std::max(note.start - made.before, Tick{0}) + span.from;
                if (at < clip.position || at >= end) {
                    continue;
                }
                note.cut_front(std::max(made.before - note.start, Tick{0}));
                note.start = static_cast<Tick>(
                    std::llround(path.curve_at(static_cast<double>(at - clip.position))));
                const Tick content = path.loops ? path.loop_end : clip.clip.midi()->region_end();
                note.length = std::min(note.length, content - note.start);
                if (note.length > 0) {
                    project.add_midi_note(clip.id(), note);
                }
            }
            // Each controller as long as it was moved; the last time round of a loop counts.
            std::vector<ControllerCurve> controllers = clip.clip.midi()->controllers;
            const Tick starts = clip.position - span.from + made.before; // as those count
            for (const SpanNotes::Moved& moved : made.controllers) {
                for_each_pass(
                    path.start, path.loops, path.loop_begin, path.loop_end, end - clip.position,
                    [&](Tick at_clip, Tick at, Tick pass) {
                        const Tick from = std::max({starts + at, moved.from, made.before});
                        const Tick to = std::min(starts + at + pass, moved.to);
                        if (from < to) {
                            const Tick in_clip = at_clip + from - starts - at;
                            put_controller(controllers, moved.curve.controller, in_clip,
                                           in_clip + to - from,
                                           part_of(moved.curve, from, to));
                        }
                    });
            }
            for (const ControllerCurve& curve : controllers) {
                project.set_controller_curve(clip.id(), curve.controller, curve.points());
            }
        }
        if (reached < until) {
            place(reached, until, reached == span.from ? made.before : 0);
        }
    }
    if (std::ranges::find(written.tracks, span.track) == written.tracks.end()) {
        written.tracks.push_back(span.track);
    }
}

bool Recording::goes_round() const noexcept
{
    return std::ranges::any_of(stretches_,
                               [](const Stretch& stretch) { return stretch.goes_round; });
}

void Recording::add_notes_to(Project& project, Tick until) const
{
    if (!adds_notes_) {
        return;
    }
    Written written;
    for (const NoteSpan& span : note_spans_) {
        if (!span.beside) {
            write_notes(project, span, span.until.value_or(until), written, true);
        }
    }
}

double Recording::seconds(const TempoMap& song, Tick now) const
{
    double sum = 0.0;
    for (const Stretch& stretch : stretches_) {
        sum += song.seconds_at(static_cast<double>(stretch.until.value_or(now)))
               - song.seconds_at(static_cast<double>(stretch.from));
    }
    return std::max(sum, 0.0);
}

std::optional<Tick> Recording::first_gap() const noexcept
{
    for (const Stretch& stretch : stretches_) {
        if (!stretch.gaps.empty()) {
            return stretch.gaps.front().tick;
        }
    }
    return std::nullopt;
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
    if (event.kind == Kind::clip_place) {
        return; // of the Grid's clips, not of the song
    }
    if (event.kind == Kind::midi) {
        const std::uint64_t late = event.from_port ? notes_late_ : 0;
        played_.push_back({.track = event.track,
                           .frame = static_cast<std::int64_t>(event.frame)
                                    - static_cast<std::int64_t>(late),
                           .message = event.message});
        return;
    }
    if (!ended_ && (!begun_ || pauses())) {
        if (event.kind == Kind::nears) {
            ahead_.clear();
        }
        if (event.kind == Kind::nears || (event.kind == Kind::passes && !ahead_.empty())) {
            mark(ahead_, event);
            return;
        }
    }
    if (ended_ || (!begun_ && event.kind != Kind::begins)) {
        return; // or it is still of the one before
    }
    Span* const span = open(event.track);
    const bool beside =
        span != nullptr || std::ranges::find(beside_, event.track) != beside_.end();
    switch (event.kind) {
    case Kind::nears: break; // above
    case Kind::begins: {
        const bool round = !stretches_.empty() && stretches_.back().goes_round;
        begun_ = true;
        stretches_.push_back({.from = event.tick, .came_round = round});
        if (event.ahead) {
            stretches_.back().marks = std::move(ahead_);
            stretches_.back().ahead = event.file_frame;
        }
        ahead_.clear();
        mark(stretches_.back().marks, event);
        for (const Sound& sound : sounds_) {
            if (!sound.ended) { // it goes on, in the same file
                sound_spans_.push_back(
                    {.stretch = stretches_.size() - 1, .take = sound.take, .from = event.tick});
            }
        }
        for (std::size_t n = 0, many = hands_.size(); n < many; ++n) {
            if (hands_[n].goes_on) { // over the jump
                hands_[n].goes_on = false;
                hands_.push_back({.stretch = stretches_.size() - 1,
                                  .destination = hands_[n].destination,
                                  .moves = {{event.tick, hands_[n].moves.back().second}}});
            }
        }
        break;
    }
    case Kind::breaks:
        stretches_.back().goes_round = event.round;
        for (Hand& hand : hands_) {
            hand.goes_on = !hand.until;
        }
        mark(stretches_.back().marks, event);
        close_all(event.tick);
        break;
    case Kind::moves:
        if (Hand* const hand = hand_on(event.destination)) {
            if (hand->moves.back().first == event.tick) {
                hand->moves.back().second = event.value;
            } else {
                hand->moves.emplace_back(event.tick, event.value);
            }
        } else {
            hands_.push_back({.stretch = stretches_.size() - 1,
                              .destination = event.destination,
                              .moves = {{event.tick, event.value}}});
        }
        break;
    case Kind::lets_go:
        if (Hand* const hand = hand_on(event.destination)) {
            hand->until = event.tick;
        }
        break;
    case Kind::tempo: stretches_.back().tempos.emplace_back(event.tick, event.tempo); break;
    case Kind::signature:
        stretches_.back().signatures.emplace_back(event.tick, event.signature);
        break;
    case Kind::clip_place:
    case Kind::midi: break; // above
    case Kind::notes_begin:
        if (std::ranges::find(note_tracks_, event.track) == note_tracks_.end()) {
            note_tracks_.push_back(event.track);
        }
        open_notes(event.track, event.tick,
                   stretches_.size() == 1 || stretches_.back().ahead.has_value(), beside);
        break;
    case Kind::notes_end:
        std::erase(note_tracks_, event.track);
        close_notes(event.track, event.tick);
        break;
    case Kind::ends:
        mark(stretches_.back().marks, event);
        lost_device_ = event.device_gone;
        end(event.tick);
        break;
    case Kind::passes: mark(stretches_.back().marks, event); break;
    case Kind::gap:
        stretches_.back().gaps.push_back(
            {.tick = event.tick, .frame = event.frame, .lost = event.lost});
        break;
    case Kind::sound_begins:
        sounds_.push_back(
            {.take = event.take, .track = event.track, .file_frame = event.file_frame,
             .ahead = event.ahead});
        sound_spans_.push_back({.stretch = stretches_.size() - 1,
                                .take = event.take,
                                .from = event.tick,
                                .beside = beside});
        break;
    case Kind::sound_ends:
        for (Sound& sound : sounds_) {
            sound.ended = sound.ended || sound.take == event.take;
        }
        for (SoundSpan& each : sound_spans_) {
            if (each.take == event.take && !each.until) {
                each.until = event.tick;
            }
        }
        break;
    case Kind::with_grid:
        if (span == nullptr) {
            spans_.push_back(
                {.stretch = stretches_.size() - 1, .track = event.track, .from = event.tick});
            change_side(event.track, event.tick, true);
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
            change_side(event.track, event.tick, false);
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
    close_all(at);
    ended_ = true;
}

bool Recording::write_tempo(Project& project, Tick now) const
{
    const TempoMap song = project.tempo_map();
    // While the song has no changes, setting the tempo sets that of all of it. Then what was
    // set is what it was at first, and it stays as it was left.
    const auto put = [&](const auto& set_in, bool changes, const auto& there, const auto& make,
                         const auto& was, const auto& returns, const auto& store) {
        const bool any = std::ranges::any_of(stretches_, [&](const Stretch& stretch) {
            const auto& set = set_in(stretch);
            return changes ? std::ranges::any_of(
                                 set, [](const auto& each) { return each.second.has_value(); })
                           : set.size() > 1;
        });
        if (!any) {
            return false;
        }
        auto list = there;
        if (!changes) {
            for (const Stretch& stretch : stretches_) {
                if (!set_in(stretch).empty() && set_in(stretch).front().second) {
                    list = {make(0, *set_in(stretch).front().second)};
                    break;
                }
            }
        }
        for (const Stretch& stretch : stretches_) {
            const Tick until = std::max(stretch.until.value_or(now), stretch.from);
            const auto before = list;
            list = with_set(before, set_in(stretch), until,
                            changes ? std::optional(returns(until)) : std::nullopt, make,
                            [&](Tick tick) { return was(before, tick); });
        }
        store(std::move(list));
        return true;
    };
    const bool tempo = put(
        [](const Stretch& stretch) -> const Set<Tempo>& { return stretch.tempos; },
        song.changes_tempo(), song.tempos(),
        [](Tick tick, Tempo to) { return TempoChange{.tick = tick, .tempo = to}; },
        [](const std::vector<TempoChange>& list, Tick tick) {
            const TempoMap map(list, {SignatureChange{}});
            const auto next = std::ranges::find_if(
                list, [tick](const TempoChange& each) { return each.tick > tick; });
            return TempoChange{.tick = tick,
                               .tempo = map.tempo_at(tick),
                               .ramps = next != list.begin() && std::prev(next)->ramps};
        },
        [](Tick until) { return until; },
        [&](std::vector<TempoChange> list) { project.set_tempo_changes(std::move(list)); });
    const bool signature = put(
        [](const Stretch& stretch) -> const Set<TimeSignature>& { return stretch.signatures; },
        song.changes_signature(), song.signatures(),
        [](Tick tick, const TimeSignature& to) {
            return SignatureChange{.tick = tick, .signature = to};
        },
        [](const std::vector<SignatureChange>& list, Tick tick) {
            const TempoMap map({TempoChange{}}, list);
            return SignatureChange{.tick = tick, .signature = map.meter_at(tick).signature};
        },
        // At a bar line of the song, so that what comes after keeps its bars.
        [&](Tick until) {
            const Meter& meter = song.meter_at(until);
            const Tick bar = meter.signature.ticks_per_bar();
            return meter.origin + (until - meter.origin + bar - 1) / bar * bar;
        },
        [&](std::vector<SignatureChange> list) { project.set_signature_changes(std::move(list)); });
    return tempo || signature;
}

void Recording::write_span(Project& project, const DestinationSurroundings& around,
                           const Span& span, Tick until) const
{
    project.clear_timeline(span.track, span.from, until);
    for (const LanePart& lane : automation_of(project, around, span.track, span.from, until)) {
        if (const auto reach = destination_reach(project, around, lane.destination)) {
            put_automation(project, around, lane.destination, span.from, until,
                           {{.tick = 0, .value = reach->base_value}});
        }
    }
    for (const Piece& piece : span.pieces) {
        const TempoMap& song = project.tempo_map();
        auto part = played_part(piece.clip, piece.place, piece.from,
                                std::min(piece.until.value_or(until), until), song);
        if (!part) {
            continue;
        }
        for (ClipAutomation& automation : part->clip->automation) {
            const Tick by = automation.length ? gone_round(piece.clip, piece.place, song) : 0;
            if (const auto reach =
                    destination_reach(project, around, automation.curve.destination);
                reach && by > 0) {
                automation.curve = {automation.curve.destination,
                                    turned_by(automation.curve.points(), reach->range,
                                              *automation.length, by % *automation.length)};
            }
        }
        // What the clip had in its Slot is the Lanes' here (CLA-5).
        for (const LanePart& lane : automation_in(project, around, *part)) {
            put_automation(project, around, lane.destination, piece.from, part->end(song),
                           lane.points);
        }
        part->clip->automation.clear();
        const Tick at = part->position;
        (void)project.place_clip(span.track, std::move(*part), at);
    }
}

void Recording::write_hand(Project& project, const DestinationSurroundings& around,
                           const Hand& hand, Tick until)
{
    const auto reach = destination_reach(project, around, hand.destination);
    const Tick from = hand.moves.front().first;
    if (!reach || until <= from) {
        return;
    }
    const TempoMap& song = project.tempo_map();
    AutomationPoints points;
    for (std::size_t n = 0; n < hand.moves.size(); ++n) {
        const auto& [tick, value] = hand.moves[n];
        const bool rests = n + 1 == hand.moves.size()
                           || song.seconds_at(static_cast<double>(hand.moves[n + 1].first))
                                      - song.seconds_at(static_cast<double>(tick))
                                  > one_movement;
        points.push_back({.tick = tick - from, .value = value, .hold = rests});
    }
    put_automation(project, around, hand.destination, from, until,
                   simplified(points, reach->range, tolerance, 0, until - from));
}

Recording::Written Recording::write(Project& project, const DestinationSurroundings& around,
                                    Tick now) const
{
    Written written;
    const auto add = [&written](TrackId track) {
        if (std::ranges::find(written.tracks, track) == written.tracks.end()) {
            written.tracks.push_back(track);
        }
    };
    // Before the clips: how far one without Stretch gets depends on it.
    written.tempo = write_tempo(project, now);
    // All that gives way first, so that what is recorded lies above it in one row.
    for (const NoteSpan& span : note_spans_) {
        const Tick until = span.until.value_or(now);
        if (!adds_notes_ && !span.beside && !stretches_[span.stretch].broken_off()
            && until > span.from
            && std::ranges::any_of(project.tracks(),
                                   [&](const Track& track) { return track.id == span.track; })
            && notes_of(span, until).any_heard()) {
            project.keep_as_takes(span.track, span.from, until);
        }
    }
    for (std::size_t n = 0; n < stretches_.size(); ++n) {
        for (const Span& span : spans_) {
            const Tick until = span.until.value_or(now);
            if (span.stretch == n && until > span.from
                && std::ranges::any_of(project.tracks(), [&](const Track& track) {
                       return track.id == span.track;
                   })) {
                write_span(project, around, span, until);
                add(span.track);
            }
        }
        for (const NoteSpan& span : note_spans_) {
            if (span.stretch == n) {
                write_notes(project, span, span.until.value_or(now), written);
            }
        }
        for (const Hand& hand : hands_) { // which goes before what the clips have
            const auto track = project.track_of(hand.destination);
            if (hand.stretch == n && project.has(hand.destination)) {
                write_hand(project, around, hand, hand.until.value_or(now));
                add(track.value_or(main_track));
            }
        }
    }
    return written;
}

} // namespace evenflow::engine

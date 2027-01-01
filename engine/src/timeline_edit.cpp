// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/timeline_edit.hpp>

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

constexpr Tick far_away = std::numeric_limits<Tick>::max() / 4;

struct Loop {
    Tick begin = 0;
    Tick span = 0; // 0 without one
};
Loop loop_of(const TimelineClip& placed)
{
    if (!placed.loops()) {
        return {};
    }
    if (placed.clip.midi()) {
        const MidiClip& clip = *placed.clip.midi();
        return {clip.loop_begin(), clip.loop_end() - clip.loop_begin()};
    }
    const AudioClip& clip = *placed.clip.audio();
    const Tick begin = clip.loop_start.value_or(clip.start_tick);
    return {begin, clip.loop_length.value_or(clip.region_end_tick() - begin)};
}

// Where in its own ticks a clip begins to play.
Tick first_tick(const TimelineClip& placed, const Loop& loop)
{
    const Tick start = placed.clip.midi() ? placed.clip.midi()->start : placed.clip.audio()->start_tick;
    if (loop.span <= 0 || start < loop.begin + loop.span) {
        return start;
    }
    // A MIDI clip whose start marker is behind the loop begins with that.
    return placed.clip.midi() ? loop.begin : loop.begin + (start - loop.begin) % loop.span;
}

// What is played `by` ticks after `place`, or before it. Before the loop there is what comes
// before it in the clip, if it was to be heard, and else the pass before.
Tick place_from(Tick place, Tick by, const Loop& loop)
{
    const Tick there = place + by;
    if (loop.span <= 0 || (place < loop.begin && there < loop.begin + loop.span)
        || (there >= loop.begin && there < loop.begin + loop.span)) {
        return there;
    }
    const Tick into = (there - loop.begin) % loop.span;
    return loop.begin + (into < 0 ? into + loop.span : into);
}

// The ticks of the clip that there is something to play at, of one without a loop.
struct Content {
    Tick first = 0;
    Tick last = 0;
};
Content content_of(const TimelineClip& placed)
{
    if (placed.clip.midi()) {
        return {0, placed.clip.midi()->length};
    }
    const AudioClip& clip = *placed.clip.audio();
    const Tick end = clip.end_tick.value_or(clip.region_end_tick());
    if (clip.offline() || clip.anchors.empty()) {
        return {clip.start_tick, end}; // no more is known
    }
    const AnchorMap map(clip.anchors, 1.0,
                        frames_per_tick(clip.audio->sample_rate(), clip.source_tempo));
    AudioClip whole = clip;
    whole.end_tick.reset();
    return {std::clamp<Tick>(static_cast<Tick>(std::ceil(map.tick_at(0.0))), 0, clip.start_tick),
            std::max(end, whole.region_end_tick())};
}

std::uint32_t sample_rate_of(const AudioClip& clip)
{
    return clip.audio ? clip.audio->sample_rate() : 48'000U;
}

SongRate rate_of(const AudioClip& clip, const TempoMap& song)
{
    return {sample_rate_of(clip), song};
}

// Lets a clip with a loop begin to play at `start`, with its loop as it is.
void begin_at(TimelineClip& placed, Tick start, const Loop& loop)
{
    const auto set = [&](auto& clip, Tick& marker) {
        if (loop.span > 0) {
            clip.loop_start = loop.begin;
            clip.loop_length = loop.span;
        }
        marker = start;
    };
    if (placed.clip.midi()) {
        MidiClip& clip = *placed.clip.midi();
        set(clip, clip.start);
        if (loop.span > 0 && start >= clip.region_end()) {
            // The marker stays before the end, which a clip with a loop does not play to.
            clip.end = start + 1;
            clip.length = std::max(clip.length, start + 1);
        }
    } else {
        AudioClip& clip = *placed.clip.audio();
        set(clip, clip.start_tick);
        if (loop.span > 0 && clip.end_tick && start >= *clip.end_tick) {
            clip.end_tick = start + 1;
        }
    }
}

std::optional<TimelineClip> frames_with_edges(const TimelineClip& placed, Tick start, Tick end,
                                              const TempoMap& song)
{
    TimelineClip changed = placed;
    AudioClip& clip = *changed.clip.audio();
    const SongRate rate = rate_of(clip, song);
    // From the start of the Timeline, so that the pieces of a clip that is cut, however often,
    // are where they were in it when it plays from there.
    const auto sample = [&rate](Tick tick) { return rate.samples_until({}, tick); };
    const std::int64_t first = std::max<std::int64_t>(
        static_cast<std::int64_t>(clip.start) + sample(start) - sample(placed.position), 0);
    auto last = static_cast<std::int64_t>(clip.region_end());
    if (end != placed.end(song)) {
        last = static_cast<std::int64_t>(clip.start) + sample(end) - sample(placed.position);
    }
    const auto most = clip.audio ? static_cast<std::int64_t>(clip.audio->frames()) : last;
    last = std::min(last, most);
    if (first >= last) {
        return std::nullopt;
    }
    clip.start = static_cast<std::size_t>(first);
    clip.end = static_cast<std::size_t>(last);
    changed.position = start;
    return changed;
}

} // namespace

ClipReach reach_of(const TimelineClip& clip, const TempoMap& song)
{
    const Tick end = clip.end(song);
    if (!clip.by_ticks()) {
        if (clip.clip.audio()->offline()) {
            return {clip.position, end};
        }
        // The first tick from which all of what comes before is not more than there is.
        Tick first = 0;
        if (song.changes_tempo()) {
            first = static_cast<Tick>(std::ceil(
                song.tick_at(song.seconds_at(static_cast<double>(clip.position))
                             - static_cast<double>(clip.clip.audio()->start)
                                   / static_cast<double>(sample_rate_of(*clip.clip.audio())))
                - 1.0e-6));
        } else {
            const TickPosition before =
                TickRate(sample_rate_of(*clip.clip.audio()), song.tempo_at(0))
                    .before(clip.position, static_cast<std::uint32_t>(clip.clip.audio()->start));
            first = before.tick + (before.fraction > 0 ? 1 : 0);
        }
        TimelineClip whole = clip;
        whole.clip.audio()->end = clip.clip.audio()->audio->frames();
        return {std::clamp<Tick>(first, 0, clip.position), whole.end(song)};
    }
    const Loop loop = loop_of(clip);
    const Tick start = first_tick(clip, loop);
    if (loop.span > 0) {
        const Tick first = start < loop.begin ? clip.position - start : 0;
        return {std::max<Tick>(first, 0), far_away};
    }
    const Content content = content_of(clip);
    return {std::max<Tick>(clip.position - (start - content.first), 0),
            std::max(end, clip.position + content.last - start)};
}

namespace {

// The curves of a clip whose start has gone `by` further on, in the ticks of ClipCurve: those
// that go round by themselves stay where they were (CLM-4).
void turn_curves(TimelineClip& clip, Tick by)
{
    for (ClipCurve& curve : clip.clip->curves) {
        if (curve.length && by != 0) {
            curve.points = std::make_shared<const AutomationPoints>(
                turned_by(*curve.points, ClipCurve::range, *curve.length, by));
        }
    }
}

} // namespace

namespace {

// What a clip of a frozen track plays goes with its edges, and at one that was moved it ends.
void move_frozen(TimelineClip& changed, const TimelineClip& clip, const TempoMap& song)
{
    if (!changed.clip->frozen) {
        return;
    }
    FrozenSound& sound = *changed.clip->frozen;
    sound.begin += changed.position - clip.position;
    if (const Tick end = changed.end(song); end != clip.end(song)) {
        sound.end = std::min(sound.end, sound.begin + end - changed.position);
    }
}

std::optional<TimelineClip> with_edges_there(const TimelineClip& clip, Tick start, Tick end,
                                             const TempoMap& song);

} // namespace

std::optional<TimelineClip> with_edges(const TimelineClip& clip, Tick start, Tick end, const TempoMap& song)
{
    const ClipReach reach = reach_of(clip, song);
    start = std::max(start, reach.first);
    end = std::min(end, reach.last);
    if (clip.clip->frozen) { // there is no more than was rendered
        start = std::max(start, clip.position - clip.clip->frozen->begin);
        end = std::min(end, clip.position + clip.clip->frozen->end - clip.clip->frozen->begin);
    }
    auto changed = with_edges_there(clip, start, end, song);
    if (changed) {
        move_frozen(*changed, clip, song);
    }
    return changed;
}

namespace {

std::optional<TimelineClip> with_edges_there(const TimelineClip& clip, Tick start, Tick end,
                                             const TempoMap& song)
{
    if (start >= end) {
        return std::nullopt;
    }
    if (start == clip.position && end == clip.end(song)) {
        return clip;
    }
    if (!clip.by_ticks()) {
        auto changed = frames_with_edges(clip, start, end, song);
        if (changed) {
            const double frames = static_cast<double>(changed->clip.audio()->start)
                                  - static_cast<double>(clip.clip.audio()->start);
            const std::uint32_t rate =
                clip.clip.audio()->audio ? clip.clip.audio()->audio->sample_rate() : 48000;
            turn_curves(*changed,
                        static_cast<Tick>(std::llround(
                            frames * static_cast<double>(ClipAutomation::ticks_per_second)
                            / static_cast<double>(rate))));
        }
        return changed;
    }
    TimelineClip changed = clip;
    const Loop loop = loop_of(clip);
    const Tick first = first_tick(clip, loop);
    const Tick begins = place_from(first, start - clip.position, loop);
    changed.position = start;
    begin_at(changed, begins, loop);
    if (loop.span > 0) {
        changed.length = end - start;
    } else if (changed.clip.midi()) {
        changed.clip.midi()->end = begins + (end - start);
    } else {
        changed.clip.audio()->end_tick = begins + (end - start);
    }
    turn_curves(changed, start - clip.position);
    return changed;
}

} // namespace

ClipPath path_of(const TimelineClip& clip, const TempoMap& song)
{
    ClipPath path{.lasts = clip.end(song) - clip.position};
    if (clip.by_ticks()) {
        const Loop loop = loop_of(clip);
        path.start = first_tick(clip, loop);
        path.loops = loop.span > 0;
        path.loop_begin = loop.begin;
        path.loop_end = loop.begin + loop.span;
        return path;
    }
    const std::uint32_t rate = sample_rate_of(*clip.clip.audio());
    const double in_frame =
        static_cast<double>(ClipAutomation::ticks_per_second) / static_cast<double>(rate);
    path.start = std::llround(static_cast<double>(clip.clip.audio()->start) * in_frame);
    path.per_tick = in_frame / rate_of(*clip.clip.audio(), song).at(clip.position).ticks_per_sample();
    if (song.changes_tempo()) {
        path.song = song;
        path.position = clip.position;
    }
    return path;
}

double ClipPath::curve_at(double on) const
{
    if (!song) {
        return on * per_tick;
    }
    const auto from = static_cast<double>(position);
    return (song->seconds_at(from + on) - song->seconds_at(from))
           * static_cast<double>(ClipAutomation::ticks_per_second);
}

double ClipPath::on_at(double curve) const
{
    if (!song) {
        return curve / per_tick;
    }
    const auto from = static_cast<double>(position);
    return song->tick_at(song->seconds_at(from)
                         + curve / static_cast<double>(ClipAutomation::ticks_per_second))
           - from;
}

TimelineClip slipped(const TimelineClip& clip, Tick by, const TempoMap& song)
{
    TimelineClip changed = clip;
    if (!clip.by_ticks()) {
        if (clip.clip.audio()->offline()) {
            return clip;
        }
        AudioClip& audio = *changed.clip.audio();
        const auto start = static_cast<std::int64_t>(audio.start);
        const auto end = static_cast<std::int64_t>(audio.region_end());
        const auto frames =
            std::llround(static_cast<double>(by) / rate_of(audio, song).at(clip.position).ticks_per_sample());
        const std::int64_t back =
            std::clamp<std::int64_t>(frames, end - static_cast<std::int64_t>(audio.audio->frames()),
                                     start);
        audio.start = static_cast<std::size_t>(start - back);
        audio.end = static_cast<std::size_t>(end - back);
        return changed;
    }
    const Loop loop = loop_of(clip);
    const Tick first = first_tick(clip, loop);
    if (loop.span > 0) {
        begin_at(changed, std::max<Tick>(place_from(first, -by, loop), 0), loop);
        return changed;
    }
    const Content content = content_of(clip);
    const Tick lasts = clip.plays_for();
    const Tick begins =
        std::clamp(first - by, content.first, std::max(content.first, content.last - lasts));
    begin_at(changed, begins, loop);
    (changed.clip.midi() ? changed.clip.midi()->end : changed.clip.audio()->end_tick) = begins + lasts;
    return changed;
}

void cut_start(TimelineClip& clip) noexcept
{
    clip.fade_in = {};
    clip.limit_fades();
}

void cut_end(TimelineClip& clip) noexcept
{
    clip.fade_out = {};
    clip.crossfade.reset();
    clip.limit_fades();
}

bool clips_touch(const TimelineClip& clip, const TimelineClip& next, const TempoMap& song)
{
    if (clip.by_ticks()) {
        return clip.position + clip.plays_for() == next.position;
    }
    // Each starts on a sample, somewhat after its tick, so the pieces of a clip that was cut
    // can be one sample off, counted from the start of the one or the other. As they are one
    // again when they are played, that is not heard.
    return next.position > clip.position
           && std::abs(rate_of(*clip.clip.audio(), song)
                           .samples_until({.tick = clip.position}, next.position)
                       - clip.plays_for())
                  <= 1;
}

Tick crossfade_reach(std::span<const TimelineClip> clips, std::size_t n, const TempoMap& song)
{
    const auto fades = [&](std::size_t at) {
        return at + 1 < clips.size() && clips[at].crossfade && clips[at].clip.audio()
               && clips[at + 1].clip.audio() && clips_touch(clips[at], clips[at + 1], song);
    };
    if (!fades(n)) {
        return 0;
    }
    const TimelineClip& clip = clips[n];
    const TimelineClip& next = clips[n + 1];
    const Tick cut = next.position;
    // One that has a crossfade at either end gives half of itself to each.
    const auto share = [](Tick lasts, bool with_another) {
        return with_another ? lasts / 2 : lasts - 1;
    };
    const Tick before = share(cut - clip.position, n > 0 && fades(n - 1));
    const Tick after = share(next.end(song) - cut, fades(n + 1));
    return std::max<Tick>(std::min({clip.crossfade->length / 2, before, after,
                                    reach_of(clip, song).last - cut,
                                    cut - reach_of(next, song).first}),
                          0);
}

void clear_span(std::vector<TimelineClip>& timeline, Tick from, Tick to, const TempoMap& song,
                const std::function<ClipId()>& new_id)
{
    if (from >= to) {
        return;
    }
    std::vector<TimelineClip> left;
    left.reserve(timeline.size() + 1);
    for (std::size_t n = 0; n < timeline.size(); ++n) {
        TimelineClip& clip = timeline[n];
        const Tick end = clip.end(song);
        if (clip.position >= to || end <= from) {
            left.push_back(std::move(clip));
            continue;
        }
        // One that runs into the next is heard no further than that (TLN-5).
        const Tick heard = n + 1 < timeline.size() ? std::min(end, timeline[n + 1].position) : end;
        const bool begins_before = clip.position < from;
        if (begins_before) {
            if (auto before = with_edges(clip, clip.position, from, song)) {
                cut_end(*before);
                left.push_back(std::move(*before));
            }
        }
        if (heard > to) {
            if (auto after = with_edges(clip, to, end, song)) {
                cut_start(*after);
                if (begins_before) {
                    after->clip->id = new_id();
                }
                left.push_back(std::move(*after));
            }
        }
    }
    timeline = std::move(left);
}

std::optional<std::pair<TimelineClip, TimelineClip>>
cut_in_two(const TimelineClip& clip, Tick at, const TempoMap& song)
{
    const Tick end = clip.end(song);
    if (at <= clip.position || at >= end) {
        return std::nullopt;
    }
    auto first = with_edges(clip, clip.position, at, song);
    auto second = with_edges(clip, at, end, song);
    if (!first || !second) {
        return std::nullopt;
    }
    cut_end(*first);
    cut_start(*second);
    return std::pair(std::move(*first), std::move(*second));
}

void open_span(std::vector<TimelineClip>& timeline, Tick at, Tick length, const TempoMap& song,
               const std::function<ClipId()>& new_id)
{
    // The last one that begins before is the only one that can be heard across it.
    const auto next = std::ranges::lower_bound(timeline, at, {}, &TimelineClip::position);
    if (next != timeline.begin()) {
        TimelineClip& across = *std::prev(next);
        if (next != timeline.end() && next->position == at) {
            if (across.end(song) > at) { // it runs into the next one
                if (auto heard = with_edges(across, across.position, at, song)) {
                    cut_end(*heard);
                    across = std::move(*heard);
                }
            }
        } else if (auto parts = cut_in_two(across, at, song)) {
            across = std::move(parts->first);
            parts->second.clip->id = new_id();
            timeline.insert(next, std::move(parts->second));
        }
    }
    for (TimelineClip& clip : timeline) {
        if (clip.position >= at) {
            clip.position += length;
        }
    }
}

void close_span(std::vector<TimelineClip>& timeline, Tick from, Tick to)
{
    for (TimelineClip& clip : timeline) {
        if (clip.position >= to) {
            clip.position -= to - from;
        }
    }
}

namespace {

// A tempo that an audio clip has from one of its ticks on.
struct OwnTempo {
    Tick from = 0;
    double bpm = 0.0;
};

// From each Anchor to the next; before the first and after the last it goes on as beside them.
std::vector<OwnTempo> own_tempos(const AudioClip& clip)
{
    if (clip.anchors.size() < 2) {
        return {{.from = 0, .bpm = clip.source_tempo.bpm()}};
    }
    const double per_minute = 60.0 * static_cast<double>(clip.audio->sample_rate())
                              / static_cast<double>(ticks_per_quarter_note);
    std::vector<OwnTempo> tempos;
    for (std::size_t n = 0; n + 1 < clip.anchors.size(); ++n) {
        const Anchor& from = clip.anchors[n];
        const Anchor& to = clip.anchors[n + 1];
        tempos.push_back({.from = from.tick,
                          .bpm = per_minute * static_cast<double>(to.tick - from.tick)
                                 / static_cast<double>(to.sample - from.sample)});
    }
    return tempos;
}

std::string words(double bpm)
{
    std::array<char, 32> text{};
    std::snprintf(text.data(), text.size(), "%.2f", bpm);
    return text.data();
}

} // namespace

TakenTempo tempo_taken_from(const TimelineClip& clip, const TempoMap& song)
{
    const AudioClip* const audio = clip.clip.audio();
    if (audio == nullptr || !audio->stretch) {
        return {.changes = {}, .refusal = "Only an audio clip with Stretch on has a tempo to take."};
    }
    if (audio->offline() || audio->anchors.empty()) {
        return {.changes = {}, .refusal = "The file of this clip is missing, so its tempo is not known."};
    }
    const ClipPath path = path_of(clip, song);
    const Tick begin = clip.position;
    const Tick end = begin + path.lasts;
    if (end <= begin) {
        return {.changes = {}, .refusal = "This clip has no length."};
    }

    // Through what it plays, round its loop as often as it goes.
    const std::vector<OwnTempo> own = own_tempos(*audio);
    std::vector<TempoChange> taken;
    Tick at = path.start;
    for (Tick now = begin; now < end;) {
        const Tick stop = path.loops ? std::min(at + (end - now), path.loop_end) : at + (end - now);
        auto next = std::ranges::upper_bound(own, at, {}, &OwnTempo::from);
        auto tempo = next == own.begin() ? next : std::prev(next);
        const Tick pass = now - at;
        for (bool entered = true; entered || tempo->from < stop; entered = false) {
            const double hundredths = std::round(tempo->bpm * 100.0);
            if (!(hundredths >= Tempo::min_hundredths_of_bpm
                  && hundredths <= Tempo::max_hundredths_of_bpm)) {
                return {.changes = {},
                        .refusal = "This clip has a tempo of " + words(tempo->bpm)
                                   + " BPM, and a tempo is from 20 to 999 BPM."};
            }
            const Tempo rounded =
                Tempo::from_hundredths_of_bpm(static_cast<std::int32_t>(hundredths));
            // Where it only loops, at the same speed, there is nothing to say.
            if (!entered || taken.empty() || taken.back().tempo != rounded) {
                taken.push_back({.tick = pass + std::max(at, tempo->from), .tempo = rounded});
            }
            if (++tempo == own.end()) {
                break;
            }
        }
        if (stop <= at) {
            break; // a loop of nothing
        }
        now += stop - at;
        at = path.loop_begin;
    }

    const std::vector<TempoChange>& before = song.tempos();
    const auto covered = std::ranges::lower_bound(before, begin, {}, &TempoChange::tick);
    const auto after = std::ranges::lower_bound(before, end, {}, &TempoChange::tick);
    TakenTempo result;
    result.changes.assign(before.begin(), covered);
    if (covered != before.begin() && std::prev(covered)->ramps && covered != before.end()) {
        // It goes up to the clip as it did, and no longer to what comes with that.
        const Tick last = begin - TempoMap::step;
        if (last > result.changes.back().tick) {
            result.changes.push_back({.tick = last, .tempo = song.tempo_at(last)});
        } else {
            result.changes.back().ramps = false;
        }
    }
    result.changes.insert(result.changes.end(), taken.begin(), taken.end());
    if (after == before.end() || after->tick > end) {
        result.changes.push_back({.tick = end,
                                  .tempo = song.tempo_at(end),
                                  .ramps = after != before.end() && std::prev(after)->ramps});
    }
    result.changes.insert(result.changes.end(), after, before.end());
    if (auto refused = changes_refusal(result.changes)) {
        return {.changes = {}, .refusal = std::move(*refused)};
    }
    return result;
}

} // namespace evenflow::engine

// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/takes.hpp>

#include "clip_passes.hpp"

#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>

namespace evenflow::engine {
namespace {

// Adds a span after those there are, as one with the last if it goes on from there.
void append(std::vector<TickSpan>& spans, const TickSpan& next)
{
    if (next.from >= next.to) {
        return;
    }
    // A tick between two is what clips that end on a sample leave.
    if (!spans.empty() && next.from <= spans.back().to + 1) {
        spans.back().to = std::max(spans.back().to, next.to);
    } else {
        spans.push_back(next);
    }
}

double rate_of_file(const AudioClip& clip)
{
    return clip.audio ? clip.audio->sample_rate() : 48'000.0;
}

// Where in its file an audio clip on the Timeline is.
class InFile {
public:
    InFile(const TimelineClip& clip, const TempoMap& song)
        : clip_(clip), audio_(*clip.clip.audio()), song_(song), rate_(rate_of_file(audio_))
    {
        if (audio_.stretch) {
            path_ = path_of(clip, song);
            map_.emplace(audio_.anchors, 1.0,
                         frames_per_tick(static_cast<std::uint32_t>(rate_), audio_.source_tempo));
        }
    }

    [[nodiscard]] double frame_at(double tick)
    {
        const double on = tick - static_cast<double>(clip_.position);
        if (!map_) {
            return static_cast<double>(audio_.start)
                   + rate_
                         * (song_.seconds_at(tick)
                            - song_.seconds_at(static_cast<double>(clip_.position)));
        }
        double place = static_cast<double>(path_.start) + on;
        if (path_.loops && place >= static_cast<double>(path_.loop_end)) {
            place = static_cast<double>(path_.loop_begin)
                    + std::fmod(place - static_cast<double>(path_.loop_end),
                                static_cast<double>(path_.loop_end - path_.loop_begin));
        }
        return map_->frame_at(place, hint_);
    }

    // Adds the ticks at which its speed changes, or it jumps.
    void add_bends(const TickSpan& within, std::vector<Tick>& bends) const
    {
        const auto add = [&](Tick tick) {
            if (tick > within.from && tick < within.to) {
                bends.push_back(tick);
            }
        };
        if (!map_) {
            for (const TempoChange& change : song_.tempos()) {
                add(change.tick);
            }
            return;
        }
        for_each_pass(path_.start, path_.loops, path_.loop_begin, path_.loop_end,
                      within.to - clip_.position, [&](Tick place, Tick at, Tick length) {
                          add(clip_.position + at);
                          for (const Anchor& anchor : audio_.anchors) {
                              if (anchor.tick > place && anchor.tick < place + length) {
                                  add(clip_.position + at + anchor.tick - place);
                              }
                          }
                      });
    }

private:
    const TimelineClip& clip_;
    const AudioClip& audio_;
    const TempoMap& song_;
    double rate_;
    ClipPath path_{};
    std::optional<AnchorMap> map_{};
    std::size_t hint_ = 0;
};

std::vector<TickSpan> same_sound_in(const TimelineClip& a, const TimelineClip& b,
                                    const TickSpan& both, const TempoMap& song)
{
    const AudioClip& of_a = *a.clip.audio();
    const AudioClip& of_b = *b.clip.audio();
    if (of_a.reversed != of_b.reversed
        || of_a.file.lexically_normal() != of_b.file.lexically_normal()) {
        return {};
    }
    InFile in_a(a, song);
    InFile in_b(b, song);
    std::vector<Tick> bends{both.from, both.to};
    in_a.add_bends(both, bends);
    in_b.add_bends(both, bends);
    std::ranges::sort(bends);
    const auto [last, end] = std::ranges::unique(bends);
    bends.erase(last, end);
    const double near = same_sound * rate_of_file(of_a);
    std::vector<TickSpan> same;
    for (std::size_t n = 0; n + 1 < bends.size(); ++n) {
        // Both are straight from one to the next, and so is how far they are apart, which two
        // places within say. At another speed they are together for a part of it at most.
        const auto from = static_cast<double>(bends[n]);
        const double lasts = static_cast<double>(bends[n + 1]) - from;
        const auto apart = [&](double at) {
            const double tick = from + at * lasts;
            return in_a.frame_at(tick) - in_b.frame_at(tick);
        };
        const double early = apart(0.25);
        const double drifts = 2.0 * (apart(0.75) - early); // over all of it
        const double first = early - 0.25 * drifts;
        double begins = 0.0;
        double ends = 1.0;
        if (std::abs(drifts) < 1.0e-3) {
            if (std::abs(early) > near) {
                continue;
            }
        } else {
            const auto [one, other] =
                std::minmax({(-near - first) / drifts, (near - first) / drifts});
            begins = std::max(begins, one);
            ends = std::min(ends, other);
            if (begins >= ends) {
                continue;
            }
        }
        append(same, {.from = bends[n] + static_cast<Tick>(std::ceil(begins * lasts)),
                      .to = bends[n] + static_cast<Tick>(std::ceil(ends * lasts))});
    }
    return same;
}

struct Heard {
    Tick from = 0;
    Tick to = 0;
    int pitch = 0;
    int velocity = 0;
    friend auto operator<=>(const Heard&, const Heard&) = default;
};

// The notes that begin in there. One that began before is not heard from there on (TLN-7).
std::vector<Heard> notes_in(const TimelineClip& clip, const TickSpan& span, const TempoMap& song)
{
    std::vector<Heard> notes;
    for_each_note(clip, song, span.to - clip.position,
                  [&](const MidiNote& note, Tick from, Tick to) {
                      if (from >= span.from && !note.off) {
                          notes.push_back(
                              {.from = from, .to = to, .pitch = note.pitch, .velocity = note.velocity});
                      }
                  });
    std::ranges::sort(notes);
    return notes;
}

std::vector<TickSpan> same_notes_in(const TimelineClip& a, const TimelineClip& b,
                                    const TickSpan& both, const TempoMap& song)
{
    const std::vector<Heard> of_a = notes_in(a, both, song);
    const std::vector<Heard> of_b = notes_in(b, both, song);
    if (of_a.empty() && of_b.empty()) {
        return {both};
    }
    std::vector<Heard> shared;
    std::ranges::set_intersection(of_a, of_b, std::back_inserter(shared));
    std::vector<Heard> others;
    std::ranges::set_symmetric_difference(of_a, of_b, std::back_inserter(others));
    std::vector<TickSpan> same;
    const auto add = [&](Tick from, Tick to) {
        if (std::ranges::any_of(shared, [&](const Heard& note) {
                return note.from < to && note.to > from;
            })) {
            append(same, {.from = from, .to = to});
        }
    };
    Tick reached = both.from;
    for (const Heard& note : others) {
        if (note.from > reached) {
            add(reached, note.from);
        }
        reached = std::max(reached, note.to);
    }
    if (reached < both.to) {
        add(reached, both.to);
    }
    return same;
}

// Of `b` no more than up to there.
std::vector<TickSpan> same_until(const TimelineClip& a, const TimelineClip& b, Tick until,
                                 const TempoMap& song)
{
    const TickSpan both{.from = std::max(a.position, b.position),
                        .to = std::min({a.end(song), b.end(song), until})};
    if (both.from >= both.to || a.clip.is_midi() != b.clip.is_midi()) {
        return {};
    }
    return a.clip.is_midi() ? same_notes_in(a, b, both, song) : same_sound_in(a, b, both, song);
}

} // namespace

std::vector<TickSpan> same_in(const TimelineClip& a, const TimelineClip& b, const TempoMap& song)
{
    return same_until(a, b, b.end(song), song);
}

std::vector<TickSpan> parts_in_use(const Track& track, const TimelineClip& take,
                                   const TempoMap& song)
{
    std::vector<TickSpan> used;
    for (std::size_t n = 0; n < track.timeline.size(); ++n) {
        const TimelineClip& clip = track.timeline[n];
        if (!clip.clip->active) {
            continue;
        }
        // One that runs into the next is heard up to it (TLN-5).
        const Tick until =
            n + 1 < track.timeline.size() ? track.timeline[n + 1].position : clip.end(song);
        for (const TickSpan& span : same_until(take, clip, until, song)) {
            append(used, span);
        }
    }
    return used;
}

} // namespace evenflow::engine

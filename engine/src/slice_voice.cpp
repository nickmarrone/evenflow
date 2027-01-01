// SPDX-License-Identifier: AGPL-3.0-or-later

#include "slice_voice.hpp"

#include "high_quality_voice.hpp"
#include "note_odds.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::engine {
namespace {

constexpr double longest_fade = 0.004;  // seconds (AUD-63)
constexpr double longest_fill = 0.120;  // seconds of a slice's end that go back and forth
constexpr double before_the_end = 0.002; // seconds: what is there may belong to the next hit

// A slice as it plays: from its first frame, `length` frames of the audio.
struct Slice {
    double frame = 0.0;
    double length = 0.0;
    double tick = 0.0;
    double end_tick = 0.0; // where the next one begins
    // The frame the next one begins with, if one follows.
    std::optional<double> next{};
    std::size_t follows = 0; // the next one
};

// `amount`: the Project's of groove.
Slice slice_at(const StretchPlan& plan, std::size_t n, double amount) noexcept EVENFLOW_REALTIME
{
    const SlicePlan& slices = *plan.slices;
    const SliceStart& start = slices.starts[n];
    const SliceStart& end = slices.starts[n + 1];
    Slice slice{.frame = start.frame,
                .length = std::max(end.frame - start.frame, 0.0),
                .tick = start.at(amount),
                .end_tick = end.at(amount),
                .follows = n + 1};
    if (plan.loop && n + 1 == slices.loop_end) {
        slice.follows = slices.loop_first;
    }
    if (slice.follows + 1 < slices.starts.size()) {
        slice.next = slices.starts[slice.follows].frame;
    }
    return slice;
}

// The slice that has `tick`.
std::size_t find_slice(const SlicePlan& slices, double tick, double amount) noexcept
    EVENFLOW_REALTIME
{
    const auto after = std::ranges::upper_bound(
        slices.starts, tick, {},
        [amount](const SliceStart& each) noexcept EVENFLOW_REALTIME { return each.at(amount); });
    const auto n = std::max<std::ptrdiff_t>(after - slices.starts.begin() - 1, 0);
    return std::min(static_cast<std::size_t>(n), slices.starts.size() - 2);
}

// How a slice sounds past its end: what it goes back and forth over.
struct Fill {
    double end = 0.0;
    double span = 0.0; // frames, at least 1

    [[nodiscard]] double place(double at) const noexcept EVENFLOW_REALTIME
    {
        if (at <= end) {
            return at;
        }
        const double into = std::fmod(at - end, 2.0 * span);
        return end - (into <= span ? into : 2.0 * span - into);
    }
};
Fill fill_of(const Slice& slice, double rate) noexcept EVENFLOW_REALTIME
{
    const double end = std::max(
        std::round(slice.length - std::min(before_the_end * rate, slice.length / 8.0)), 0.0);
    return {.end = end, .span = std::max(std::floor(std::min(longest_fill * rate, end / 2.0)), 1.0)};
}

// The frames since a slice began of a voice at `tick`, at its speed of now: whole ones, as it
// begins on the first sample at or after its position (AUD-62).
double frames_since(const Slice& slice, double tick, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    return ticks_per_frame > 0.0
               ? std::max(std::floor((tick - slice.tick) / ticks_per_frame + 1.0e-6), 0.0)
               : 0.0;
}

// Moves the cuts between the first, the last and those of the loop, which stay, so that at any
// amount they come in the order they had, each at least `least` after the one before.
void move_cuts(SlicePlan& plan, bool loops, const Groove& groove, const GrooveUse& use,
               Tick begins, double start_tick, double least)
{
    std::vector<SliceStart>& starts = plan.starts;
    const auto stays = [&](std::size_t n) {
        return n == 0 || n + 1 == starts.size() || (loops && n == plan.loop_first)
               || (loops && std::abs(starts[n].tick - start_tick) < least);
    };
    for (std::size_t n = 1; n < starts.size(); ++n) {
        if (stays(n)) {
            continue;
        }
        std::size_t fixed = n + 1;
        while (!stays(fixed)) {
            ++fixed;
        }
        const double low = starts[n - 1].at(groove_most_amount) + least;
        const double high =
            starts[fixed].tick - least * static_cast<double>(fixed - n);
        const double to = std::clamp(
            starts[n].tick
                + groove_most_amount * cut_moved(groove, use, starts[n].tick, begins),
            low, std::max(low, high));
        starts[n].moved = (to - starts[n].tick) / groove_most_amount;
        plan.grooved = plan.grooved || starts[n].moved != 0.0;
    }
}

} // namespace

SlicePlan slice(const AudioClip& clip, const StretchPlan& plan, double frame_scale,
                std::size_t frames, double rate, const Groove* groove, Tick groove_begins)
{
    SlicePlan made{.starts = {},
                   .length = clip.slices.length,
                   .fill = clip.slices.fill,
                   .fade = std::floor(longest_fade * rate)};
    // A loop may begin before the clip does, and end after its end.
    const double first = plan.loop ? std::min(plan.start_tick, plan.loop_start_tick)
                                   : plan.start_tick;
    const double last = plan.loop ? plan.loop_end_tick : plan.end_tick;
    const double size = static_cast<double>(frames);
    std::size_t hint = 0;
    const auto frame_at = [&](double tick) {
        return std::clamp(std::round(plan.map.frame_at(tick, hint)), 0.0, size);
    };
    const auto add = [&](double tick) {
        made.starts.push_back({.tick = tick, .frame = frame_at(tick)});
    };
    add(first);
    if (clip.slices.cut_at == CutAt::transients) {
        for (const std::size_t hit : transients_of(clip)) {
            const double frame = std::round(static_cast<double>(hit) * frame_scale);
            if (const double tick = plan.map.tick_at(frame); tick >= first && tick < last) {
                made.starts.push_back({.tick = tick, .frame = frame});
            }
        }
    } else {
        const auto step = static_cast<double>(ticks_of(clip.slices.cut_at));
        for (double tick = std::floor(first / step + 1.0) * step; tick < last; tick += step) {
            add(tick);
        }
    }
    if (plan.loop) {
        add(plan.loop_start_tick);
        add(plan.start_tick);
    }
    std::ranges::stable_sort(made.starts, {}, &SliceStart::tick);
    // Nearer than half a frame it is the same one: of a hit and an edge, either.
    const double same = 0.5 / plan.map.frames_per_tick_at(first, hint);
    const auto [from, to] = std::ranges::unique(
        made.starts, [same](const SliceStart& a, const SliceStart& b) {
            return b.tick - a.tick <= same;
        });
    made.starts.erase(from, to);
    while (made.starts.size() > 1 && last - made.starts.back().tick <= same) {
        made.starts.pop_back();
    }
    made.starts.front().tick = std::min(made.starts.front().tick, first);
    add(last);
    if (plan.loop) {
        const auto start = std::ranges::find_if(made.starts, [&](const SliceStart& each) {
            return each.tick >= plan.loop_start_tick - same;
        });
        made.loop_first = std::min(static_cast<std::size_t>(start - made.starts.begin()),
                                   made.starts.size() - 2);
        made.loop_end = made.starts.size() - 1;
    }
    if (groove != nullptr && clip.groove) {
        move_cuts(made, plan.loop, *groove, *clip.groove, groove_begins, plan.start_tick, same);
    }
    return made;
}

void render_slices(Voice& voice, double* left, double* right, std::size_t frames,
                   std::size_t fade_frames, const Pace& pace) noexcept EVENFLOW_REALTIME
{
    const double ticks_per_frame = pace.now();
    const StretchPlan& plan = *voice.plan;
    const SlicePlan& slices = *plan.slices;
    const AudioData& audio = *voice.audio;
    const double rate = audio.sample_rate();
    const float* const source_left = audio.channel(0).data();
    const float* const source_right = audio.channel(audio.channel_count() - 1).data();
    const auto size = voice.reads_nothing ? 0 : static_cast<std::ptrdiff_t>(audio.frames());
    const std::size_t count = voice.fade_length != 0 ? std::min(frames, voice.fade_left) : frames;
    // With its cuts moved it is not its file any more.
    const bool own_pitch = plan.pitch_scale == 1.0 && slices.length >= 1.0 && !slices.grooved;
    const auto at_its_speed = [&](double tick) noexcept EVENFLOW_REALTIME {
        return own_pitch
               && at_own_speed(ticks_per_frame,
                               plan.map.own_frames_per_tick_at(tick, voice.anchor_hint));
    };

    if (voice.rate == 0.0) { // the first render
        voice.start_direct(at_its_speed(voice.tick),
                           plan.map.own_frame_at(voice.tick, voice.anchor_hint), fade_frames);
    }
    if (voice.rate != ticks_per_frame) {
        voice.tick += static_cast<double>(voice.elapsed) * voice.rate;
        voice.elapsed = 0;
        voice.rate = ticks_per_frame;
    }
    if (!voice.in_slice) {
        voice.groove = pace.groove();
        voice.slice = find_slice(slices, voice.tick, voice.groove);
        voice.since_slice =
            frames_since(slice_at(plan, voice.slice, voice.groove), voice.tick, ticks_per_frame);
        voice.in_slice = true;
    }
    Slice slice = slice_at(plan, voice.slice, voice.groove);
    Fill fill = fill_of(slice, rate);
    double at = 0.0; // the frame that sounds
    bool finished = false;
    for (std::size_t n = 0; n < count; ++n, ++voice.elapsed) {
        double tick = voice.tick + static_cast<double>(voice.elapsed) * voice.rate;
        if (plan.loop && tick >= plan.loop_end_tick) {
            tick = plan.loop_start_tick
                   + std::fmod(tick - plan.loop_start_tick,
                               plan.loop_end_tick - plan.loop_start_tick);
            voice.tick = tick;
            voice.elapsed = 0;
            voice.slice = slices.loop_first;
            voice.groove = pace.groove();
            voice.since_slice = 0.0;
            slice = slice_at(plan, voice.slice, voice.groove);
            fill = fill_of(slice, rate);
        } else if (!plan.loop && tick >= plan.end_tick) {
            finished = true;
            break;
        }
        while (tick >= slice.end_tick && voice.slice + 2 < slices.starts.size()) {
            ++voice.slice;
            // A slice keeps the amount it began with, so that its end does not jump.
            voice.groove = pace.groove();
            voice.since_slice = 0.0;
            slice = slice_at(plan, voice.slice, voice.groove);
            fill = fill_of(slice, rate);
        }

        // Frames of the output until the next slice.
        const double to_next = std::ceil((slice.end_tick - tick) / ticks_per_frame - 1.0e-6);
        const double since = voice.since_slice;
        const double fade = std::min(slices.fade, std::floor((since + to_next) / 2.0));
        const double plays = since * plan.pitch_scale;
        double own = slice.frame + plays;
        double own_gain = 1.0;
        // Whether it is over before the next one begins (AUD-63).
        if ((since + to_next) * plan.pitch_scale > slice.length + 1.0) {
            if (!slices.fill) {
                const double left_of_it = (slice.length - plays) / plan.pitch_scale;
                own_gain = std::clamp(left_of_it / std::max(slices.fade, 1.0), 0.0, 1.0);
            } else if (plays > fill.end) {
                own = slice.frame + fill.place(plays);
                own_gain = to_next / (to_next + (plays - fill.end) / plan.pitch_scale);
            }
        }
        if (slices.length < 1.0) {
            const double ends = slice.tick + slices.length * (slice.end_tick - slice.tick);
            own_gain *= std::clamp((ends - tick) / ticks_per_frame / std::max(fade, 1.0), 0.0, 1.0);
        }
        // The next slice comes in over the end of this one with what is before it in the audio,
        // so that its hit is whole and nothing steps.
        double coming = 0.0;
        double coming_frame = 0.0;
        if (to_next <= fade && fade > 0.0) {
            coming = (fade + 1.0 - to_next) / (fade + 1.0);
            if (slice.next) {
                coming_frame = *slice.next - to_next * plan.pitch_scale;
            }
        }
        const double stretched_gain = own_gain * (1.0 - coming);
        const double coming_gain = slice.next ? coming : 0.0;

        double read = own;
        const double direct = voice.follow_speed(
            at_its_speed(tick), plan.map.own_frame_at(tick, voice.anchor_hint), fade_frames, read);
        const double gain = voice.next_gain(voice.rate);
        const auto sound = [&](const float* source) noexcept EVENFLOW_REALTIME {
            if (direct == 1.0) {
                return interpolate(source, size, read);
            }
            double sum = stretched_gain * interpolate(source, size, own);
            if (coming_gain > 0.0) {
                sum += coming_gain * interpolate(source, size, coming_frame);
            }
            return direct == 0.0 ? sum
                                 : (1.0 - direct) * sum + direct * interpolate(source, size, read);
        };
        left[n] += gain * sound(source_left);
        right[n] += gain * sound(source_right);
        at = direct == 1.0 ? read : own;
        voice.since_slice += 1.0;
    }
    voice.position = at > 0.0 ? static_cast<std::size_t>(at) : 0;

    if (finished
        || (!plan.loop
            && voice.tick + static_cast<double>(voice.elapsed) * voice.rate >= plan.end_tick)
        || (voice.fade_length != 0 && voice.fade_left == 0)) {
        voice = Voice{};
    }
}

FrameSpans slices_between(const StretchPlan& plan, std::size_t size, const Voice* voice,
                          double from, double to, std::size_t frames,
                          double groove_amount) noexcept EVENFLOW_REALTIME
{
    constexpr double beside = 4.0; // what interpolation takes, and rounding
    const SlicePlan& slices = *plan.slices;
    const double most = static_cast<double>(size);
    const auto span = [most](double first, double end) noexcept EVENFLOW_REALTIME {
        const double low = std::clamp(std::floor(first) - beside, 0.0, most);
        const double high = std::clamp(std::ceil(end) + beside, low, most);
        return FrameSpan{.first = static_cast<std::size_t>(low),
                         .end = static_cast<std::size_t>(high)};
    };
    const double ticks_per_frame =
        frames != 0 ? (to - from) / static_cast<double>(frames) : 0.0;
    const double before = slices.fade * plan.pitch_scale; // that a slice comes in with
    const double fades_for = slices.fade * ticks_per_frame;
    const auto rate = slices.fade / longest_fade;

    const bool known = voice != nullptr && voice->in_slice;
    const std::size_t n = known ? voice->slice : find_slice(slices, from, groove_amount);
    const Slice now = slice_at(plan, n, known ? voice->groove : groove_amount);
    const double since = known ? voice->since_slice : frames_since(now, from, ticks_per_frame);
    const Fill fill = fill_of(now, rate);
    const double plays = since * plan.pitch_scale;
    // At its own speed it plays the file, which is where the slice is but for rounding.
    const double back = fill.end - fill.span;
    const double ends = std::min(plays + static_cast<double>(frames) * plan.pitch_scale,
                                 now.length);
    FrameSpans spans{};
    spans[0] = span(now.frame + (plays + static_cast<double>(frames) * plan.pitch_scale > fill.end
                                     ? std::min(plays, back)
                                     : plays),
                    now.frame + std::max(ends, plays > now.length ? fill.end : 0.0));
    if (to + fades_for < now.end_tick || !now.next) {
        return spans;
    }
    // From there to where it is at `to`.
    const auto up_to = [&](std::size_t first, double tick) noexcept EVENFLOW_REALTIME {
        const std::size_t last = std::max(find_slice(slices, tick, groove_amount), first);
        const Slice slice = slice_at(plan, last, groove_amount);
        const double played = ticks_per_frame > 0.0
                                  ? std::max(tick - slice.tick, 0.0) / ticks_per_frame
                                        * plan.pitch_scale
                                  : 0.0;
        const bool comes = slice.next && tick + fades_for >= slice.end_tick;
        return slice.frame + (comes ? slice.length : std::min(played, slice.length));
    };
    if (!plan.loop || to < plan.loop_end_tick) {
        spans[1] = span(*now.next - before,
                        now.follows > n ? up_to(now.follows, to) : *now.next);
        return spans;
    }
    // What is left before the loop's end, and what is from its start on.
    const double again = std::min(plan.loop_start_tick + (to - plan.loop_end_tick),
                                  std::nextafter(plan.loop_end_tick, 0.0));
    if (now.follows > n) {
        spans[1] = span(*now.next - before, slices.starts[slices.loop_end].frame);
    }
    spans[2] = span(slices.starts[slices.loop_first].frame - before,
                    up_to(slices.loop_first, again));
    return spans;
}

} // namespace evenflow::engine

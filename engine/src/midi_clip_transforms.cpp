// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/midi_clip_transforms.hpp>

#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/note_tools.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <utility>
#include <vector>

namespace evenflow::engine {

namespace {

std::vector<std::size_t> all_of(const std::vector<MidiNote>& notes)
{
    std::vector<std::size_t> all(notes.size());
    std::iota(all.begin(), all.end(), std::size_t{0});
    return all;
}

// What plays and goes round, with nothing said where it is what it would be anyway.
void set_parts(MidiClip& clip, Tick start, Tick end, Tick loop_begin, Tick loop_end)
{
    clip.start = start;
    clip.end.reset();
    clip.loop_start.reset();
    clip.loop_length.reset();
    if (end != clip.length) {
        clip.end = end;
    }
    if (loop_begin != start) {
        clip.loop_start = loop_begin;
    }
    if (loop_end != end) {
        clip.loop_length = loop_end - loop_begin;
    }
}

} // namespace

AutomationPoints reversed_points(const AutomationPoints& points, Tick length)
{
    AutomationPoints turned;
    turned.reserve(points.size() + 1);
    turned.push_back({.tick = length - points.back().tick, .value = points.back().value});
    for (std::size_t n = points.size() - 1; n-- > 0;) {
        const AutomationPoint& point = points[n];
        AutomationPoint& last = turned.back();
        const AutomationPoint there{.tick = length - point.tick, .value = point.value};
        if (there.tick == last.tick) { // a jump, which goes the other way
            const AutomationPoint* const before =
                turned.size() > 1 ? &turned[turned.size() - 2] : nullptr;
            if (before != nullptr
                && (before->tick == there.tick || (before->hold && before->value == last.value))) {
                last.value = there.value; // what was held until here needs no point of its own
            } else {
                turned.push_back(there);
            }
            continue;
        }
        if (!point.hold) {
            last.curve = -point.curve;
        } else if (last.value == point.value) {
            last.hold = true;
        } else { // it jumps where the value that was held began to be another
            AutomationPoint held{.tick = last.tick, .value = point.value, .hold = true};
            if (turned.size() > 1 && turned[turned.size() - 2].tick == held.tick) {
                last = held;
            } else {
                turned.push_back(held);
            }
        }
        turned.push_back(there);
    }
    // What was behind the end: only where it is at tick 0 counts.
    const auto inside = std::ranges::find_if(
        turned, [](const AutomationPoint& point) { return point.tick >= 0; });
    if (inside == turned.end()) {
        turned = {{.tick = 0, .value = turned.back().value}};
    } else if (inside != turned.begin()) {
        if (inside->tick > 0) {
            AutomationPoint& before = *std::prev(inside);
            const double way = before.hold ? 0.0
                                           : static_cast<double>(-before.tick)
                                                 / static_cast<double>(inside->tick - before.tick);
            before.value = std::round(before.value + way * (inside->value - before.value));
            before.tick = 0;
            turned.erase(turned.begin(), std::prev(inside));
        } else {
            turned.erase(turned.begin(), inside);
        }
    }
    return turned;
}

MidiClip reversed_clip(const MidiClip& clip)
{
    MidiClip turned = clip;
    turned.notes = reverse_notes(clip.notes, all_of(clip.notes), 0, clip.length).notes;
    turned.controllers.clear();
    for (const ControllerCurve& curve : clip.controllers) {
        turned.controllers.emplace_back(curve.controller,
                                        reversed_points(curve.points(), clip.length));
    }
    const auto there = [&clip](Tick tick) { return clip.length - tick; };
    const Tick loop_end = std::min(clip.loop_end(), clip.length);
    set_parts(turned, there(clip.region_end()), there(clip.start), there(loop_end),
              there(std::min(clip.loop_begin(), loop_end)));
    return turned;
}

MidiClip stretched_clip(const MidiClip& clip, Tick times, Tick parts)
{
    MidiClip made = clip;
    const auto there = [times, parts](Tick tick) { return tick * times / parts; };
    made.notes = stretch_notes(clip.notes, all_of(clip.notes), 0, times, parts).notes;
    made.length = std::max<Tick>(there(clip.length), 1);
    made.controllers.clear();
    for (const ControllerCurve& curve : clip.controllers) {
        AutomationPoints points;
        for (AutomationPoint point : curve.points()) {
            point.tick = there(point.tick);
            // No more than two are at one tick.
            if (points.size() > 1 && points[points.size() - 2].tick == point.tick) {
                points.back() = point;
            } else {
                points.push_back(point);
            }
        }
        made.controllers.emplace_back(curve.controller, std::move(points));
    }
    set_parts(made, there(clip.start), std::max(there(clip.region_end()), there(clip.start) + 1),
              there(clip.loop_begin()),
              std::max(there(clip.loop_end()), there(clip.loop_begin()) + 1));
    return made;
}

} // namespace evenflow::engine

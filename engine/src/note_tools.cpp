// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/destination_range.hpp>

#include "note_odds.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {

namespace {

// A note as a tool would have it, and where it was.
struct Placed {
    MidiNote note;
    Tick was = 0;
    bool chosen = false;
};

std::vector<Placed> placed(std::span<const MidiNote> notes, std::span<const std::size_t> chosen)
{
    std::vector<Placed> all;
    all.reserve(notes.size());
    for (const MidiNote& note : notes) {
        all.push_back({.note = note, .was = note.start});
    }
    for (const std::size_t index : chosen) {
        if (index >= all.size()) {
            throw std::out_of_range("no such note");
        }
        all[index].chosen = true;
    }
    return all;
}

// The clip's notes of them: in order, no two of one pitch together or overlapping.
ChangedNotes laid_down(std::vector<Placed> all)
{
    // Those with the shortest way come first to where they go.
    std::ranges::stable_sort(all, {}, [](const Placed& each) {
        return std::abs(each.note.start - each.was);
    });
    std::set<std::pair<std::uint8_t, Tick>> taken;
    for (Placed& each : all) {
        const auto free = [&](Tick start) { return !taken.contains({each.note.pitch, start}); };
        if (!free(each.note.start)) {
            each.note.start = each.was;
            while (!free(each.note.start)) {
                ++each.note.start;
            }
        }
        taken.insert({each.note.pitch, each.note.start});
    }
    std::ranges::sort(all, [](const Placed& a, const Placed& b) {
        return note_order(a.note, b.note);
    });
    std::array<Tick, MidiNote::max_pitch + 1U> next{};
    next.fill(-1);
    for (auto each = all.rbegin(); each != all.rend(); ++each) {
        Tick& after = next[each->note.pitch];
        if (after >= 0) {
            each->note.length = std::min(each->note.length, after - each->note.start);
        }
        after = each->note.start;
    }
    ChangedNotes changed;
    changed.notes.reserve(all.size());
    for (const Placed& each : all) {
        changed.notes.push_back(each.note);
        if (each.chosen) {
            changed.chosen.push_back(each.note);
        }
    }
    return changed;
}

} // namespace

Tick nearest_step(Tick tick, const QuantizeNotes& how) noexcept
{
    const Tick pair = 2 * how.step;
    const Tick first = (tick >= 0 ? tick : tick - pair + 1) / pair * pair;
    const std::array<Tick, 3> steps{
        first, first + std::llround(static_cast<double>(pair) * how.swing), first + pair};
    return *std::ranges::min_element(steps, {}, [tick](Tick step) { return std::abs(step - tick); });
}

ChangedNotes quantize_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                            const QuantizeNotes& how, Tick length)
{
    if (how.step <= 0 || !(how.strength >= 0.0 && how.strength <= 1.0)
        || !(how.swing >= 0.5 && how.swing <= 0.75) || !(how.leave >= 0.0 && how.leave <= 0.5)) {
        throw std::invalid_argument("the grid, strength, swing or share is out of its range");
    }
    const double near = how.leave * static_cast<double>(how.step);
    // Where a start or an end goes from `tick`.
    const auto moved = [&](Tick tick, Tick step) {
        const auto way = static_cast<double>(step - tick);
        return std::abs(way) < near ? tick : tick + std::llround(way * how.strength);
    };
    auto all = placed(notes, chosen);
    for (Placed& each : all) {
        if (!each.chosen) {
            continue;
        }
        MidiNote& note = each.note;
        const Tick end = note.end();
        if (how.starts && note.start < length) {
            Tick step = nearest_step(note.start, how);
            // The last step of the clip is before its end.
            for (Tick before = note.start; step >= length && before > 0;) {
                before = std::max<Tick>(before - how.step / 2, 0);
                step = nearest_step(before, how);
            }
            note.start = moved(note.start, step);
        }
        if (how.ends) {
            const Tick least = std::min(note.length, least_note_length);
            Tick step = nearest_step(end, how);
            if (const Tick start = nearest_step(note.start, how); step <= start) {
                step = nearest_step(start + how.step, how); // it lasts until the next one
            }
            Tick to = moved(end, step);
            if (end <= length) {
                to = std::min(to, length);
            }
            note.length = std::max(to - note.start, least);
        }
    }
    return laid_down(std::move(all));
}

ChangedNotes groove_notes(std::span<const MidiNote> notes, const Groove& groove,
                          const GrooveUse& use, Tick begins, Tick from, Tick to, double amount)
{
    auto all = placed(notes, {});
    for (Placed& each : all) {
        MidiNote& note = each.note;
        if (note.start < from || note.start >= to) {
            continue;
        }
        each.chosen = true;
        const Tick at = std::max<Tick>(
            note.start + std::llround(ticks_moved(move_of(note, groove, use, begins), 0, amount)),
            from);
        note.velocity = grooved_velocity(note, groove, use, begins);
        note.start = at < to ? at : note.start;
    }
    return laid_down(std::move(all));
}

ChangedNotes humanize_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                            const HumanizeNotes& how, Tick length, std::uint64_t seed)
{
    if (how.starts < 0 || how.velocities < 0) {
        throw std::invalid_argument("notes are moved by nothing or more");
    }
    std::mt19937_64 random(seed);
    std::uniform_int_distribution<Tick> ways(-how.starts, how.starts);
    std::uniform_int_distribution<int> changes(-how.velocities, how.velocities);
    auto all = placed(notes, chosen);
    for (Placed& each : all) {
        if (!each.chosen) {
            continue;
        }
        MidiNote& note = each.note;
        const Tick last = std::max(length - 1, note.start);
        note.start = std::clamp<Tick>(note.start + ways(random), 0, last);
        note.velocity = static_cast<std::uint8_t>(
            std::clamp(note.velocity + changes(random), int{MidiNote::min_velocity},
                       int{MidiNote::max_velocity}));
    }
    return laid_down(std::move(all));
}

ChangedNotes split_notes_at(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                            Tick tick)
{
    auto all = placed(notes, chosen);
    const std::size_t before = all.size();
    for (std::size_t n = 0; n < before; ++n) {
        const MidiNote note = all[n].note;
        if (all[n].chosen && note.start < tick && note.end() > tick) {
            all[n].note.length = tick - note.start;
            MidiNote rest = note;
            rest.cut_front(tick - note.start);
            all.push_back({.note = rest, .was = tick, .chosen = true});
        }
    }
    return laid_down(std::move(all));
}

ChangedNotes split_notes_into(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                              std::size_t parts)
{
    const auto count = static_cast<Tick>(parts);
    if (count < 1) {
        throw std::invalid_argument("a note is cut into one part or more");
    }
    auto all = placed(notes, chosen);
    const std::size_t before = all.size();
    for (std::size_t n = 0; n < before; ++n) {
        const MidiNote note = all[n].note;
        if (!all[n].chosen || note.length < count) {
            continue;
        }
        const auto from = [&note, count](Tick part) {
            return note.start + note.length / count * part + note.length % count * part / count;
        };
        all[n].note.length = from(1) - note.start;
        for (Tick part = 1; part < count; ++part) {
            MidiNote piece = note;
            piece.cut_front(from(part) - note.start);
            piece.length = from(part + 1) - piece.start;
            all.push_back({.note = piece, .was = piece.start, .chosen = true});
        }
    }
    return laid_down(std::move(all));
}

ChangedNotes join_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                        bool across_gaps)
{
    const auto all = placed(notes, chosen);
    std::vector<Placed> joined;
    joined.reserve(all.size());
    constexpr std::size_t none = static_cast<std::size_t>(-1);
    // Of each pitch the last one before, if it was chosen.
    std::array<std::size_t, MidiNote::max_pitch + 1U> before{};
    before.fill(none);
    for (const Placed& each : all) {
        std::size_t& last = before[each.note.pitch];
        if (each.chosen && last != none
            && (across_gaps || joined[last].note.end() == each.note.start)) {
            MidiNote& whole = joined[last].note;
            whole.curves = whole.curves.followed_by(each.note.curves, each.note.start - whole.start,
                                                    each.note.length);
            whole.length = each.note.end() - whole.start;
            whole.release = each.note.release;
            continue;
        }
        last = each.chosen ? joined.size() : none;
        joined.push_back(each);
    }
    return laid_down(std::move(joined));
}

ChangedNotes switch_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                          bool off)
{
    auto all = placed(notes, chosen);
    for (Placed& each : all) {
        if (each.chosen) {
            each.note.off = off;
        }
    }
    return laid_down(std::move(all));
}

namespace {

template <typename Change>
ChangedNotes with_each(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                       Change&& change)
{
    auto all = placed(notes, chosen);
    for (Placed& each : all) {
        if (each.chosen) {
            change(each.note);
        }
    }
    return laid_down(std::move(all));
}

} // namespace

ChangedNotes clear_expression(std::span<const MidiNote> notes, std::span<const std::size_t> chosen)
{
    return with_each(notes, chosen, [](MidiNote& note) { note.curves = {}; });
}

ChangedNotes thin_expression(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                             double tolerance)
{
    return with_each(notes, chosen, [tolerance](MidiNote& note) {
        for (const NoteExpressionKind kind :
             {NoteExpressionKind::bend, NoteExpressionKind::pressure, NoteExpressionKind::slide}) {
            const AutomationPoints& points = note.curves.points(kind);
            if (points.size() > 2) {
                // Of an octave, for a bend: a hundredth of all it can be is much.
                const DestinationRange range =
                    kind == NoteExpressionKind::bend ? DestinationRange{.min = -12.0, .max = 12.0}
                                                     : DestinationRange{};
                note.curves = note.curves.with(
                    kind, simplified(points, range, tolerance, 0, points.back().tick));
            }
        }
    });
}

ChangedNotes set_chance(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                        int chance)
{
    return with_each(notes, chosen, [chance](MidiNote& note) {
        note.chance =
            static_cast<std::uint8_t>(std::clamp<int>(chance, 0, MidiNote::max_chance));
    });
}

ChangedNotes set_velocity_spread(std::span<const MidiNote> notes,
                                 std::span<const std::size_t> chosen, int spread)
{
    return with_each(notes, chosen, [spread](MidiNote& note) {
        note.velocity_spread =
            static_cast<std::uint8_t>(std::clamp<int>(spread, 0, MidiNote::max_velocity));
    });
}

ChangedNotes set_repeats(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                         int repeats)
{
    return with_each(notes, chosen, [repeats](MidiNote& note) {
        note.repeats =
            static_cast<std::uint8_t>(std::clamp<int>(repeats, 1, MidiNote::max_repeats));
    });
}

namespace {

// Groups that none of these notes is in, one after the other.
class FreeGroups {
public:
    explicit FreeGroups(std::span<const MidiNote> notes)
    {
        for (const MidiNote& note : notes) {
            taken_.insert(note.group);
        }
    }
    [[nodiscard]] std::uint16_t take()
    {
        for (std::uint16_t group = 1; group != 0; ++group) {
            if (taken_.insert(group).second) {
                return group;
            }
        }
        throw std::length_error("a clip has no more groups of notes");
    }

private:
    std::set<std::uint16_t> taken_;
};

} // namespace

ChangedNotes group_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                         bool together)
{
    const std::uint16_t group = together ? FreeGroups(notes).take() : std::uint16_t{0};
    return with_each(notes, chosen, [group](MidiNote& note) { note.group = group; });
}

ChangedNotes put_notes(std::span<const MidiNote> notes, std::span<const MidiNote> others, Tick at,
                       Tick length)
{
    ChangedNotes changed{.notes = {notes.begin(), notes.end()}, .chosen = {}};
    if (others.empty()) {
        return changed;
    }
    const Tick by = at - std::ranges::min(others, {}, &MidiNote::start).start;
    FreeGroups free(notes);
    std::map<std::uint16_t, std::uint16_t> groups{{0, 0}};
    for (MidiNote note : others) {
        note.start += by;
        if (note.start >= length) {
            continue;
        }
        note.length = std::min(note.length, length - note.start);
        if (!groups.contains(note.group)) {
            groups.emplace(note.group, free.take());
        }
        note.group = groups.at(note.group);
        add_note(changed.notes, note);
        changed.chosen.push_back(note);
    }
    return changed;
}

// ---- Transforms -------------------------------------------------------------------------

namespace {

// With another pitch for each of them.
template <typename Pitch>
ChangedNotes repitched(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                       Pitch&& pitch_of)
{
    std::vector<NotePlacement> placements;
    placements.reserve(chosen.size());
    std::set<std::pair<std::uint8_t, Tick>> there;
    for (const std::size_t index : chosen) {
        if (index >= notes.size()) {
            throw std::out_of_range("no such note");
        }
        MidiNote note = notes[index];
        const std::optional<int> pitch = pitch_of(note.pitch);
        if (!pitch || *pitch < 0 || *pitch > MidiNote::max_pitch) {
            throw std::out_of_range("a note would leave the pitches there are");
        }
        note.pitch = static_cast<std::uint8_t>(*pitch);
        placements.push_back({.index = index, .note = note});
        there.insert({note.pitch, note.start});
    }
    ChangedNotes changed{.notes = {notes.begin(), notes.end()}, .chosen = {}};
    place_notes(changed.notes, placements, false);
    std::ranges::copy_if(changed.notes, std::back_inserter(changed.chosen),
                         [&there](const MidiNote& note) {
                             return there.contains({note.pitch, note.start});
                         });
    return changed;
}

template <typename Change>
ChangedNotes each_changed(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                          Change&& change)
{
    auto all = placed(notes, chosen);
    for (Placed& each : all) {
        if (each.chosen) {
            change(each.note);
        }
    }
    return laid_down(std::move(all));
}

std::uint8_t as_velocity(double value) noexcept
{
    return static_cast<std::uint8_t>(
        std::lround(std::clamp<double>(value, MidiNote::min_velocity, MidiNote::max_velocity)));
}

} // namespace

ChangedNotes transpose_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                             int semitones)
{
    return repitched(notes, chosen,
                     [semitones](int pitch) { return std::optional(pitch + semitones); });
}

ChangedNotes transpose_notes_in(const Scale& scale, std::span<const MidiNote> notes,
                                std::span<const std::size_t> chosen, int steps)
{
    return repitched(notes, chosen, [&](std::uint8_t pitch) -> std::optional<int> {
        return moved_in(scale, pitch, steps);
    });
}

ChangedNotes invert_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                          int low, int high)
{
    return repitched(notes, chosen,
                     [low, high](int pitch) { return std::optional(low + high - pitch); });
}

ChangedNotes fit_notes(const Scale& scale, std::span<const MidiNote> notes,
                       std::span<const std::size_t> chosen)
{
    return repitched(notes, chosen, [&scale](std::uint8_t pitch) {
        return std::optional<int>(nearest_in(scale, pitch));
    });
}

ChangedNotes reverse_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                           Tick from, Tick to)
{
    return each_changed(notes, chosen, [from, to](MidiNote& note) {
        if (note.start < from || note.start >= to) {
            return;
        }
        const Tick end = std::min(note.end(), to);
        note.length = end - note.start;
        note.curves = note.curves.reversed(note.length);
        note.start = from + to - end;
    });
}

ChangedNotes stretch_notes(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                           Tick from, Tick times, Tick parts)
{
    if (times < 1 || parts < 1) {
        throw std::invalid_argument("time cannot be made nothing or less");
    }
    return each_changed(notes, chosen, [from, times, parts](MidiNote& note) {
        const auto there = [&](Tick tick) { return from + (tick - from) * times / parts; };
        const Tick end = there(note.end());
        note.start = there(note.start);
        note.length = std::max<Tick>(end - note.start, 1);
        note.curves = note.curves.stretched(times, parts);
    });
}

ChangedNotes make_legato(std::span<const MidiNote> notes, std::span<const std::size_t> chosen)
{
    auto all = placed(notes, chosen);
    // From the last one back: where the next of them starts that starts later.
    std::optional<Tick> next;
    std::optional<Tick> later;
    for (auto each = all.rbegin(); each != all.rend(); ++each) {
        if (!each->chosen) {
            continue;
        }
        if (next && each->note.start < *next) {
            later = next;
        }
        next = each->note.start;
        if (later) {
            each->note.length = *later - each->note.start;
        }
    }
    return laid_down(std::move(all));
}

ChangedNotes set_lengths(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                         Tick length)
{
    if (length < 1) {
        throw std::invalid_argument("a note lasts longer than nothing");
    }
    return each_changed(notes, chosen, [length](MidiNote& note) { note.length = length; });
}

ChangedNotes change_velocities(std::span<const MidiNote> notes,
                               std::span<const std::size_t> chosen, double percent, int more)
{
    return each_changed(notes, chosen, [percent, more](MidiNote& note) {
        note.velocity = as_velocity(note.velocity * percent / 100.0 + more);
    });
}

ChangedNotes draw_velocities(std::span<const MidiNote> notes, std::span<const std::size_t> chosen,
                             int first, int last)
{
    const auto all = placed(notes, chosen);
    std::optional<Tick> from;
    Tick to = 0;
    for (const Placed& each : all) {
        if (each.chosen) {
            from = from.value_or(each.note.start);
            to = each.note.start;
        }
    }
    const Tick starts = from.value_or(0);
    return each_changed(notes, chosen, [&](MidiNote& note) {
        const double way = to > starts ? static_cast<double>(note.start - starts)
                                             / static_cast<double>(to - starts)
                                       : 0.0;
        note.velocity = as_velocity(first + way * (last - first));
    });
}

} // namespace evenflow::engine

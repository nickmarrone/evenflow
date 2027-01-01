// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_odds.hpp"

#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <utility>

namespace evenflow::engine {
namespace {

// Spreads what tells two notes or passes apart over all bits.
constexpr std::uint64_t mixed(std::uint64_t value) noexcept
{
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

enum class Question : std::uint64_t { note, group, velocity, time };

constexpr std::uint64_t series_of(Question question, std::uint64_t what) noexcept
{
    return mixed(mixed(static_cast<std::uint64_t>(question)) ^ what);
}

constexpr std::uint64_t name_of(Tick start, std::uint8_t pitch) noexcept
{
    return static_cast<std::uint64_t>(start) * (MidiNote::max_pitch + 1U) + pitch;
}

// From 0 to below 1.
double drawn(std::uint64_t series, std::uint64_t pass) noexcept EVENFLOW_REALTIME
{
    constexpr double below_one = 0x1.fffffffffffffp-1;
    return std::clamp((random_value(series, pass) + 1.0) / 2.0, 0.0, below_one);
}

} // namespace

PlayedNotes played_notes(std::span<const MidiNote> notes, Tick from, Tick to)
{
    const auto competes = [&](const MidiNote& note) {
        return note.group != 0 && !note.off && note.start >= from && note.start < to;
    };
    std::map<std::uint16_t, int> weights;
    for (const MidiNote& note : notes) {
        if (competes(note)) {
            weights[note.group] += note.chance;
        }
    }
    std::map<std::uint16_t, int> given; // of those weights, to the notes before
    std::vector<std::pair<MidiNote, NoteOdds>> all;
    all.reserve(notes.size());
    bool chance = false;
    for (const MidiNote& note : notes) {
        if (note.off) {
            continue;
        }
        NoteOdds odds;
        odds.velocity_spread = note.velocity_spread;
        if (competes(note)) {
            const double whole = std::max(weights[note.group], 1);
            int& before = given[note.group];
            odds.series = series_of(Question::group, note.group);
            odds.low = before / whole;
            before += note.chance;
            odds.high = before / whole;
        } else {
            odds.series = series_of(Question::note, name_of(note.start, note.pitch));
            odds.high = static_cast<double>(note.chance) / MidiNote::max_chance;
        }
        chance = chance || odds.low > 0.0 || odds.high < 1.0 || odds.velocity_spread > 0;
        // No repeat is shorter than a tick.
        const Tick repeats = std::min<Tick>(note.repeats, note.length);
        for (Tick n = 0; n < repeats; ++n) {
            MidiNote each = note;
            if (n > 0) { // with its part of the note's curves
                each.cut_front(note.length * n / repeats);
            }
            each.length = note.start + note.length * (n + 1) / repeats - each.start;
            odds.velocity_series = series_of(Question::velocity, name_of(each.start, each.pitch));
            all.emplace_back(each, odds);
        }
    }
    std::ranges::sort(all, note_order, &std::pair<MidiNote, NoteOdds>::first);
    PlayedNotes played;
    played.notes.reserve(all.size());
    std::ranges::transform(all, std::back_inserter(played.notes),
                           &std::pair<MidiNote, NoteOdds>::first);
    if (chance) {
        played.odds.reserve(all.size());
        std::ranges::transform(all, std::back_inserter(played.odds),
                               &std::pair<MidiNote, NoteOdds>::second);
    }
    return played;
}

NoteMove move_of(const MidiNote& note, const Groove& groove, const GrooveUse& use,
                 Tick begins) noexcept
{
    const double ticks = groove_move(groove, use, note.start - begins, 0.0).ticks;
    return {.ticks = ticks,
            .random = groove_move(groove, use, note.start - begins, 1.0).ticks - ticks,
            .series = series_of(Question::time, name_of(note.start, note.pitch))};
}

std::vector<NoteMove> grooved(PlayedNotes& played, const Groove& groove, const GrooveUse& use,
                              Tick begins)
{
    std::vector<NoteMove> moves;
    moves.reserve(played.notes.size());
    for (MidiNote& note : played.notes) {
        moves.push_back(move_of(note, groove, use, begins));
        note.velocity = grooved_velocity(note, groove, use, begins);
    }
    return moves;
}

double cut_moved(const Groove& groove, const GrooveUse& use, double tick, Tick begins) noexcept
{
    const Tick at = std::llround(tick);
    return groove_move(groove, use, at - begins,
                       2.0 * drawn(series_of(Question::time, name_of(at, 0)), 0) - 1.0)
        .ticks;
}

Tick reach_of(std::span<const NoteMove> moves) noexcept
{
    double most = 0.0;
    for (const NoteMove& move : moves) {
        most = std::max(most, std::abs(move.ticks) + move.random);
    }
    return static_cast<Tick>(std::ceil(most * groove_most_amount));
}

double ticks_moved(const NoteMove& move, std::uint64_t pass, double amount) noexcept
    EVENFLOW_REALTIME
{
    double ticks = move.ticks;
    if (move.random > 0.0) {
        ticks += move.random * (2.0 * drawn(move.series, pass) - 1.0);
    }
    return ticks * amount;
}

std::uint64_t ClipPass::place() const noexcept EVENFLOW_REALTIME
{
    return mixed(mixed(mixed(clip) ^ static_cast<std::uint64_t>(began)) ^ jumps);
}

bool plays(const NoteOdds& odds, std::uint64_t pass) noexcept EVENFLOW_REALTIME
{
    const double at = drawn(odds.series, pass);
    return at >= odds.low && at < odds.high;
}

int velocity_drawn(const NoteOdds& odds, std::uint64_t pass) noexcept EVENFLOW_REALTIME
{
    return odds.velocity_spread == 0
               ? 0
               : static_cast<int>(drawn(odds.velocity_series, pass) * (odds.velocity_spread + 1));
}

} // namespace evenflow::engine

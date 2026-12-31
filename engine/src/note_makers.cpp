// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/note_makers.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <random>
#include <stdexcept>

namespace evenflow::engine {
namespace {

void require(bool possible, const char* what)
{
    if (!possible) {
        throw std::invalid_argument(what);
    }
}

void require_grid(Tick step, Tick from, Tick to, std::uint8_t velocity)
{
    require(step > 0 && from >= 0 && from < to, "notes are made on a grid, within some time");
    require(velocity >= MidiNote::min_velocity && velocity <= MidiNote::max_velocity,
            "a velocity is from 1 to 127");
}

// Calls `at(n, start, length)` for each step from `from` up to `to`.
template <typename At>
void for_each_step(Tick step, Tick from, Tick to, At&& at)
{
    int n = 0;
    for (Tick start = from; start < to; start += step, ++n) {
        at(n, start, std::min(step, to - start));
    }
}

} // namespace

std::vector<MidiNote> make_rhythm(const MakeRhythm& how, Tick from, Tick to)
{
    require_grid(how.step, from, to, how.velocity);
    require(how.pitch <= MidiNote::max_pitch, "a pitch is from 0 to 127");
    require(how.steps >= 1 && how.steps <= MakeRhythm::most_steps && how.hits >= 0
                && how.hits <= how.steps,
            "a rhythm has up to 64 steps, and no more hits than steps");
    std::vector<MidiNote> made;
    for_each_step(how.step, from, to, [&](int n, Tick start, Tick length) {
        const int at = (((n - how.offset) % how.steps) + how.steps) % how.steps;
        // The hits fall where so many shares of a whole have come together.
        if (at * how.hits % how.steps < how.hits) {
            made.push_back({.pitch = how.pitch,
                            .start = start,
                            .length = length,
                            .velocity = how.velocity});
        }
    });
    return made;
}

std::vector<MidiNote> make_line(const MakeLine& how, const Scale& scale, Tick from, Tick to,
                                std::uint64_t seed)
{
    require_grid(how.step, from, to, how.velocity);
    require(scale.valid() && how.low <= how.high && how.high <= MidiNote::max_pitch
                && how.leap >= 1 && how.rests >= 0 && how.rests <= 100,
            "a line goes from a lower to a higher pitch of a scale");
    std::vector<std::uint8_t> pitches;
    for (int pitch = how.low; pitch <= how.high; ++pitch) {
        if (scale.has(pitch)) {
            pitches.push_back(static_cast<std::uint8_t>(pitch));
        }
    }
    require(!pitches.empty(), "the scale has no pitch there");
    const int last = static_cast<int>(pitches.size()) - 1;
    std::mt19937_64 random(seed);
    const auto drawn = [&random](int least, int most) {
        return std::uniform_int_distribution<int>(least, most)(random);
    };
    int at = drawn(0, last);
    std::vector<MidiNote> made;
    for_each_step(how.step, from, to, [&](int n, Tick start, Tick length) {
        if (n > 0) {
            // It turns round at the ends.
            at = drawn(std::max(at - how.leap, 0), std::min(at + how.leap, last));
        }
        if (drawn(1, 100) > how.rests) {
            made.push_back({.pitch = pitches[static_cast<std::size_t>(at)],
                            .start = start,
                            .length = length,
                            .velocity = how.velocity});
        }
    });
    return made;
}

std::vector<MidiNote> make_chords(const MakeChords& how, const Scale& scale, Tick from, Tick to)
{
    require_grid(how.step, from, to, how.velocity);
    require(scale.valid() && !how.on.empty()
                && std::ranges::all_of(how.on, [](int each) { return each >= 1; })
                && how.voices >= 1 && how.voices <= MakeChords::most_voices
                && how.low <= MidiNote::max_pitch,
            "chords stand on the steps of a scale, from 1");
    // The first pitch of the scale from `low` on that is its root, or stands for it.
    int root = how.low;
    const int lowest = scale.has(scale.root) ? scale.root : nearest_in(scale, scale.root) % 12;
    while (root % Scale::pitches != lowest) {
        ++root;
    }
    std::vector<MidiNote> made;
    for_each_step(how.step, from, to, [&](int n, Tick start, Tick length) {
        const int on = how.on[static_cast<std::size_t>(n) % how.on.size()] - 1;
        for (int voice = 0; voice < how.voices; ++voice) {
            const std::optional<std::uint8_t> pitch =
                root <= MidiNote::max_pitch
                    ? moved_in(scale, static_cast<std::uint8_t>(root), on + 2 * voice)
                    : std::nullopt;
            if (!pitch) {
                throw std::out_of_range("a chord would leave the pitches there are");
            }
            made.push_back(
                {.pitch = *pitch, .start = start, .length = length, .velocity = how.velocity});
        }
    });
    return made;
}

ChangedNotes with_made(std::span<const MidiNote> notes, std::span<const MidiNote> made)
{
    ChangedNotes changed{.notes = {notes.begin(), notes.end()},
                         .chosen = {made.begin(), made.end()}};
    for (const MidiNote& note : made) {
        add_note(changed.notes, note);
    }
    return changed;
}

} // namespace evenflow::engine

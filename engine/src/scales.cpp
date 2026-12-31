// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/scales.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <initializer_list>

namespace evenflow::engine {

namespace {

constexpr std::uint16_t of(std::initializer_list<int> semitones)
{
    unsigned steps = 0;
    for (const int above : semitones) {
        steps |= 1U << above;
    }
    return static_cast<std::uint16_t>(steps);
}

constexpr std::array scales{
    NamedScale{"Major", of({0, 2, 4, 5, 7, 9, 11})},
    NamedScale{"Minor", of({0, 2, 3, 5, 7, 8, 10})},
    NamedScale{"Harmonic minor", of({0, 2, 3, 5, 7, 8, 11})},
    NamedScale{"Melodic minor", of({0, 2, 3, 5, 7, 9, 11})},
    NamedScale{"Dorian", of({0, 2, 3, 5, 7, 9, 10})},
    NamedScale{"Phrygian", of({0, 1, 3, 5, 7, 8, 10})},
    NamedScale{"Lydian", of({0, 2, 4, 6, 7, 9, 11})},
    NamedScale{"Mixolydian", of({0, 2, 4, 5, 7, 9, 10})},
    NamedScale{"Locrian", of({0, 1, 3, 5, 6, 8, 10})},
    NamedScale{"Major pentatonic", of({0, 2, 4, 7, 9})},
    NamedScale{"Minor pentatonic", of({0, 3, 5, 7, 10})},
    NamedScale{"Blues", of({0, 3, 5, 6, 7, 10})},
    NamedScale{"Whole tone", of({0, 2, 4, 6, 8, 10})},
    NamedScale{"Diminished, half step first", of({0, 1, 3, 4, 6, 7, 9, 10})},
    NamedScale{"Diminished, whole step first", of({0, 2, 3, 5, 6, 8, 9, 11})},
    NamedScale{"Phrygian dominant", of({0, 1, 4, 5, 7, 8, 10})},
    NamedScale{"Double harmonic", of({0, 1, 4, 5, 7, 8, 11})},
    NamedScale{"Hungarian minor", of({0, 2, 3, 6, 7, 8, 11})},
    NamedScale{"Chromatic", Scale::all_steps},
};

constexpr std::array<std::string_view, Scale::pitches> roots{
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

constexpr int highest = MidiNote::max_pitch;

} // namespace

std::span<const NamedScale> named_scales() noexcept
{
    return scales;
}

std::string scale_name(const Scale& scale)
{
    const std::string root(roots.at(scale.root));
    const auto named = std::ranges::find(scales, scale.steps, &NamedScale::steps);
    if (named != scales.end()) {
        return root + " " + std::string(named->name);
    }
    const int others = std::popcount(scale.steps) - (scale.has(scale.root) ? 1 : 0);
    return root + " and " + std::to_string(others) + (others == 1 ? " other" : " others");
}

std::uint8_t nearest_in(const Scale& scale, std::uint8_t pitch) noexcept
{
    for (int away = 0; away < Scale::pitches; ++away) {
        for (const int there : {pitch - away, pitch + away}) {
            if (there >= 0 && there <= highest && scale.has(there)) {
                return static_cast<std::uint8_t>(there);
            }
        }
    }
    return pitch; // only for one that is not valid
}

std::optional<std::uint8_t> moved_in(const Scale& scale, std::uint8_t pitch, int steps) noexcept
{
    if (!scale.valid()) {
        return std::nullopt;
    }
    int below = pitch; // which can be under the lowest that there is
    while (!scale.has(below)) {
        --below;
    }
    const int beside = pitch - below;
    const int way = steps < 0 ? -1 : 1;
    int there = below;
    for (int left = steps * way; left > 0; --left) {
        do {
            there += way;
        } while (!scale.has(there));
        if (there < -Scale::pitches || there > highest + Scale::pitches) {
            return std::nullopt;
        }
    }
    there += beside;
    return there >= 0 && there <= highest ? std::optional(static_cast<std::uint8_t>(there))
                                          : std::nullopt;
}

} // namespace evenflow::engine

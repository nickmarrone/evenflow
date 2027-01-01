// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The one table of scales and the names of their roots, for what needs it as the program is
// compiled: named_scales() is for all others.

#include <evenflow/engine/scales.hpp>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace evenflow::engine {

constexpr std::uint16_t scale_steps(std::initializer_list<int> semitones)
{
    unsigned steps = 0;
    for (const int above : semitones) {
        steps |= 1U << above;
    }
    return static_cast<std::uint16_t>(steps);
}

inline constexpr std::array scale_table{
    NamedScale{"Major", scale_steps({0, 2, 4, 5, 7, 9, 11})},
    NamedScale{"Minor", scale_steps({0, 2, 3, 5, 7, 8, 10})},
    NamedScale{"Harmonic minor", scale_steps({0, 2, 3, 5, 7, 8, 11})},
    NamedScale{"Melodic minor", scale_steps({0, 2, 3, 5, 7, 9, 11})},
    NamedScale{"Dorian", scale_steps({0, 2, 3, 5, 7, 9, 10})},
    NamedScale{"Phrygian", scale_steps({0, 1, 3, 5, 7, 8, 10})},
    NamedScale{"Lydian", scale_steps({0, 2, 4, 6, 7, 9, 11})},
    NamedScale{"Mixolydian", scale_steps({0, 2, 4, 5, 7, 9, 10})},
    NamedScale{"Locrian", scale_steps({0, 1, 3, 5, 6, 8, 10})},
    NamedScale{"Major pentatonic", scale_steps({0, 2, 4, 7, 9})},
    NamedScale{"Minor pentatonic", scale_steps({0, 3, 5, 7, 10})},
    NamedScale{"Blues", scale_steps({0, 3, 5, 6, 7, 10})},
    NamedScale{"Whole tone", scale_steps({0, 2, 4, 6, 8, 10})},
    NamedScale{"Diminished, half step first", scale_steps({0, 1, 3, 4, 6, 7, 9, 10})},
    NamedScale{"Diminished, whole step first", scale_steps({0, 2, 3, 5, 6, 8, 9, 11})},
    NamedScale{"Phrygian dominant", scale_steps({0, 1, 4, 5, 7, 8, 10})},
    NamedScale{"Double harmonic", scale_steps({0, 1, 4, 5, 7, 8, 11})},
    NamedScale{"Hungarian minor", scale_steps({0, 2, 3, 6, 7, 8, 11})},
    NamedScale{"Chromatic", Scale::all_steps},
};

inline constexpr std::array<std::string_view, Scale::pitches> scale_roots{
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

} // namespace evenflow::engine

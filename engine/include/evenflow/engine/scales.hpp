// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_note.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace evenflow::engine {

// Some of the 12 pitches of an octave, from a root up (NOTE-9): one of named_scales(), or the
// user's own choice. It helps to edit, and changes no sound by itself.
struct Scale {
    static constexpr int pitches = 12;
    static constexpr std::uint16_t all_steps = (1U << pitches) - 1;

    std::uint8_t root = 0; // in semitones above C, to 11
    std::uint16_t steps = all_steps; // bit n for the pitch n semitones above the root

    // At least one pitch, and no root or bit beyond the octave.
    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return root < pitches && steps != 0 && steps <= all_steps;
    }
    [[nodiscard]] constexpr bool has(int pitch) const noexcept
    {
        const int above = ((pitch - root) % pitches + pitches) % pitches;
        return ((static_cast<unsigned>(steps) >> above) & 1U) != 0;
    }

    friend constexpr bool operator==(const Scale&, const Scale&) noexcept = default;
};

struct NamedScale {
    std::string_view name;
    std::uint16_t steps = 0;
};
// The one table of them, which the MIDI effects use too.
[[nodiscard]] std::span<const NamedScale> named_scales() noexcept;
// "D Dorian", or "D and 4 others" for the user's own.
[[nodiscard]] std::string scale_name(const Scale& scale);

// The pitch of a valid scale, from 0 to 127, that is nearest to `pitch`: the lower one where
// two are as near.
[[nodiscard]] std::uint8_t nearest_in(const Scale& scale, std::uint8_t pitch) noexcept;
// `pitch` moved by so many steps of the scale. One beside the scale keeps its distance to the
// one below. None if that is no pitch.
[[nodiscard]] std::optional<std::uint8_t> moved_in(const Scale& scale, std::uint8_t pitch,
                                                   int steps) noexcept;

} // namespace evenflow::engine

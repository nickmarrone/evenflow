// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// What single notes have beside their pitch and velocity (MPE-2).
enum class NoteExpressionKind : std::uint8_t {
    bend,     // semitones above its pitch
    pressure, // 0 to 1
    slide,    // 0 to 1
};
inline constexpr std::size_t note_expression_kinds = 3;

// The furthest a note bends either way: what a controller can ask for (MPE-1).
inline constexpr double max_note_bend = 96.0;

// What a note has of it that was given none.
[[nodiscard]] constexpr double neutral(NoteExpressionKind kind) noexcept
{
    return kind == NoteExpressionKind::slide ? 0.5 : 0.0;
}

// What a message in the engine tells it in: a third of a cent, and far less than a step of 128.
[[nodiscard]] constexpr double step_of(NoteExpressionKind kind) noexcept
{
    return kind == NoteExpressionKind::bend ? 1.0 / 320.0 : 1.0 / 16'384.0;
}

// From now on the note that sounds at `pitch` has this value.
struct NoteExpression {
    NoteExpressionKind kind = NoteExpressionKind::bend;
    std::uint8_t pitch = 0;
    double value = 0.0;

    friend constexpr bool operator==(const NoteExpression&, const NoteExpression&) noexcept = default;
};

} // namespace evenflow::engine

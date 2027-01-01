// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/note_expression.hpp>

namespace evenflow::engine {

// What a value of it may be.
[[nodiscard]] constexpr DestinationRange range_of(NoteExpressionKind kind) noexcept
{
    return kind == NoteExpressionKind::bend
               ? DestinationRange{.min = -max_note_bend, .max = max_note_bend, .smoothed = false}
               : DestinationRange{.min = 0.0, .max = 1.0, .smoothed = false};
}

} // namespace evenflow::engine

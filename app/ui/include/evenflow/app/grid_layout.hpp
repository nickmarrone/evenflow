// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <optional>

namespace evenflow::app::grid_layout {

// Heights of the Grid (UI-50), a row per Scene, and how what is in it scrolls. In
// points; none of it needs a window, so it is tested on its own. Across it, see
// grid_columns.hpp.

inline constexpr int overview_y = 6; // the strip of all tracks
inline constexpr int overview_height = 28;
inline constexpr int head_y = 40; // the names of the tracks
inline constexpr int head_height = 30;
inline constexpr int gap = 2;
inline constexpr int slot_height = 24;
inline constexpr int scrollbar_width = 10;

// Where a Scene's row starts under those, and how high all are.
[[nodiscard]] constexpr int row_y(std::size_t scene) noexcept
{
    return gap + static_cast<int>(scene) * (slot_height + gap);
}
[[nodiscard]] constexpr int content_height(std::size_t scenes) noexcept
{
    return gap + static_cast<int>(scenes) * (slot_height + gap);
}

// How far a view `size` wide can be scrolled over content `content` wide: not
// at all if the content fits.
[[nodiscard]] constexpr int max_scroll(int content, int size) noexcept
{
    return content > size ? content - size : 0;
}
[[nodiscard]] constexpr int clamp_scroll(int position, int content, int size) noexcept
{
    const int most = max_scroll(content, size);
    return position < 0 ? 0 : position > most ? most : position;
}

// The scroll position that brings the span [begin, end) into a view of `size`
// from `position`, moving as little as possible (the span is shown from its
// start if it is wider than the view).
[[nodiscard]] constexpr int scroll_to_reveal(int position, int size, int begin, int end) noexcept
{
    if (begin < position || end - begin > size) {
        return begin;
    }
    if (end > position + size) {
        return end - size;
    }
    return position;
}

// The row under `offset` (content pixels), if it is inside one and not in a gap.
[[nodiscard]] constexpr std::optional<std::size_t> row_at(int offset, std::size_t count) noexcept
{
    const int from = offset - gap;
    if (from < 0) {
        return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(from / (slot_height + gap));
    if (index >= count || from % (slot_height + gap) >= slot_height) {
        return std::nullopt;
    }
    return index;
}

// Where over the columns a dragged track is: on a column, or near one of its
// edges (the quarter of it at that side). A gap belongs to the column before it.
enum class ColumnPart { left_edge, middle, right_edge };
struct ColumnPoint {
    std::size_t column = 0;
    ColumnPart part = ColumnPart::middle;

    bool operator==(const ColumnPoint&) const = default;
};
// Where a Scene dragged to `offset` goes: the position of the row nearest it,
// at the ends for an offset outside them. Zero when there are none.
[[nodiscard]] constexpr std::size_t row_drop_index(int offset, std::size_t count) noexcept
{
    if (count == 0 || offset < gap) {
        return 0;
    }
    const auto index = static_cast<std::size_t>((offset - gap) / (slot_height + gap));
    return index >= count ? count - 1 : index;
}

// How fast a view scrolls, in pixels per refresh, while something is dragged
// at `pointer` (view pixels) in a view `size` wide: nothing in the middle,
// faster the nearer the edge, negative towards the start.
[[nodiscard]] constexpr int edge_scroll_step(int pointer, int size) noexcept
{
    constexpr int edge = 28;
    constexpr int fastest = 24;
    if (size <= 2 * edge) {
        return 0;
    }
    if (pointer < edge) {
        const int near = edge - (pointer < 0 ? 0 : pointer);
        return -(1 + near * fastest / edge);
    }
    if (pointer >= size - edge) {
        const int near = pointer - (size - edge);
        return 1 + (near > edge ? edge : near) * fastest / edge;
    }
    return 0;
}

} // namespace evenflow::app::grid_layout

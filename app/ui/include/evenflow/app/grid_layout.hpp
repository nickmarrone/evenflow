// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <optional>

namespace evenflow::app::grid_layout {

// The geometry the Grid and the mixer strips share (UI-1): a column per
// track, `column_width` wide with `gap` between, starting `margin` from the
// left, and a row per Scene. Positions are in pixels in the scrolled content,
// which the views draw with an offset; none of it needs a window, so it is
// tested on its own.

inline constexpr int margin = 8;
inline constexpr int column_width = 170;
inline constexpr int gap = 3;
inline constexpr int slot_height = 30;
inline constexpr int scrollbar_width = 12;
// The pane at the right that does not scroll sideways: the Scene launch
// controls in the Grid, and Main's strip under them. Main and the Scenes stay
// reachable however many tracks there are.
inline constexpr int side_width = margin + column_width + scrollbar_width + 2;

// Where a track's column starts, and how wide the content of `tracks` columns
// is.
[[nodiscard]] constexpr int column_x(std::size_t track) noexcept
{
    return margin + static_cast<int>(track) * (column_width + gap);
}
[[nodiscard]] constexpr int content_width(std::size_t tracks) noexcept
{
    return margin + static_cast<int>(tracks) * (column_width + gap);
}

// The same for a Scene's row.
[[nodiscard]] constexpr int row_y(std::size_t scene) noexcept
{
    return gap + static_cast<int>(scene) * (slot_height + gap);
}
[[nodiscard]] constexpr int content_height(std::size_t scenes) noexcept
{
    return gap + static_cast<int>(scenes) * (slot_height + gap) + margin;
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

// The column or row under `offset` (content pixels), if it is inside one and
// not in a gap or margin.
[[nodiscard]] constexpr std::optional<std::size_t> column_at(int offset, std::size_t count) noexcept
{
    const int from = offset - margin;
    if (from < 0) {
        return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(from / (column_width + gap));
    if (index >= count || from % (column_width + gap) >= column_width) {
        return std::nullopt;
    }
    return index;
}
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
// Nothing after the last column, or without any.
[[nodiscard]] constexpr std::optional<ColumnPoint> column_point(int offset,
                                                                std::size_t count) noexcept
{
    const int from = offset < margin ? 0 : offset - margin;
    const auto column = static_cast<std::size_t>(from / (column_width + gap));
    if (column >= count) {
        return std::nullopt;
    }
    const int within = from % (column_width + gap);
    constexpr int edge = column_width / 4;
    return ColumnPoint{column, within < edge                   ? ColumnPart::left_edge
                               : within >= column_width - edge ? ColumnPart::right_edge
                                                               : ColumnPart::middle};
}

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

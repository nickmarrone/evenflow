// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_columns.hpp>
#include <evenflow/app/grid_layout.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace evenflow::app::grid_layout;

namespace {
constexpr int slot_height = build_sizes.slot_height;
}

TEST_CASE("Rows are laid out one under another and are found by position", "[app][UI-50][UI-3]")
{
    CHECK(row_y(0, slot_height) == gap);
    CHECK(content_height(2, slot_height) == row_y(2, slot_height));
    CHECK(row_at(row_y(2, slot_height) + slot_height - 1, 3, slot_height) == 2);
    CHECK_FALSE(row_at(row_y(2, slot_height) + slot_height, 3, slot_height));
    CHECK_FALSE(row_at(row_y(3, slot_height), 3, slot_height));
}

TEST_CASE("A view scrolls only as far as its content reaches", "[app][UI-50]")
{
    CHECK(max_scroll(500, 800) == 0);
    CHECK(max_scroll(900, 800) == 100);
    CHECK(clamp_scroll(-5, 900, 800) == 0);
    CHECK(clamp_scroll(50, 900, 800) == 50);
    CHECK(clamp_scroll(500, 900, 800) == 100);
    CHECK(clamp_scroll(10, 500, 800) == 0);
}

TEST_CASE("Scrolling to reveal a column moves as little as needed", "[app][UI-50]")
{
    // A view 400 wide, scrolled to 100: it shows 100 to 500.
    CHECK(scroll_to_reveal(100, 400, 200, 370) == 100);   // already in view
    CHECK(scroll_to_reveal(100, 400, 20, 190) == 20);     // off to the left
    CHECK(scroll_to_reveal(100, 400, 450, 620) == 220);   // off to the right
    CHECK(scroll_to_reveal(100, 100, 450, 620) == 450);   // wider than the view
}

TEST_CASE("A dragged Scene goes to the nearest row", "[app][GRID-6]")
{
    CHECK(row_drop_index(row_y(1, slot_height) + 3, 5, slot_height) == 1);
    CHECK(row_drop_index(10000, 5, slot_height) == 4);
    CHECK(row_drop_index(-4, 5, slot_height) == 0);
}

TEST_CASE("Dragging near an edge scrolls that way, faster the nearer", "[app][GRID-6]")
{
    CHECK(edge_scroll_step(300, 600) == 0);
    CHECK(edge_scroll_step(27, 600) < 0);
    CHECK(edge_scroll_step(0, 600) < edge_scroll_step(20, 600));
    CHECK(edge_scroll_step(573, 600) > 0);
    CHECK(edge_scroll_step(1000, 600) >= edge_scroll_step(590, 600));
    CHECK(edge_scroll_step(-50, 600) < 0);
    CHECK(edge_scroll_step(3, 40) == 0); // too small to have edges
}

TEST_CASE("In Perform the Slots and the names of the tracks are large", "[app][UI-100]")
{
    // A name 22 points high and, under it, how far the clip is.
    CHECK(perform_sizes.slot_height >= 22 + 16);
    CHECK(perform_sizes.head_height > build_sizes.head_height);
    CHECK(row_at(row_y(2, perform_sizes.slot_height), 3, perform_sizes.slot_height) == 2);
    const GridPlan build = grid_plan(1400, 2);
    const GridPlan perform = grid_plan(1364, 2, perform_sizes);
    CHECK(perform.column > build.column);
    CHECK(perform.scenes_width > build.scenes_width);
    CHECK(perform.returns_seen == 2);
    CHECK(perform.pinned_width >= perform_sizes.next_change_width);
}

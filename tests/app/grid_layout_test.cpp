// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_layout.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace evenflow::app::grid_layout;

TEST_CASE("Rows are laid out one under another and are found by position", "[app][UI-50][UI-3]")
{
    CHECK(row_y(0) == gap);
    CHECK(content_height(2) == row_y(2));
    CHECK(row_at(row_y(2) + slot_height - 1, 3) == 2);
    CHECK_FALSE(row_at(row_y(2) + slot_height, 3));
    CHECK_FALSE(row_at(row_y(3), 3));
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
    CHECK(row_drop_index(row_y(1) + 3, 5) == 1);
    CHECK(row_drop_index(10000, 5) == 4);
    CHECK(row_drop_index(-4, 5) == 0);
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

// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_columns.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace evenflow::app::grid_layout;

namespace {

// The Grid of a window, with the left panel folded.
constexpr int least_window = 1280 - 40;
constexpr int macbook = 1440 - 40;

} // namespace

TEST_CASE("Returns and Main stand at the right, in at most a third of the width",
          "[app][UI-71]")
{
    for (const int width : {least_window, macbook, 2560 - 244}) {
        for (std::size_t returns = 0; returns < 12; ++returns) {
            CAPTURE(width, returns);
            const GridPlan plan = grid_plan(width, returns);
            CHECK(3 * plan.pinned_width <= width);
            CHECK(plan.returns_seen <= returns);
            CHECK((returns == 0 || plan.returns_seen > 0));
            CHECK(plan.pinned_column >= plan.column);
            // Main's right edge is the window's, and the first Return is in the pane.
            CHECK(plan.pinned_column_x(plan.returns_seen) + plan.pinned_column == width - 6);
            CHECK(plan.pinned_column_x(0) >= plan.pinned_x);
            CHECK(plan.bar_x + 8 <= plan.pinned_x);
            CHECK(plan.tracks_width >= 7 * plan.column);
        }
    }
    CHECK(grid_plan(macbook, 2).returns_seen == 2);
    CHECK(grid_plan(macbook, 6).returns_seen == 4); // as drawn
}

TEST_CASE("The columns of the tracks fill their room, a Group's wider than the others",
          "[app][UI-50][UI-73]")
{
    const GridPlan plan = grid_plan(macbook, 2);
    std::vector<bool> groups(10, false);
    groups[0] = true;
    const TrackColumns ten(groups, plan);
    CHECK(ten.width(0) == ten.width(1) + group_extra_width);
    CHECK(ten.content_width() <= plan.tracks_width + 2 * track_gap);
    CHECK(ten.content_width() > plan.tracks_width - 10);

    // Few are not made much wider than they need to be.
    const TrackColumns two({false, false}, plan);
    CHECK(two.width(0) > plan.column);
    CHECK(two.width(0) < plan.column + 30);

    // Of many, as many as fit are whole.
    const TrackColumns forty(std::vector<bool>(40, false), plan);
    const auto span = forty.in_sight(0, plan.tracks_width + 2 * track_gap);
    REQUIRE(span.has_value());
    CHECK(span->first == 0);
    CHECK(forty.x(span->last) + forty.width(span->last) <= plan.tracks_width + track_gap);
    CHECK(forty.x(span->last + 1) + forty.width(0) > plan.tracks_width);
    CHECK(TrackColumns({}, plan).content_width() == 0);
    CHECK_FALSE(TrackColumns({}, plan).in_sight(0, 500).has_value());
}

TEST_CASE("Columns of different widths are found by position", "[app][UI-50][GRP-2]")
{
    const TrackColumns columns({false, true, false}, grid_plan(macbook, 0));
    const int second = columns.x(1);
    CHECK(columns.x(0) == track_gap); // room for the line around what is selected
    CHECK(columns.at(track_gap) == 0);
    CHECK(columns.at(second) == 1);
    CHECK(columns.at(second + columns.width(1) - 1) == 1);
    CHECK_FALSE(columns.at(second + columns.width(1)).has_value()); // the gap
    CHECK_FALSE(columns.at(1).has_value());
    CHECK_FALSE(columns.at(columns.content_width()).has_value());
    CHECK(columns.x(3) == columns.content_width());

    using Point = std::optional<ColumnPoint>;
    CHECK(columns.point(-20) == Point({0, ColumnPart::left_edge}));
    CHECK(columns.point(second) == Point({1, ColumnPart::left_edge}));
    CHECK(columns.point(second + columns.width(1) / 2) == Point({1, ColumnPart::middle}));
    CHECK(columns.point(columns.x(2) - 1) == Point({1, ColumnPart::right_edge})); // in the gap
    CHECK(columns.point(columns.x(3)) == std::nullopt);
    CHECK(TrackColumns().point(5) == std::nullopt);
}

TEST_CASE("The strip of all tracks has a block for each, however many there are",
          "[app][UI-72]")
{
    CHECK(overview_block_width(1176, 10) == overview_widest);
    CHECK(overview_block_width(1176, 40) * 40 <= 1176.0);
    CHECK(overview_track_at(0, 1176, 40) == 0);
    CHECK(overview_track_at(1175, 1176, 40) == 39);
    CHECK(overview_track_at(130, 1176, 10) == 2);
    CHECK_FALSE(overview_track_at(650, 1176, 10).has_value());
    CHECK_FALSE(overview_track_at(5, 1176, 0).has_value());
}

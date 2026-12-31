// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/strip_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace evenflow::app;
using Kind = StripRow::Kind;

namespace {

constexpr StripContent whole{.sends = 2, .input = true, .tap = true, .macros = 2};

// No two of them share a point, and all are within the strip.
void check_apart(const StripPlaces& places, int width, int height)
{
    std::vector<FrameArea> all{places.level, places.mute, places.solo};
    all.insert(all.end(), places.rows.begin(), places.rows.end());
    for (std::size_t n = 0; n < all.size(); ++n) {
        CAPTURE(n);
        CHECK(all[n].width > 0);
        CHECK(all[n].height > 0);
        CHECK(all[n].x >= 0);
        CHECK(all[n].y >= 0);
        CHECK(all[n].right() <= width);
        CHECK(all[n].bottom() <= height);
        for (std::size_t m = 0; m < n; ++m) {
            CHECK((all[n].right() <= all[m].x || all[m].right() <= all[n].x
                   || all[n].bottom() <= all[m].y || all[m].bottom() <= all[n].y));
        }
    }
}

} // namespace

TEST_CASE("The rows of the strips stand in one order, without those that are hidden",
          "[app][UI-75]")
{
    CHECK(strip_rows(whole, {})
          == std::vector<StripRow>{{Kind::pan}, {Kind::send, 0}, {Kind::send, 1}, {Kind::input},
                                   {Kind::taken_at}, {Kind::output}, {Kind::delay},
                                   {Kind::macro, 0}, {Kind::macro, 1}});
    CHECK(strip_rows(whole, {"sends", "inputs", "macros"})
          == std::vector<StripRow>{{Kind::pan}, {Kind::output}, {Kind::delay}});
    CHECK(strip_rows({}, {"delays"})
          == std::vector<StripRow>{{Kind::pan}, {Kind::output}});
    // The pan is always there.
    CHECK(strip_rows(whole, {"inputs", "outputs", "sends", "delays", "macros"})
          == std::vector<StripRow>{{Kind::pan}});
}

TEST_CASE("Strips with room for fewer than four rows show none", "[app][UI-76]")
{
    constexpr std::size_t rows = 9;
    CHECK(strip_plan(strip_least_height, rows).rows_height == 0);
    CHECK(strip_plan(strip_least_height, rows).level_height > 40);
    const int four = strip_height_for(4);
    CHECK(strip_plan(four - 1, rows).rows_height == 0);
    CHECK(strip_plan(four, rows).rows_height == 4 * strip_row_height);
    // All of them, and no more scrolling, in the height they ask for.
    const StripPlan all = strip_plan(strip_height_for(rows), rows);
    CHECK(all.rows_height == static_cast<int>(rows) * strip_row_height);
    // More room goes to the level.
    CHECK(strip_plan(strip_height_for(rows) + 50, rows).level_height == all.level_height + 50);
    // Where there are fewer to show, these are enough.
    CHECK(strip_plan(strip_height_for(2), 2).rows_height == 2 * strip_row_height);
    CHECK(strip_plan(strip_height_for(2) - 1, 2).rows_height == 0);
    CHECK(strip_plan(strip_height_for(0), 0).rows_height == 0);
    for (int height = strip_least_height; height < 500; ++height) {
        const StripPlan plan = strip_plan(height, rows);
        CAPTURE(height);
        CHECK(plan.level_height + strip_buttons_height + plan.rows_height <= height);
        CHECK(plan.level_height >= strip_plan(strip_least_height, rows).level_height);
    }
}

TEST_CASE("The same parts of a strip stand as a column and as a row", "[app][UI-75][UI-76]")
{
    const auto rows = strip_rows(whole, {});
    const int height = strip_height_for(rows.size());
    const StripPlaces column = strip_as_column(86, strip_plan(height, rows.size()), rows.size());
    REQUIRE(column.rows.size() == rows.size());
    check_apart(column, 86, height);
    for (const FrameArea& row : column.rows) {
        CHECK(row.x == column.level.x);
        CHECK(row.width == column.level.width);
        CHECK(row.y >= column.mute.bottom());
    }

    CHECK(column.arm.width == 0);
    // With a round arm button after Mute and Solo.
    const StripPlaces armed =
        strip_as_column(86, strip_plan(height, rows.size()), rows.size(), true);
    check_apart(armed, 86, height);
    CHECK(armed.arm.width == armed.arm.height);
    CHECK(armed.arm.x > armed.solo.right());
    CHECK(armed.arm.right() == column.solo.right());
    CHECK(armed.mute.width == armed.solo.width);

    // Beside a lane of the Timeline: as many as there is room for, all in one line.
    const StripPlaces row = strip_as_row(1400, 28, rows.size());
    REQUIRE(row.rows.size() == rows.size());
    check_apart(row, 1400, 28);
    for (const FrameArea& part : row.rows) {
        CHECK(part.y == row.mute.y);
        CHECK(part.x >= row.solo.right());
    }
    const StripPlaces narrow = strip_as_row(260, 28, rows.size());
    CHECK(narrow.rows.size() < rows.size());
    check_apart(narrow, 260, 28);
}

TEST_CASE("Cue and the sides of the crossfader stand under Mute and Solo, and do not scroll",
          "[app][UI-160][UI-75]")
{
    constexpr std::size_t rows = 9;
    // They come before the rows, also where there is room for none of these.
    const int least = strip_height_for(0, strip_sides_height);
    CHECK(least == strip_least_height + strip_sides_height);
    const StripPlan small = strip_plan(least, rows, strip_sides_height);
    CHECK(small.rows_height == 0);
    CHECK(small.level_height == strip_plan(strip_least_height, rows).level_height);
    const int whole_height = strip_height_for(rows, strip_sides_height);
    const StripPlan all = strip_plan(whole_height, rows, strip_sides_height);
    CHECK(all.rows_height == static_cast<int>(rows) * strip_row_height);

    for (const bool cue : {false, true}) {
        const StripPlaces places = strip_as_column(98, all, rows, true, cue);
        CHECK(places.side_a.y >= places.mute.bottom());
        CHECK(places.side_a.right() == places.side_b.x);
        CHECK(places.side_b.right() == places.arm.right());
        CHECK(places.side_b.bottom() <= places.rows.front().y);
        CHECK((places.cue.width > 0) == cue);
        if (cue) {
            CHECK(places.cue.x == places.mute.x);
            CHECK(places.cue.right() < places.side_a.x);
        } else {
            CHECK(places.side_a.x == places.mute.x);
        }
        CHECK(places.side_a.width >= 22);
        CHECK(places.rows.front().y == all.rows_y());
    }
    // Hidden, they take nothing.
    CHECK(strip_as_column(98, strip_plan(whole_height, rows), rows).side_a.width == 0);
}

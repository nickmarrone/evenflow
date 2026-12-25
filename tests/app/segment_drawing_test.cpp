// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/segment_drawing.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace evenflow::app;
using namespace evenflow::engine;
using Catch::Matchers::WithinAbs;

namespace {

double half_a_second(const LfoCycle&)
{
    return 0.5;
}

} // namespace

TEST_CASE("The curve of Segments is as wide as it lasts, and none is too narrow",
          "[app][TOOL-35]")
{
    const Segments usual = Segments::usual(); // 0.1 s up, a wait with a glide of 0.2 s, 0.5 s down
    const SegmentDrawing drawing(usual, half_a_second, 502.0, 100.0);
    REQUIRE(drawing.pieces().size() == 3);
    CHECK_THAT(drawing.scale().per_second, WithinAbs(500.0, 1e-9));
    CHECK_THAT(drawing.pieces()[0].right, WithinAbs(84.0, 1e-9));
    CHECK_THAT(drawing.pieces()[1].right, WithinAbs(218.0, 1e-9));
    CHECK_THAT(drawing.pieces()[2].right, WithinAbs(502.0, 1e-9));
    CHECK_THAT(drawing.volts_at(42.0), WithinAbs(5.0, 1e-9)); // halfway up
    CHECK_THAT(drawing.volts_at(134.0), WithinAbs(7.5, 1e-9)); // halfway through its glide
    CHECK_THAT(drawing.volts_at(200.0), WithinAbs(5.0, 1e-9)); // and there it stays
    CHECK_THAT(drawing.y_of(10.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(drawing.y_of(0.0), WithinAbs(100.0, 1e-9));
    CHECK(drawing.segment_at(83.0) == 0);
    CHECK(drawing.segment_at(90.0) == 1);
    CHECK(drawing.segment_at(900.0) == 2);

    Segments below = usual;
    below.segments[2].level = -3.0;
    CHECK(SegmentDrawing(below, half_a_second, 502.0, 100.0).scale().low == -10.0);
}

TEST_CASE("The end of a segment is dragged to its level and its time", "[app][TOOL-27][TOOL-35]")
{
    Segments tool = Segments::usual();
    const SegmentDrawing drawing(tool, half_a_second, 502.0, 100.0);
    CHECK(drawing.end_at(82.0, 3.0) == 0);
    CHECK_FALSE(drawing.end_at(60.0, 3.0));
    const Segments dragged = drawing.with_end_at(0, 134.0, 40.0);
    CHECK_THAT(dragged.segments[0].level, WithinAbs(6.0, 1e-9));
    CHECK_THAT(dragged.segments[0].time_s, WithinAbs(0.2, 1e-9));
    // Drawn to the same scale it is under the mouse.
    const SegmentDrawing after(dragged, half_a_second, 502.0, 100.0, drawing.scale());
    CHECK(after.end_at(134.0, 40.0) == 0);
    // Beyond the edges it stops there.
    const Segments edge = drawing.with_end_at(0, -50.0, 500.0);
    CHECK(edge.segments[0].level == 0.0);
    CHECK(edge.segments[0].time_s == 0.0);
    // A wait has no time to set, and one in notes keeps its note.
    CHECK(drawing.with_end_at(1, 400.0, 0.0).segments[1].time_s == tool.segments[1].time_s);
    tool.segments[0].synced = true;
    const Segments synced =
        SegmentDrawing(tool, half_a_second, 502.0, 100.0).with_end_at(0, 400.0, 0.0);
    CHECK(synced.segments[0].time_s == tool.segments[0].time_s);
    CHECK(synced.segments[0].level == 10.0);
}

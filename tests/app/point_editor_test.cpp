// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/point_editor.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using Catch::Approx;

namespace {

const DestinationRange percent{.min = 0.0, .max = 100.0};
using Selected = std::vector<std::size_t>;

PointEditor editor_with(const AutomationPoints& points, const DestinationRange& range = percent)
{
    PointEditor editor;
    editor.show(points, range, 25.0);
    return editor;
}

std::vector<Tick> ticks(const PointEditor& editor)
{
    std::vector<Tick> all;
    for (const AutomationPoint& point : editor.points()) {
        all.push_back(point.tick);
    }
    return all;
}

} // namespace

TEST_CASE("The first point of a curve is made at the value that was there", "[app][AUT-10][AUT-12]")
{
    PointEditor editor = editor_with({});
    CHECK(editor.travel_at(500) == Approx(0.25));
    REQUIRE(editor.add(100, 0.9));
    CHECK(editor.points() == AutomationPoints{{.tick = 100, .value = 25.0}});
    REQUIRE(editor.add(200, 0.9));
    CHECK(editor.points()[1].value == Approx(90.0));
    CHECK(editor.selected() == Selected{1});
}

TEST_CASE("A point beside another at its tick makes a jump, and there are never three",
          "[app][AUT-4][AUT-12]")
{
    PointEditor editor = editor_with({{.tick = 0, .value = 0.0}, {.tick = 100, .value = 10.0}});
    REQUIRE(editor.add(100, 0.5));
    CHECK(ticks(editor) == std::vector<Tick>{0, 100, 100});
    CHECK(editor.points()[1].value == 10.0);
    CHECK(editor.travel_at(100) == Approx(0.5));
    REQUIRE(editor.add(100, 0.7));
    CHECK(ticks(editor) == std::vector<Tick>{0, 100, 100});
    CHECK(editor.points()[2].value == Approx(70.0));
}

TEST_CASE("Points are deleted alone, or all that are selected", "[app][AUT-12]")
{
    PointEditor editor =
        editor_with({{.tick = 0}, {.tick = 10}, {.tick = 20}, {.tick = 30}, {.tick = 40}});
    editor.select(1);
    editor.select(3, true);
    CHECK(editor.selected() == Selected{1, 3});
    REQUIRE(editor.remove(0));
    CHECK(editor.selected() == Selected{0, 2});
    REQUIRE(editor.remove_selected());
    CHECK(ticks(editor) == std::vector<Tick>{20, 40});
    CHECK_FALSE(editor.remove_selected());
}

TEST_CASE("Points are selected as notes are", "[app][AUT-12]")
{
    PointEditor editor = editor_with({{.tick = 0, .value = 0.0},
                                      {.tick = 10, .value = 50.0},
                                      {.tick = 20, .value = 90.0},
                                      {.tick = 30, .value = 50.0}});
    editor.select_within(5, 30, 0.4, 0.6, false);
    CHECK(editor.selected() == Selected{1, 3});
    editor.select_within(0, 5, 0.0, 1.0, true);
    CHECK(editor.selected() == Selected{0, 1, 3});
    editor.select(1, true);
    CHECK(editor.selected() == Selected{0, 3});
    editor.select(1);
    editor.select_up_to(3);
    CHECK(editor.selected() == Selected{1, 2, 3});
    editor.select_all();
    CHECK(editor.selected().size() == 4);
    editor.clear_selection();
    editor.select_next(true);
    CHECK(editor.selected() == Selected{0});
    editor.select_next(true);
    CHECK(editor.selected() == Selected{1});
    editor.select_next(false);
    editor.select_next(false);
    CHECK(editor.selected() == Selected{0});
}

TEST_CASE("Points move together, and no further than all of them can", "[app][AUT-12]")
{
    PointEditor editor = editor_with({{.tick = 100, .value = 20.0},
                                      {.tick = 200, .value = 60.0},
                                      {.tick = 900, .value = 50.0}});
    editor.select(0);
    editor.select(1, true);
    REQUIRE(editor.move_selected(50, 0.1));
    CHECK(ticks(editor) == std::vector<Tick>{150, 250, 900});
    CHECK(editor.points()[0].value == Approx(30.0));
    CHECK(editor.points()[1].value == Approx(70.0));
    REQUIRE(editor.move_selected(-1'000, 1.0));
    CHECK(ticks(editor) == std::vector<Tick>{0, 100, 900});
    CHECK(editor.points()[0].value == Approx(60.0));
    CHECK(editor.points()[1].value == Approx(100.0));
    CHECK(editor.points()[2].value == 50.0);
}

TEST_CASE("Points that are moved over others take their place", "[app][AUT-12]")
{
    const AutomationPoints points{{.tick = 0, .value = 1.0},
                                  {.tick = 100, .value = 2.0},
                                  {.tick = 200, .value = 3.0},
                                  {.tick = 300, .value = 4.0}};
    PointEditor editor = editor_with(points);
    editor.begin_move(1);
    editor.drag(200, 0.0); // onto the last
    CHECK(editor.dragging());
    CHECK(ticks(editor) == std::vector<Tick>{0, 300});
    CHECK(editor.points()[1].value == 2.0);
    CHECK(editor.selected() == Selected{1});
    editor.drag(50, 0.0); // and back again
    CHECK(ticks(editor) == std::vector<Tick>{0, 150, 200, 300});
    editor.cancel_drag();
    CHECK(editor.points() == points);
    CHECK_FALSE(editor.finish_drag());

    editor.begin_move(2);
    editor.drag(-150, 0.0);
    REQUIRE(editor.finish_drag());
    CHECK(ticks(editor) == std::vector<Tick>{0, 50, 300});

    // The two of a jump part without harm.
    PointEditor jump = editor_with({{.tick = 100, .value = 1.0}, {.tick = 100, .value = 2.0}});
    jump.select(0);
    REQUIRE(jump.move_selected(10, 0.0));
    CHECK(ticks(jump) == std::vector<Tick>{100, 110});
    CHECK(jump.selected() == Selected{1});
}

TEST_CASE("A point's tick and value can be typed", "[app][AUT-12]")
{
    PointEditor editor = editor_with({{.tick = 0}, {.tick = 100}, {.tick = 200}});
    REQUIRE(editor.set(0, 150, 33.3));
    CHECK(ticks(editor) == std::vector<Tick>{150, 200});
    CHECK(editor.points()[0].value == 33.3);
    CHECK_FALSE(editor.set(0, 150, 33.3));
}

TEST_CASE("A line is bent as the mouse moves its middle, and made straight", "[app][AUT-13]")
{
    for (const bool up : {true, false}) {
        PointEditor editor = editor_with({{.tick = 0, .value = up ? 0.0 : 100.0},
                                          {.tick = 100, .value = up ? 100.0 : 0.0}});
        editor.begin_bend(0);
        editor.drag(0, 0.2);
        CHECK(editor.travel_at(50) == Approx(0.7)); // up either way
        editor.drag(0, 0.9);
        CHECK(std::abs(editor.points()[0].curve) == 1.0);
        REQUIRE(editor.finish_drag());
        REQUIRE(editor.straighten(0));
        CHECK(editor.travel_at(50) == Approx(0.5));
        CHECK_FALSE(editor.straighten(0));
    }
}

TEST_CASE("A point that holds keeps its value until the next", "[app][AUT-3][AUT-13]")
{
    PointEditor editor = editor_with({{.tick = 0, .value = 0.0}, {.tick = 100, .value = 100.0}});
    editor.select(0);
    REQUIRE(editor.set_hold(true));
    CHECK_FALSE(editor.set_hold(true));
    CHECK(editor.travel_at(99) == 0.0);
    CHECK(editor.travel_at(100) == 1.0);
    editor.begin_bend(0); // nothing to bend
    CHECK_FALSE(editor.dragging());
    REQUIRE(editor.add(50, 0.5));
    CHECK(editor.points()[1].hold); // as before it was made
}

TEST_CASE("The points of a parameter with only so many values are at these", "[app][AUT-3][AUT-12]")
{
    PointEditor editor = editor_with({{.tick = 0, .value = 0.0}, {.tick = 100, .value = 3.0}},
                                     DestinationRange::stepped(0.0, 4.0, 5));
    CHECK(editor.travel_at(99) == 0.0);
    REQUIRE(editor.add(50, 0.3));
    CHECK(editor.points()[1].value == 1.0);
    REQUIRE(editor.move_selected(0, 0.3));
    CHECK(editor.points()[1].value == 2.0);
}

TEST_CASE("What is selected of a curve stays so when it changes from elsewhere", "[app][AUT-12]")
{
    PointEditor editor = editor_with({{.tick = 0}, {.tick = 10}, {.tick = 20}});
    editor.select(1);
    editor.select(2, true);
    editor.begin_move(1);
    editor.drag(3, 0.0);
    editor.show({{.tick = 5}, {.tick = 10}, {.tick = 30}}, percent, 0.0);
    CHECK_FALSE(editor.dragging());
    CHECK(ticks(editor) == std::vector<Tick>{5, 10, 30});
    editor.show({{.tick = 10}}, percent, 0.0);
    CHECK(ticks(editor) == std::vector<Tick>{10});
}

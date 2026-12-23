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

// ---- A stretch of time --------------------------------------------------------------------

namespace {

constexpr evenflow::engine::DestinationRange unit{.min = 0.0, .max = 1.0};
using Handle = PointEditor::Handle;

// Up from 0.2 to 0.6 from tick 100 to 300, and flat around it.
PointEditor hill()
{
    PointEditor editor;
    editor.show({{.tick = 100, .value = 0.2}, {.tick = 200, .value = 0.6},
                 {.tick = 300, .value = 0.4}},
                unit, 0.0);
    editor.select_time(100, 300);
    return editor;
}

} // namespace

TEST_CASE("The sides of a time selection stretch the curve in it", "[app][AUT-16]")
{
    PointEditor editor = hill();
    REQUIRE(editor.frame());
    CHECK(editor.frame()->low == Approx(0.2));
    CHECK(editor.frame()->high == Approx(0.6));
    editor.begin_frame(Handle::end);
    editor.drag(200, 0.3); // up and down does nothing here
    CHECK(editor.travel_at(300) == Approx(0.6));
    CHECK(editor.travel_at(500) == Approx(0.4));
    CHECK(editor.time()->to == 500);
    editor.drag(-100, 0.0);
    CHECK(editor.travel_at(150) == Approx(0.6));
    CHECK(editor.travel_at(200) == Approx(0.4));
    CHECK(editor.travel_at(280) == Approx(0.4)); // and no jump where it was
    CHECK(editor.finish_drag());

    editor = hill();
    editor.begin_frame(Handle::start);
    editor.drag(-100, 0.0);
    CHECK(editor.travel_at(0) == Approx(0.2));
    CHECK(editor.travel_at(150) == Approx(0.6));
    editor.cancel_drag();
    CHECK(editor.points() == hill().points());
    CHECK(editor.time() == PointEditor::Span{100, 300});
}

TEST_CASE("The edges of a time selection scale the curve, and its corners skew it",
          "[app][AUT-16]")
{
    PointEditor editor = hill();
    editor.begin_frame(Handle::top);
    editor.drag(50, 0.4);
    CHECK(editor.travel_at(100) == Approx(0.2));
    CHECK(editor.travel_at(200) == Approx(1.0));
    CHECK(editor.travel_at(299) == Approx(0.6).margin(0.01));
    editor.cancel_drag();
    editor.begin_frame(Handle::bottom);
    editor.drag(0, -0.2);
    CHECK(editor.travel_at(100) == Approx(0.0).margin(1.0e-9));
    CHECK(editor.travel_at(200) == Approx(0.6));
    editor.cancel_drag();
    editor.begin_frame(Handle::end_corner);
    editor.drag(0, 0.2);
    CHECK(editor.travel_at(100) == Approx(0.2));
    CHECK(editor.travel_at(200) == Approx(0.7));
    CHECK(editor.travel_at(299) == Approx(0.6).margin(0.01));
    editor.cancel_drag();
    editor.begin_frame(Handle::start_corner);
    editor.drag(0, 0.2);
    CHECK(editor.travel_at(100) == Approx(0.4));
    CHECK(editor.travel_at(299) == Approx(0.4).margin(0.01));
}

TEST_CASE("A shape fills the time selected, between the values selected", "[app][AUT-15]")
{
    using enum evenflow::engine::AutomationShape;
    PointEditor editor = hill();
    CHECK_FALSE(PointEditor().insert_shape(sine, 1));
    CHECK(editor.insert_shape(ramp_up, 2)); // nothing is selected but time: the whole range
    CHECK(editor.travel_at(100) == Approx(0.0));
    CHECK(editor.travel_at(150) == Approx(0.5));
    CHECK(editor.travel_at(200) == Approx(0.0));

    editor = hill();
    editor.select_within(100, 300, 0.0, 1.0, false);
    CHECK(editor.insert_shape(square, 1));
    CHECK(editor.travel_at(150) == Approx(0.6));
    CHECK(editor.travel_at(250) == Approx(0.2));
    CHECK(editor.travel_at(300) == Approx(0.4)); // as it was after it

    editor = hill();
    CHECK(editor.insert_shape(line, 5));
    CHECK(editor.travel_at(200) == Approx(0.3));
}

TEST_CASE("Drawing by the grid holds a value for each step, else follows the hand",
          "[app][AUT-14]")
{
    PointEditor editor;
    editor.show({}, unit, 0.5);
    editor.begin_draw(100);
    editor.draw(120, 0.2);
    editor.draw(420, 0.8); // over two steps at once
    editor.draw(430, 0.9);
    CHECK(editor.travel_at(99) == Approx(0.5));
    CHECK(editor.travel_at(150) == Approx(0.2));
    CHECK(editor.travel_at(250) == Approx(0.4));
    CHECK(editor.travel_at(350) == Approx(0.6));
    CHECK(editor.travel_at(499) == Approx(0.9));
    CHECK(editor.travel_at(500) == Approx(0.5));
    CHECK(editor.finish_drag());

    editor.show({}, unit, 0.5);
    editor.begin_draw(std::nullopt);
    for (int n = 0; n <= 100; ++n) {
        editor.draw(100 + n * 5, 0.2 + 0.006 * n);
    }
    editor.draw(500, 0.9); // back over some of it
    CHECK(editor.finish_drag());
    CHECK(editor.travel_at(300) == Approx(0.44).margin(0.011));
    CHECK(editor.travel_at(500) == Approx(0.9).margin(0.011));
    CHECK(editor.travel_at(601) == Approx(0.5));
    CHECK(editor.points().size() < 10);

    const PointEditor::Points before = editor.points();
    editor.begin_draw(std::nullopt);
    editor.draw(0, 0.0);
    editor.draw(900, 0.0);
    editor.cancel_drag();
    CHECK(editor.points() == before);
}

TEST_CASE("Points are copied to another parameter, by the time or alone", "[app][AUT-18]")
{
    PointEditor from = hill();
    const auto time = from.copied();
    REQUIRE(time);
    PointEditor to;
    const auto pan = evenflow::engine::DestinationRange::pan();
    to.show({}, pan, 0.0);
    CHECK(to.paste(*time, 1'000));
    CHECK(to.time() == PointEditor::Span{1'000, 1'200});
    CHECK(to.travel_at(999) == Approx(0.5));
    CHECK(to.travel_at(1'000) == Approx(0.2));
    CHECK(to.travel_at(1'100) == Approx(0.6));
    CHECK(to.travel_at(1'200) == Approx(0.5));

    from.clear_selection();
    CHECK_FALSE(from.copied());
    from.select(1);
    const auto one = from.copied();
    REQUIRE(one);
    to.show({}, unit, 0.0);
    CHECK(to.paste(*one, 50));
    CHECK(to.points() == PointEditor::Points{{.tick = 50, .value = 0.6}});

    from.select_time(100, 300);
    CHECK(from.duplicate());
    CHECK(from.travel_at(400) == Approx(0.6));
    CHECK(from.time() == PointEditor::Span{300, 500});
}

TEST_CASE("A curve is simplified in the time selected, or all of it", "[app][AUT-17]")
{
    PointEditor editor;
    PointEditor::Points points;
    for (int n = 0; n <= 20; ++n) {
        points.push_back({.tick = n * 10, .value = 0.05 * n});
    }
    editor.show(points, unit, 0.0);
    editor.select_time(100, 200);
    CHECK(editor.simplify(0.01));
    CHECK(editor.points().size() == 12);
    editor.clear_selection();
    CHECK(editor.simplify(0.01));
    CHECK(editor.points().size() == 2);
    CHECK_FALSE(editor.simplify(0.01));
}

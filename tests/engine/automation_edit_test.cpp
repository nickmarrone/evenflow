// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/automation_edit.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <random>

using namespace evenflow::engine;
using Catch::Approx;

namespace {

constexpr DestinationRange ten{.min = 0.0, .max = 10.0};
constexpr double near = 1.0e-9;

// Lines, bends, holds and jumps over some 2000 ticks.
AutomationPoints random_lane(std::mt19937& random, const DestinationRange& range = ten)
{
    const auto pick = [&](double low, double high) {
        return std::uniform_real_distribution<double>(low, high)(random);
    };
    AutomationPoints points;
    Tick tick = static_cast<Tick>(pick(0.0, 100.0));
    const int count = 1 + static_cast<int>(pick(0.0, 30.0));
    double travel = pick(0.0, 1.0);
    for (int n = 0; n < count; ++n) {
        // Some are close to the one before, so that there is something to simplify.
        travel = pick(0.0, 1.0) < 0.6 ? std::clamp(travel + pick(-0.02, 0.02), 0.0, 1.0)
                                      : pick(0.0, 1.0);
        points.push_back({.tick = tick,
                          .value = range.setting_at(travel),
                          .curve = pick(0.0, 1.0) < 0.5 ? 0.0 : pick(-1.0, 1.0),
                          .hold = pick(0.0, 1.0) < 0.2});
        const bool jump = pick(0.0, 1.0) < 0.2
                          && (n == 0 || points[points.size() - 2].tick != tick || n < 1);
        if (!jump) {
            tick += 1 + static_cast<Tick>(pick(0.0, 150.0));
        }
    }
    return points;
}

// The points are in order, and never three at a tick.
bool in_order(const AutomationPoints& points)
{
    for (std::size_t n = 0; n < points.size(); ++n) {
        if (points[n].tick < 0 || (n > 0 && points[n].tick < points[n - 1].tick)
            || (n > 1 && points[n].tick == points[n - 2].tick)) {
            return false;
        }
    }
    return true;
}

// The furthest that the two are from each other from `from` up to `to`.
double apart(const std::function<double(Tick)>& one, const std::function<double(Tick)>& other,
             Tick from, Tick to)
{
    double most = 0.0;
    for (Tick tick = from; tick < to; ++tick) {
        most = std::max(most, std::abs(one(tick) - other(tick)));
    }
    return most;
}

std::function<double(Tick)> travels(const AutomationPoints& points,
                                    const DestinationRange& range = ten)
{
    return [&points, &range](Tick tick) { return travel_at(points, range, tick); };
}

} // namespace

TEST_CASE("Any part of a lane is taken out as it is, and put elsewhere", "[engine][AUT-16][TED-17]")
{
    std::mt19937 random(GENERATE(Catch::Generators::range(0U, 200U)));
    const AutomationPoints points = random_lane(random);
    const AutomationPoints other = random_lane(random);
    const Tick from = std::uniform_int_distribution<Tick>(0, 1'500)(random);
    const Tick to = from + std::uniform_int_distribution<Tick>(1, 800)(random);
    const Tick at = std::uniform_int_distribution<Tick>(0, 1'500)(random);
    const AutomationPoints part = part_of(points, ten, from, to);
    REQUIRE(in_order(part));
    CHECK(part.front().tick == 0);
    CHECK(part.back().tick <= to - from);
    CHECK(apart(travels(part), [&](Tick t) { return travel_at(points, ten, t + from); }, 0,
                to - from)
          < near);

    const AutomationPoints there = with_part(other, ten, 0.0, at, at + to - from, part);
    REQUIRE(in_order(there));
    CHECK(apart(travels(there), travels(other), 0, at) < near);
    CHECK(apart(travels(there), [&](Tick t) { return travel_at(points, ten, t - at + from); }, at,
                at + to - from)
          < near);
    CHECK(apart(travels(there), travels(other), at + to - from, 4'000) < near);
}

TEST_CASE("Points that go round are turned", "[engine][CLM-4]")
{
    std::mt19937 random(GENERATE(Catch::Generators::range(0U, 200U)));
    const AutomationPoints points = random_lane(random);
    const Tick length = std::uniform_int_distribution<Tick>(1, 2'500)(random);
    const Tick by = std::uniform_int_distribution<Tick>(-3'000, 3'000)(random);
    CAPTURE(length, by);
    const AutomationPoints turned = turned_by(points, ten, length, by);
    REQUIRE(in_order(turned));
    for (Tick at = 0; at < length; ++at) {
        const Tick was = (((at + by) % length) + length) % length;
        REQUIRE(travel_at(turned, ten, at) == Approx(travel_at(points, ten, was)).margin(near));
    }
}

TEST_CASE("Without what was in it a line goes across", "[engine][TED-17]")
{
    const AutomationPoints points{{.tick = 0, .value = 0.0},
                                  {.tick = 400, .value = 4.0},
                                  {.tick = 500, .value = 9.0},
                                  {.tick = 600, .value = 6.0},
                                  {.tick = 1'000, .value = 10.0}};
    const AutomationPoints without = with_part(points, ten, 0.0, 300, 700, {});
    REQUIRE(without.size() == 4);
    CHECK(without[1].tick == 300);
    CHECK(without[1].value == Approx(3.0));
    CHECK(without[2].tick == 700);
    CHECK(without[2].value == Approx(7.0));
}

TEST_CASE("A lane without points gets a part, and is at its level around it", "[engine][TED-17]")
{
    const AutomationPoints part{{.tick = 0, .value = 2.0}, {.tick = 100, .value = 8.0}};
    const AutomationPoints points = with_part({}, ten, 5.0, 1'000, 1'200, part);
    REQUIRE(in_order(points));
    CHECK(travel_at(points, ten, 0) == Approx(0.5));
    CHECK(travel_at(points, ten, 999) == Approx(0.5));
    CHECK(travel_at(points, ten, 1'000) == Approx(0.2));
    CHECK(travel_at(points, ten, 1'100) == Approx(0.8));
    CHECK(travel_at(points, ten, 1'199) == Approx(0.8));
    CHECK(travel_at(points, ten, 1'200) == Approx(0.5));
    CHECK(with_part({}, ten, 5.0, 0, 100, {}).empty());
}

TEST_CASE("Time is put into a lane and taken out of it", "[engine][TED-16]")
{
    std::mt19937 random(GENERATE(Catch::Generators::range(0U, 200U)));
    const AutomationPoints points = random_lane(random);
    const Tick at = std::uniform_int_distribution<Tick>(0, 1'500)(random);
    const Tick length = std::uniform_int_distribution<Tick>(1, 800)(random);
    const AutomationPoints longer = with_time_inserted(points, ten, at, length);
    REQUIRE(in_order(longer));
    CHECK(apart(travels(longer), travels(points), 0, at) < near);
    CHECK(apart([&](Tick t) { return travel_at(longer, ten, t + length); }, travels(points), at,
                3'000)
          < near);
    // In between it stays what it came to.
    const double there = travel_at(longer, ten, at);
    CHECK(apart(travels(longer), [&](Tick) { return there; }, at, at + length) < near);
    if (at > 0) {
        CHECK(std::abs(there - travel_at(points, ten, at - 1)) <= 1.0);
    }

    const AutomationPoints again = without_time(longer, ten, at, at + length);
    REQUIRE(in_order(again));
    CHECK(apart(travels(again), travels(points), 0, 3'000) < near);
    const AutomationPoints shorter = without_time(points, ten, at, at + length);
    REQUIRE(in_order(shorter));
    CHECK(apart(travels(shorter), travels(points), 0, at) < near);
    CHECK(apart(travels(shorter), [&](Tick t) { return travel_at(points, ten, t + length); }, at,
                3'000)
          < near);
}

TEST_CASE("Simplifying stays within its tolerance", "[engine][AUT-17]")
{
    std::mt19937 random(GENERATE(Catch::Generators::range(0U, 400U)));
    const double tolerance = GENERATE(0.01, 0.05);
    const DestinationRange range =
        GENERATE(ten, DestinationRange::stepped(0.0, 10.0, 11), DestinationRange::volume());
    const AutomationPoints points = random_lane(random, range);
    const AutomationPoints simple = simplified(points, range, tolerance, 0, 100'000);
    REQUIRE(in_order(simple));
    CHECK(simple.size() <= points.size());
    CHECK(apart(travels(simple, range), travels(points, range), 0, 5'000) <= tolerance + 1.0e-6);

    // Only in the time that is selected.
    const AutomationPoints partly = simplified(points, range, tolerance, 300, 900);
    CHECK(apart(travels(partly, range), travels(points, range), 0, 5'000) <= tolerance + 1.0e-6);
    for (const AutomationPoint& point : points) {
        if (point.tick < 300 || point.tick > 900) {
            CHECK(std::ranges::find(partly, point) != partly.end());
        }
    }
}

TEST_CASE("Simplifying leaves few points of a line drawn by hand", "[engine][AUT-17]")
{
    AutomationPoints drawn;
    for (Tick tick = 0; tick <= 1'000; tick += 5) {
        const double up = tick < 500 ? 0.01 * static_cast<double>(tick)
                                     : 0.01 * static_cast<double>(1'000 - tick);
        drawn.push_back({.tick = tick, .value = up + (tick % 10 == 0 ? 0.03 : -0.03) + 0.03});
    }
    CHECK(simplified(drawn, ten, 0.01, 0, 1'000).size() <= 5);
    const AutomationPoints flat{{.tick = 0, .value = 3.0}, {.tick = 90, .value = 3.0},
                                {.tick = 200, .value = 3.0}};
    CHECK(simplified(flat, ten, 0.01, 0, 1'000)
          == AutomationPoints{{.tick = 0, .value = 3.0}});
}

TEST_CASE("Shapes go between their two values as often as they are asked to", "[engine][AUT-15]")
{
    using enum AutomationShape;
    constexpr Tick lasts = 4'000;
    const auto at = [&](AutomationShape shape, double cycle) {
        const AutomationPoints points = shape_points(shape, 4, lasts, 0.2, 0.8, ten);
        REQUIRE(in_order(points));
        CHECK(points.front().tick == 0);
        CHECK(points.back().tick <= lasts);
        return (travel_at(points, ten, static_cast<Tick>(cycle * 1'000.0)) - 0.2) / 0.6;
    };
    for (const double cycle : {0.0, 1.0, 3.0}) {
        CHECK(at(sine, cycle) == Approx(0.5));
        CHECK(at(sine, cycle + 0.25) == Approx(1.0));
        CHECK(at(sine, cycle + 0.75) == Approx(0.0).margin(near));
        CHECK(at(triangle, cycle) == Approx(0.0).margin(near));
        CHECK(at(triangle, cycle + 0.5) == Approx(1.0));
        CHECK(at(ramp_up, cycle) == Approx(0.0).margin(near));
        CHECK(at(ramp_up, cycle + 0.9) == Approx(0.9));
        CHECK(at(ramp_down, cycle) == Approx(1.0));
        CHECK(at(ramp_down, cycle + 0.9) == Approx(0.1));
        CHECK(at(square, cycle + 0.4) == Approx(1.0));
        CHECK(at(square, cycle + 0.6) == Approx(0.0).margin(near));
    }
    CHECK(at(line, 1.0) == Approx(0.25)); // it has no cycles
    CHECK(at(line, 3.0) == Approx(0.75));

    const AutomationPoints wave = shape_points(sine, 1, lasts, 0.0, 1.0, ten);
    CHECK(apart(travels(wave),
                [](Tick t) { return 0.5 + 0.5 * std::sin(2.0 * std::numbers::pi * static_cast<double>(t) / lasts); },
                0, lasts)
          < 0.003);

    // One with discrete values has a point for each.
    const DestinationRange list = DestinationRange::stepped(0.0, 3.0, 4);
    const AutomationPoints steps = shape_points(ramp_up, 1, lasts, 0.0, 1.0, list);
    CHECK(in_order(steps));
    CHECK(steps.size() == 4);
    CHECK(travel_at(steps, list, lasts - 1) == Approx(1.0));
}

TEST_CASE("Points for another parameter keep their values, or their places on the travel",
          "[engine][AUT-18]")
{
    const AutomationPoints points{{.tick = 0, .value = 2.5, .curve = 0.5},
                                  {.tick = 10, .value = 10.0, .hold = true}};
    CHECK(converted(points, ten, ten) == points);
    const DestinationRange pan = DestinationRange::pan();
    const AutomationPoints there = converted(points, ten, pan);
    CHECK(there[0].value == Approx(-0.5));
    CHECK(there[0].curve == 0.5);
    CHECK(there[1].value == Approx(1.0));
    CHECK(there[1].hold);
}

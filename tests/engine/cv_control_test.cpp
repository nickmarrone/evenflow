// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_control.hpp>
#include <evenflow/engine/lfo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 1> blocks{256};
constexpr double gate_on = 10.0;

double largest_step(const std::vector<double>& all, double before)
{
    double most = 0.0;
    for (const double value : all) {
        most = std::max(most, std::abs(value - before));
        before = value;
    }
    return most;
}

// A control at 0.5 of its travel, and what is on top of it.
struct Patched {
    Built built;
    CvControl* control = nullptr;

    explicit Patched(CvControl::Kind kind = CvControl::Kind::smooth, double base = 0.5)
    {
        control = &built.add<CvControl>(CvControl::settings_of(base), kind);
    }
    std::vector<double>& settings() { return built.patch.modules[0].settings; }
    // A saw through a shape into the Offsets.
    void offset(double strength, double curve = 0.0, bool one_way = false,
                CvRange range = cv_bipolar)
    {
        built.add<Saw>({}, 1000, range.high / 1000.0);
        built.add<CvShape>(CvShape::settings_of(curve, one_way), range);
        built.join(1, 2);
        built.join(2, 0, strength);
        built.patch.cables.back().input = CvControl::offsets;
    }
};

} // namespace

TEST_CASE("Offsets move a control by their part of its travel, and it stops at its ends",
          "[engine][cv][MOD-1][MOD-2][TOOL-44]")
{
    Patched patched;
    const double strength = GENERATE(0.25, -0.5, 1.0);
    const CvRange range = GENERATE(cv_bipolar, cv_unipolar, CvRange{.low = -10.0, .high = 10.0});
    patched.offset(strength, 0.0, false, range);
    CvControl& control = *patched.control;
    const auto graph = patched.built.graph(256);
    const std::vector<double> out = heard(*graph, 0, 1000, blocks);
    for (std::size_t n = 0; n < 992; ++n) {
        INFO(n);
        // Where it reaches its end, at most a point is rounded off.
        REQUIRE_THAT(out[n], WithinAbs(std::clamp(0.5 + strength * static_cast<double>(n) / 1000.0,
                                                  0.0, 1.0),
                                       0.005));
    }
    CHECK(control.was_clamped() == (strength == 1.0));
    // It says so for as long as it is.
    CHECK(control.was_clamped() == (strength == 1.0));
}

TEST_CASE("What moves a control is bent, and may go one way only",
          "[engine][cv][MOD-4][MOD-16]")
{
    Patched patched(CvControl::Kind::smooth, 0.0);
    const bool one_way = GENERATE(false, true);
    patched.offset(1.0, 0.5, one_way);
    const auto graph = patched.built.graph(256);
    const std::vector<double> out = heard(*graph, 0, 990, blocks);
    for (std::size_t n = 0; n < out.size(); n += 16) {
        const double part = static_cast<double>(n) / 1000.0;
        REQUIRE_THAT(out[n], WithinAbs(bent(one_way ? 0.5 * (part + 1.0) : part, 0.5), 1e-9));
    }
}

TEST_CASE("A Lane sets a control's value, clips go before it, and a Range before both",
          "[engine][cv][MOD-1][MOD-3][AUT-7][CLA-4]")
{
    Patched patched;
    std::vector<double>& all = patched.settings();
    all[CvControl::lane] = 0.1;
    all[CvControl::clips] = 0.2;
    all[CvControl::range] = 0.25;
    all[CvControl::minimum] = 0.9;
    all[CvControl::maximum] = 0.5;
    const auto graph = patched.built.graph(256);
    const auto at = [&](double travel) {
        const std::vector<double> out = heard(*graph, 0, 512, blocks, graph->now());
        CHECK_THAT(out.back(), WithinAbs(travel, 1e-9));
        return largest_step(out, out.front());
    };
    at(0.5);
    graph->set(0, CvControl::lane_on, gate_on);
    CHECK(at(0.1) < 0.002);
    graph->set(0, CvControl::clips_on, gate_on);
    CHECK(at(0.2) < 0.001);
    graph->set(0, CvControl::range_on, gate_on);
    CHECK(at(0.8) < 0.003);
    graph->set(0, CvControl::clips_on, 0.0);
    CHECK(at(0.8) == 0.0);
    graph->set(0, CvControl::range_on, 0.0);
    at(0.1);
    graph->set(0, CvControl::lane_on, 0.0);
    at(0.5);
}

TEST_CASE("One that jumps goes to its Lane's value at once", "[engine][cv][AUT-5][CLA-4]")
{
    Patched patched(GENERATE(CvControl::Kind::direct, CvControl::Kind::steps), 0.0);
    patched.settings()[CvControl::lane] = 1.0;
    patched.built.add<Gates>({}, std::vector<std::int64_t>{333}, 100);
    patched.built.join(1, 0);
    patched.built.patch.cables.back().input = CvControl::lane_on;
    const std::vector<double> out = heard(*patched.built.graph(256), 0, 600, blocks);
    for (std::size_t n = 0; n < out.size(); ++n) {
        INFO(n);
        REQUIRE(out[n] == (n >= 333 && n < 433 ? 1.0 : 0.0));
    }
}

TEST_CASE("A hand takes a control over from where it is, and gives it back",
          "[engine][cv][MOD-24][MOD-25]")
{
    Patched patched;
    patched.settings()[CvControl::range] = 0.2;
    patched.settings()[CvControl::range_on] = gate_on;
    patched.offset(0.1);
    CvControl& control = *patched.control;
    const auto graph = patched.built.graph(256);
    std::array<double, 256> values{};
    const auto base_after = [&](int times) {
        for (int n = 0; n < times; ++n) {
            graph->run(256, graph->now());
        }
        graph->read(0, CvControl::base_value, values);
        return values.back();
    };
    CHECK_THAT(base_after(2), WithinAbs(0.2, 1e-9));
    control.take_over(0.7);
    graph->run(256, graph->now());
    graph->read(0, CvControl::base_value, values);
    CHECK_THAT(values.front(), WithinAbs(0.2, 0.003));
    CHECK_THAT(values.back(), WithinAbs(0.7, 1e-9));
    graph->read(0, CvControl::value, values);
    CHECK(values.back() > 0.701); // the Offsets go on
    control.release(2400);
    CHECK_THAT(base_after(5), WithinAbs(0.7 - 0.5 * 1279.0 / 2400.0, 1e-6));
    CHECK_THAT(base_after(5), WithinAbs(0.2, 1e-9));
}

TEST_CASE("A hand moves a control from the frame it is told", "[engine][cv][MAP-10]")
{
    Patched patched;
    CvControl& control = *patched.control;
    const auto graph = patched.built.graph(256);
    std::array<double, 256> values{};
    graph->run(256, graph->now());
    control.take_over(0.7, 100);
    control.take_over(0.3, 200);
    CHECK(control.held());
    graph->run(256, graph->now());
    graph->read(0, CvControl::base_value, values);
    CHECK_THAT(values[99], WithinAbs(0.5, 1e-9));
    CHECK(values[110] > 0.5);
    CHECK(values[199] > values[110]);
    CHECK(values[210] < values[199]);
    CHECK(largest_step(std::vector(values.begin(), values.end()), 0.5) < 0.003);
    graph->run(256, graph->now());
    graph->read(0, CvControl::base_value, values);
    CHECK_THAT(values.back(), WithinAbs(0.3, 1e-9));
}

TEST_CASE("What moves a control comes and goes softly with an edit",
          "[engine][cv][MOD-12][RT-2]")
{
    Patched still;
    const auto before = still.built.graph(256);
    (void)heard(*before, 0, 512, blocks);
    Patched moved;
    moved.settings()[CvControl::lane] = 0.9;
    moved.settings()[CvControl::lane_on] = gate_on;
    const auto with_lane = moved.built.graph(256);
    with_lane->take_over_from(*before);
    const std::vector<double> in = heard(*with_lane, 0, 512, blocks, 512);
    CHECK(largest_step(in, 0.5) < 0.003);
    CHECK_THAT(in.back(), WithinAbs(0.9, 1e-9));
    CHECK(std::ranges::is_sorted(in));
    // The same from one value of it to another.
    Patched other_lane;
    other_lane.settings()[CvControl::lane] = 0.6;
    other_lane.settings()[CvControl::lane_on] = gate_on;
    const auto lower = other_lane.built.graph(256);
    lower->take_over_from(*with_lane);
    const std::vector<double> down = heard(*lower, 0, 512, blocks, 1024);
    CHECK(largest_step(down, 0.9) < 0.003);
    CHECK_THAT(down.back(), WithinAbs(0.6, 1e-9));
    with_lane->take_over_from(*lower);
    (void)heard(*with_lane, 0, 512, blocks, 1536);
    // Taken away, it is held until it is not heard.
    Patched again;
    const auto without = again.built.graph(256);
    without->take_over_from(*with_lane);
    const std::vector<double> out = heard(*without, 0, 512, blocks, 1024);
    CHECK(largest_step(out, 0.9) < 0.003);
    CHECK(std::ranges::is_sorted(out, std::ranges::greater{}));
    CHECK_THAT(out.back(), WithinAbs(0.5, 1e-9));

    // From nothing it is where it belongs at once.
    Patched from_nothing;
    from_nothing.settings()[CvControl::lane] = 0.9;
    from_nothing.settings()[CvControl::lane_on] = gate_on;
    CHECK(heard(*from_nothing.built.graph(256), 0, 32, blocks).front() == 0.9);

    // A control that comes into the graph with an edit starts at its own value.
    Built other;
    other.add<Through>({});
    const auto runs = other.graph(256);
    (void)heard(*runs, 0, 512, blocks);
    Patched joins;
    joins.settings()[CvControl::offsets] = 0.4;
    joins.built.patch.modules[0].id = 77;
    const auto joined = joins.built.graph(256);
    joined->take_over_from(*runs);
    const std::vector<double> soft = heard(*joined, 0, 512, blocks, 512);
    CHECK_THAT(soft.front(), WithinAbs(0.5, 1e-9));
    CHECK(largest_step(soft, 0.5) < 0.003);
    CHECK_THAT(soft.back(), WithinAbs(0.9, 1e-9));
}

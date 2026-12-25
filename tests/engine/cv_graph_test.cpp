// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_graph.hpp>
#include <evenflow/engine/cv_trigger.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

// Writes down when its gate went on and off.
class Listener final : public CvModule {
public:
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.inputs = one_gate, .outputs = one_output};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        const CvReading in = stretch.in(0);
        if (in.fell && offs < off.size()) {
            off[offs++] = stretch.frame();
        }
        if (in.rose && ons < on.size()) {
            on[ons++] = stretch.frame();
        }
    }
    [[nodiscard]] std::vector<std::int64_t> starts() const
    {
        return {on.begin(), on.begin() + static_cast<std::ptrdiff_t>(ons)};
    }
    [[nodiscard]] std::vector<std::int64_t> ends() const
    {
        return {off.begin(), off.begin() + static_cast<std::ptrdiff_t>(offs)};
    }

private:
    std::array<std::int64_t, 256> on{};
    std::array<std::int64_t, 256> off{};
    std::size_t ons = 0;
    std::size_t offs = 0;
};

} // namespace

TEST_CASE("An octave is 1 V at the end of any chain of modules", "[engine][cv][TOOL-42]")
{
    Built built;
    built.add<Through>({1.0 / 12.0});
    for (std::size_t n = 1; n < 40; ++n) {
        built.add<Through>({1.0 / 12.0});
        built.join(n - 1, n);
    }
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 39, 256);
    // Forty semitones, within a tenth of a cent, from the first frame on.
    CHECK_THAT(out.front(), WithinAbs(40.0 / 12.0, 1.0 / 12000.0));
    CHECK_THAT(out.back(), WithinAbs(40.0 / 12.0, 1.0 / 12000.0));
}

TEST_CASE("Cables into an input add up with its own voltage, each by its strength",
          "[engine][cv][TOOL-2]")
{
    Built built;
    built.add<Through>({3.0});
    built.add<Through>({2.0});
    built.add<Through>({0.5});
    built.join(0, 2);
    built.join(1, 2, -0.5);
    const auto graph = built.graph();
    CHECK_THAT(heard(*graph, 2, 64).back(), WithinAbs(0.5 + 3.0 - 1.0, 1e-12));
}

TEST_CASE("A cable moves the strength of another", "[engine][cv][TOOL-2]")
{
    Built built;
    built.add<Through>({4.0});
    built.add<Through>({5.0});
    built.add<Through>({0.0});
    built.join(0, 2, 0.25);
    // 5 V, of 10 V for all of the strength.
    built.patch.cables.push_back({.id = 7,
                                  .from = 2,
                                  .to = 100,
                                  .to_strength = true,
                                  .strength = 1.0,
                                  .per_volt = 0.1});
    const auto graph = built.graph();
    CHECK_THAT(heard(*graph, 2, 64).back(), WithinAbs(4.0 * 0.75, 1e-12));
}

TEST_CASE("CV goes in straight lines between points 16 frames apart", "[engine][cv][TOOL-38]")
{
    Built built;
    built.add<Saw>({}, 100000, 0.001);
    Through& through = built.add<Through>({0.0});
    built.join(0, 1);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 1, 1600);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE_THAT(out[n], WithinAbs(static_cast<double>(n) * 0.001, 1e-9));
    }
    CHECK(through.runs == 100);
}

TEST_CASE("The points lie on the same frames of the song wherever a block starts",
          "[engine][cv][TOOL-39]")
{
    Built built;
    Through& through = built.add<Through>({1.0});
    const auto graph = built.graph();
    // From frame 5 of the song: points at 16, 32 and 48.
    graph->run(11, 5);
    CHECK(through.runs == 1);
    graph->run(1, 16);
    CHECK(through.runs == 2);
    graph->run(15, 17);
    CHECK(through.runs == 2);
    graph->run(17, 32);
    CHECK(through.runs == 4);
}

TEST_CASE("A jump keeps its frame through a chain that adds no delay",
          "[engine][cv][TOOL-39][TOOL-5]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{3, 100, 133}, 21);
    built.add<Through>({0.0});
    built.add<Through>({0.0});
    built.join(0, 1);
    built.join(1, 2);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 2, 256);
    for (std::size_t n = 0; n < out.size(); ++n) {
        const bool on = (n >= 3 && n < 24) || (n >= 100 && n < 121) || (n >= 133 && n < 154);
        INFO(n);
        REQUIRE(out[n] == (on ? 10.0 : 0.0));
    }
}

TEST_CASE("The order of the patch does not matter", "[engine][cv][TOOL-5]")
{
    Built built;
    built.add<Through>({0.0});
    built.add<Through>({0.0});
    built.add<Saw>({}, 37, 0.1);
    built.join(1, 0);
    built.join(2, 1);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 0, 256);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE_THAT(out[n], WithinAbs(static_cast<double>(n % 37) * 0.1, 1e-9));
    }
}

TEST_CASE("A gate goes on above 2 V and off below 1 V, on the frame a line gets there",
          "[engine][cv][TOOL-3]")
{
    Built built;
    // Up by a tenth of a volt with each frame, to 5 V, and then down to 0.
    built.add<Saw>({}, 50, 0.1);
    Listener& listener = built.add<Listener>({0.0});
    built.join(0, 1);
    const auto graph = built.graph();
    (void)heard(*graph, 1, 110);
    CHECK(listener.starts() == std::vector<std::int64_t>{21, 71});
    CHECK(listener.ends() == std::vector<std::int64_t>{50, 100});
}

TEST_CASE("A gate struck again while it is on falls and rises on one frame",
          "[engine][cv][TOOL-3]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{10, 40, 48}, 100);
    built.add<Through>({0.0});
    Listener& listener = built.add<Listener>({0.0});
    built.join(0, 1);
    built.join(1, 2);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 1, 256);
    CHECK(listener.starts() == std::vector<std::int64_t>{10, 40, 48});
    CHECK(listener.ends() == std::vector<std::int64_t>{40, 48, 148});
    // Which takes no time.
    CHECK(std::all_of(out.begin() + 10, out.begin() + 148, [](double v) { return v == 10.0; }));
}

TEST_CASE("A loop is one point late where it closes, and nothing else is",
          "[engine][cv][TOOL-5]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{5}, 3);
    built.add<Through>({0.0});
    built.add<Through>({0.0});
    built.join(0, 1);
    built.join(1, 2);
    built.join(2, 1, 0.5);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 2, 64);
    for (std::size_t n = 0; n < out.size(); ++n) {
        double expected = 0.0;
        for (std::size_t turn = 0; turn < 4; ++turn) {
            if (n >= 5 + 16 * turn && n < 8 + 16 * turn) {
                expected = 10.0 * std::pow(0.5, static_cast<double>(turn));
            }
        }
        INFO(n);
        REQUIRE(out[n] == expected);
    }
}

TEST_CASE("CV stops at the limit, so a loop cannot grow for ever", "[engine][cv][TOOL-42]")
{
    const auto make = [](double volts, double limit) {
        Built built;
        built.add<Through>({volts});
        // Into itself, twice.
        built.join(0, 0);
        built.join(0, 0);
        return built.graph(128, limit);
    };
    CHECK(heard(*make(1.0, cv_default_limit), 0, 4096).back() == 10.0);
    CHECK(heard(*make(-1.0, cv_default_limit), 0, 4096).back() == -10.0);
    CHECK(heard(*make(1.0, 5.0), 0, 4096).back() == 5.0);
    CHECK(heard(*make(1.0, 100.0), 0, 4096).back() == 100.0);
    CHECK_THROWS_AS(make(1.0, 4.9), std::invalid_argument);
    CHECK_THROWS_AS(make(1.0, 100.1), std::invalid_argument);
}

TEST_CASE("Another limit is come to without a jump", "[engine][cv][TOOL-42]")
{
    const auto make = [](double limit) {
        Built built;
        built.add<Through>({8.0});
        built.add<Through>({8.0});
        built.add<Through>({0.0});
        built.join(0, 2);
        built.join(1, 2);
        return built.graph(128, limit);
    };
    const auto graph = make(10.0);
    double before = heard(*graph, 2, 1000).back();
    CHECK(before == 10.0);
    const auto next = make(20.0);
    next->take_over_from(*graph);
    for (const double value : heard(*next, 2, 1000)) {
        REQUIRE(std::abs(value - before) < 0.05);
        before = value;
    }
    CHECK(before == 16.0);
}

TEST_CASE("What comes out does not depend on the size of the blocks", "[engine][cv][TOOL-39]")
{
    const auto make = [] {
        Built built;
        built.add<Saw>({}, 777, 0.013);
        built.add<Gates>({}, std::vector<std::int64_t>{3, 170, 171, 400, 1300}, 57);
        built.add<Through>({0.3});
        built.add<Through>({-0.1});
        built.add<Saw>({}, 91, 0.05, true);
        built.join(0, 2);
        built.join(1, 2, 0.4);
        built.join(3, 2, -0.7);
        built.join(2, 3, 0.9);
        built.join(4, 3, 0.2);
        return built.graph(256);
    };
    const auto graph = make();
    constexpr std::array<std::size_t, 1> all{256};
    const std::vector<double> expected = heard(*graph, 3, 5000, all, 7);
    for (const std::vector<std::size_t>& blocks :
         {std::vector<std::size_t>{1}, {16}, {64}, {7, 211, 1, 33}, {128, 5}}) {
        const auto other = make();
        CHECK(heard(*other, 3, 5000, blocks, 7) == expected);
    }
}

TEST_CASE("A module may run on every frame", "[engine][cv][TOOL-38]")
{
    Built built;
    built.add<Saw>({}, 7, 0.5, true);
    built.add<Through>({0.0});
    built.join(0, 1);
    const auto graph = built.graph(1024);
    constexpr std::array<std::size_t, 1> blocks{1024};
    const std::vector<double> out = heard(*graph, 1, 4096, blocks);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE_THAT(out[n], WithinAbs(static_cast<double>(n % 7) * 0.5, 1e-9));
    }
}

TEST_CASE("Turning a setting glides, and a gate jumps", "[engine][cv]")
{
    Built built;
    built.add<Through>({0.0});
    Listener& listener = built.add<Listener>({0.0});
    const auto graph = built.graph();
    (void)heard(*graph, 0, 128);
    graph->set(0, 0, 8.0);
    graph->set(1, 0, 10.0);
    const std::vector<double> out = heard(*graph, 0, 480);
    double before = 0.0;
    for (const double value : out) {
        REQUIRE(value - before >= 0.0);
        REQUIRE(value - before < 0.05);
        before = value;
    }
    CHECK(out.back() == 8.0);
    CHECK(listener.starts() == std::vector<std::int64_t>{128});
}

TEST_CASE("An edit while CV runs is heard without a jump", "[engine][cv]")
{
    const auto make = [](bool joined, bool other) {
        Built built;
        built.add<Saw>({}, 100000, 0.0001);
        built.add<Through>({0.0});
        built.add<Through>({other ? 5.0 : 0.0});
        built.join(0, 1);
        if (joined) {
            built.join(2, 1);
        }
        return built.graph();
    };
    auto graph = make(true, true);
    std::vector<double> all = heard(*graph, 1, 1000);
    CHECK_THAT(all.back(), WithinAbs(5.0999, 1e-9));

    SECTION("of something else, which changes nothing")
    {
        auto next = make(true, true);
        next->take_over_from(*graph);
        CHECK(next->now() == 1000);
        const std::vector<double> after = heard(*next, 1, 100);
        for (std::size_t n = 0; n < after.size(); ++n) {
            REQUIRE_THAT(after[n], WithinAbs(5.1 + 0.0001 * static_cast<double>(n), 1e-9));
        }
    }
    SECTION("that takes a cable away")
    {
        auto next = make(false, true);
        next->take_over_from(*graph);
        const std::vector<double> after = heard(*next, 1, 1000);
        double before = all.back();
        for (const double value : after) {
            REQUIRE(std::abs(value - before) < 0.05);
            before = value;
        }
        CHECK_THAT(after.back(), WithinAbs(0.1999, 1e-9));
    }
}

TEST_CASE("Gates more often than there is room for do no harm", "[engine][cv]")
{
    // On every frame for as long as eight blocks, struck again each time.
    std::vector<std::int64_t> starts;
    for (std::int64_t n = 0; n < 8192; ++n) {
        starts.push_back(n);
    }
    Built built;
    built.add<Gates>({}, starts, 3);
    built.add<Through>({0.0});
    built.join(0, 1);
    const auto graph = built.graph(1024);
    constexpr std::array<std::size_t, 1> blocks{1024};
    const std::vector<double> out = heard(*graph, 1, 10240, blocks);
    CHECK(std::ranges::all_of(out, [](double v) { return v >= 0.0 && v <= 10.0; }));
    CHECK(out.back() == 0.0);
}

TEST_CASE("Any patch of modules runs, and is the same in blocks of any size", "[engine][cv]")
{
    for (unsigned seed = 0; seed < 60; ++seed) {
        const auto make = [seed] {
            std::mt19937 random{seed};
            const auto any = [&](int from, int to) {
                return std::uniform_int_distribution<int>{from, to}(random);
            };
            Built built;
            const int modules = any(2, 14);
            for (int n = 0; n < modules; ++n) {
                switch (any(0, 3)) {
                case 0: built.add<Saw>({}, any(3, 900), 0.001 * any(-20, 20)); break;
                case 1: {
                    std::vector<std::int64_t> starts;
                    for (std::int64_t at = any(0, 90); at < 3000; at += any(1, 300)) {
                        starts.push_back(at);
                    }
                    built.add<Gates>({}, std::move(starts), any(1, 80));
                    break;
                }
                default: built.add<Through>({0.1 * any(-20, 20)});
                }
            }
            const int cables = any(1, 24);
            for (int n = 0; n < cables; ++n) {
                const auto to = static_cast<std::size_t>(any(0, modules - 1));
                if (!built.patch.modules[to].module->ports().inputs.empty()) {
                    built.join(static_cast<std::size_t>(any(0, modules - 1)), to,
                               0.05 * any(-20, 20));
                }
            }
            return built;
        };
        Built built = make();
        const std::size_t modules = built.patch.modules.size();
        const auto graph = built.graph(256);
        const auto other = make().graph(256);
        constexpr std::array<std::size_t, 1> whole{256};
        constexpr std::array<std::size_t, 4> parts{19, 1, 130, 64};
        const std::size_t module = seed % modules;
        INFO("seed " << seed);
        CHECK(heard(*graph, module, 3000, whole) == heard(*other, module, 3000, parts));
    }
}

TEST_CASE("A patch that goes nowhere is refused", "[engine][cv]")
{
    Built built;
    built.add<Through>({0.0});
    SECTION("from no module") { built.join(4, 0); }
    SECTION("to no module") { built.join(0, 4); }
    SECTION("to no input")
    {
        built.join(0, 0);
        built.patch.cables.back().input = 1;
    }
    SECTION("from no output")
    {
        built.join(0, 0);
        built.patch.cables.back().output = 1;
    }
    SECTION("an id twice")
    {
        built.add<Through>({0.0});
        built.patch.modules.back().id = 1;
    }
    SECTION("a strength that hangs on itself")
    {
        built.patch.cables.push_back({.id = 5, .from = 1, .to = 5, .to_strength = true});
    }
    CHECK_THROWS_AS(built.graph(), std::invalid_argument);
}

TEST_CASE("A module that sleeps does not run, and is right again once it is awake",
          "[engine][cv][TOOL-38]")
{
    Built built;
    built.add<Saw>({}, 5000, 0.001);
    auto& through = built.add<Through>({});
    built.join(0, 1);
    const auto graph = built.graph(256);
    constexpr std::array<std::size_t, 1> blocks{256};
    const std::vector<double> awake = heard(*graph, 1, 1024, blocks);
    graph->sleep(1, true);
    const int runs = through.runs;
    // Longer than what the graph keeps of a signal.
    const std::vector<double> asleep = heard(*graph, 1, 40960, blocks, 1024);
    CHECK(through.runs == runs);
    CHECK_THAT(asleep.front(), WithinAbs(awake.back(), 0.0011));
    CHECK(asleep.front() == asleep.back());
    graph->sleep(1, false);
    const std::vector<double> again = heard(*graph, 1, 1024, blocks, 41984);
    for (std::size_t n = 0; n < again.size(); ++n) {
        REQUIRE_THAT(again[n],
                     WithinAbs(static_cast<double>((41984 + n) % 5000) * 0.001, 1e-9));
    }
}

TEST_CASE("In stages, a module runs once what it hears of the sound is there",
          "[engine][cv][TOOL-39][FOL-7]")
{
    Built built;
    auto& early = built.add<Through>({1.0});
    auto& later = built.add<Through>({2.0});
    auto& hears_later = built.add<Through>({});
    built.patch.modules[1].stage = 2;
    built.join(1, 2);
    const auto graph = built.graph(256);
    CHECK(graph->stage_of(0) == 0);
    CHECK(graph->stage_of(2) == 2);
    graph->start(256, 0);
    graph->reach(0);
    CHECK(early.runs == 16);
    CHECK(later.runs == 0);
    graph->reach(1);
    CHECK(later.runs == 0);
    graph->reach(2);
    CHECK(later.runs == 16);
    CHECK(hears_later.runs >= 16);
    CHECK(graph->now() == 0);
    graph->finish();
    CHECK(early.runs == 16);
    CHECK(graph->now() == 256);
    std::array<double, 256> values{};
    graph->read(2, 0, values);
    CHECK_THAT(values.back(), WithinAbs(2.0, 1e-9));
}

TEST_CASE("A cable can be late by any number of frames, across an edit too",
          "[engine][cv][FOL-7][RT-2]")
{
    constexpr std::size_t late = 3001;
    const auto make = [] {
        Built built;
        built.add<Saw>({}, 5000, 0.001);
        built.add<Through>({});
        built.join(0, 1);
        built.patch.cables[0].delay = late;
        return built.graph(256);
    };
    const auto graph = make();
    const auto next = make();
    std::array<double, 256> values{};
    CvGraph* now = graph.get();
    for (std::int64_t block = 0; block < 60; ++block) {
        if (block == 30) {
            next->take_over_from(*graph);
            now = next.get();
        }
        now->run(256, 256 * block);
        now->read(1, 0, values);
        for (std::size_t n = 0; n < 256; ++n) {
            const std::int64_t frame =
                256 * block + static_cast<std::int64_t>(n) - static_cast<std::int64_t>(late);
            INFO("frame " << frame);
            REQUIRE_THAT(values[n],
                         WithinAbs(frame < 0 ? 0.0 : static_cast<double>(frame % 5000) * 0.001,
                                   1e-9));
        }
    }
}

TEST_CASE("A cable that closes a loop through the sound is a block late, and holds nothing up",
          "[engine][cv][FOL-8]")
{
    Built built;
    built.add<Through>({});
    built.add<Saw>({}, 5000, 0.001);
    built.patch.modules[1].stage = 3;
    built.join(1, 0);
    built.patch.cables[0].behind = true;
    const auto graph = built.graph(256);
    CHECK(graph->stage_of(0) == 0);
    std::array<double, 256> values{};
    for (std::int64_t block = 0; block < 10; ++block) {
        graph->start(256, 256 * block);
        graph->reach(0);
        graph->read(0, 0, values); // before the other has run
        graph->finish();
        if (block > 0) {
            for (std::size_t n = 0; n < 256; ++n) {
                REQUIRE_THAT(values[n],
                             WithinAbs(static_cast<double>(256 * (block - 1)
                                                           + static_cast<std::int64_t>(n))
                                           * 0.001,
                                       1e-9));
            }
        }
    }
}

namespace {

// From its input, or by itself, in a straight line for as long as it may.
class Straight final : public CvModule {
public:
    explicit Straight(double per_frame) : per_frame_(per_frame) {}
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.inputs = one_input, .outputs = one_output};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        ++runs;
        at_ += per_frame_ * static_cast<double>(stretch.elapsed());
        stretch.lengthen();
        stretch.cut(1000);
        const CvReading in = stretch.in(0);
        stretch.out(0, at_ + in.from,
                    at_ + in.to + per_frame_ * static_cast<double>(stretch.length()));
    }
    int runs = 0;

private:
    double per_frame_;
    double at_ = 0.0;
};

} // namespace

TEST_CASE("What is straight is worked out once for all of it, whatever the block",
          "[engine][cv][TOOL-38][TOOL-39]")
{
    const std::size_t block = GENERATE(16U, 100U, 480U, 1000U);
    CAPTURE(block);
    Built built;
    Straight& rises = built.add<Straight>({}, 0.001);
    Straight& hears = built.add<Straight>({}, 0.0);
    CvTrigger& gate = built.add<CvTrigger>({});
    built.join(0, 1);
    built.join(2, 1);
    built.patch.cables.back().strength = 0.1; // 1 V while it is on
    const auto graph = built.graph(1000);
    gate.press(1500, 1.0);
    gate.let_go(2200);
    std::vector<double> all;
    std::vector<double> part(block);
    while (all.size() < 4000) {
        graph->run(block, static_cast<std::int64_t>(all.size()));
        graph->read(1, 0, part);
        all.insert(all.end(), part.begin(), part.end());
    }
    for (std::size_t n = 0; n < 4000; ++n) {
        INFO("frame " << n);
        REQUIRE_THAT(all[n], WithinAbs(0.001 * static_cast<double>(n)
                                           + (n >= 1500 && n < 2200 ? 1.0 : 0.0),
                                       1e-9));
    }
    CHECK(rises.runs <= 8);
    CHECK(hears.runs <= 16);
}

namespace {

inline constexpr std::array<CvInputPort, 3> three_inputs{};
inline constexpr std::array<CvRange, 2> two_outputs{cv_bipolar, cv_bipolar};

// Two mixes of its inputs, of which the first ends in the limit now and then. It tells the graph
// so, or does not.
class Mixes final : public CvModule {
public:
    explicit Mixes(bool tells) : tells_(tells) {}
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.inputs = three_inputs, .outputs = two_outputs};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        constexpr std::array<std::array<double, 3>, 2> gains{{{1.5, -0.5, 1.0}, {0.0, 0.25, 0.5}}};
        ++runs;
        const bool sums = tells_ && stretch.sums();
        for (std::size_t output = 0; output < gains.size(); ++output) {
            double from = 0.125;
            double to = 0.125;
            for (std::size_t n = 0; n < three_inputs.size(); ++n) {
                const CvReading in = stretch.in(n);
                from += gains[output][n] * in.from;
                to += gains[output][n] * in.to;
                if (sums && stretch.patched(n)) {
                    stretch.gain(output, n, gains[output][n]);
                } else if (sums) {
                    stretch.add(output, gains[output][n] * in.from);
                }
            }
            if (sums) {
                stretch.add(output, 0.125);
            }
            stretch.out(output, from, to);
        }
    }
    int runs = 0;

private:
    bool tells_;
};

} // namespace

TEST_CASE("What only adds up its inputs is worked out without running it, and is the same",
          "[engine][cv][TOOL-2][TOOL-38][TOOL-39]")
{
    const std::size_t output = GENERATE(0U, 1U);
    const double strength = GENERATE(1.0, 4.0); // with which it gets to the limit
    const bool one_signal = GENERATE(true, false);
    const bool loops = GENERATE(false, true);
    CAPTURE(output, strength, one_signal, loops);
    std::array<std::vector<double>, 2> out;
    std::array<int, 2> runs{};
    for (const bool tells : {false, true}) {
        Built built;
        Mixes& mixes = built.add<Mixes>({0.0, 0.0, 0.7}, tells);
        built.add<Saw>({}, 1777, 0.001);
        built.add<Saw>({}, 911, -0.002);
        built.add<Gates>({}, std::vector<std::int64_t>{300, 1000, 1100, 4000}, 250);
        built.add<Through>({0.0});
        built.join(1, 0, strength / 4.0);
        built.join(1, 0, 0.3);
        built.patch.cables.back().input = 1;
        if (one_signal) {
            built.join(4, 0, 0.2); // which stands
        } else {
            built.join(2, 0, -strength / 8.0);
            built.join(3, 0, 0.1);
            built.join(2, 0, 0.2);
            built.patch.cables.back().input = 1;
            built.patch.cables.back().delay = 37;
        }
        if (loops) {
            built.join(0, 0, 0.3);
            built.patch.cables.back().output = 1;
        }
        built.add<Through>({0.5});
        built.join(0, 5);
        built.patch.cables.back().output = output;
        const auto graph = built.graph();
        // Something is set on the way, which glides.
        constexpr std::array<std::size_t, 4> blocks{128, 1, 90, 64};
        out[tells] = heard(*graph, 5, 5000, blocks);
        graph->set(0, 2, -1.0);
        std::vector<double> later = heard(*graph, 5, 2500, blocks, 5000);
        out[tells].insert(out[tells].end(), later.begin(), later.end());
        graph->set(4, 0, 1.5);
        later = heard(*graph, 5, 2500, blocks, 7500);
        out[tells].insert(out[tells].end(), later.begin(), later.end());
        runs[tells] = mixes.runs;
    }
    for (std::size_t n = 0; n < out[0].size(); ++n) {
        INFO("frame " << n);
        REQUIRE_THAT(out[1][n], WithinAbs(out[0][n], 1e-9));
    }
    CHECK(runs[1] < runs[0] / 3);
}

TEST_CASE("An output that is only shown is right at the end of each block",
          "[engine][cv][TOOL-2][TOOL-38]")
{
    const bool cabled = GENERATE(false, true); // then a cable hears it, and it is kept whole
    std::array<std::unique_ptr<CvGraph>, 2> graphs;
    for (const bool only : {false, true}) {
        Built built;
        built.add<Mixes>({0.0, 0.0, 0.7}, true);
        built.add<Saw>({}, 1777, 0.001);
        built.join(1, 0, 0.6);
        built.patch.cables.back().input = 1;
        built.add<Through>({0.0});
        if (cabled) {
            built.join(0, 2);
            built.patch.cables.back().output = 1;
        }
        if (only) {
            built.patch.modules[0].only_shown = {1};
        }
        graphs[only] = built.graph();
    }
    constexpr std::array<std::size_t, 4> blocks{128, 1, 90, 64};
    for (std::size_t n = 0; n < 200; ++n) {
        const std::size_t frames = blocks[n % blocks.size()];
        INFO("block " << n);
        for (const auto& graph : graphs) {
            graph->start(frames, 0);
            graph->finish();
        }
        REQUIRE(graphs[1]->at(0, 1, frames - 1) == graphs[0]->at(0, 1, frames - 1));
        std::array<std::vector<double>, 2> heard_there;
        for (const std::size_t each : {0U, 1U}) {
            heard_there[each].resize(frames);
            graphs[each]->read(2, 0, heard_there[each]);
        }
        REQUIRE(heard_there[1] == heard_there[0]);
    }
}

TEST_CASE("A late cable from an output that was only shown does not start from nothing",
          "[engine][cv][TOOL-2][TOOL-38]")
{
    const auto graph_of = [](bool cabled) {
        Built built;
        built.add<Mixes>({0.0, 0.0, 0.7}, true);
        built.add<Saw>({}, 100000, 0.00001);
        built.join(1, 0, 0.6);
        built.patch.cables.back().input = 1;
        built.add<Through>({0.0});
        if (cabled) {
            built.join(0, 2);
            built.patch.cables.back().output = 1;
            built.patch.cables.back().delay = 700;
        }
        built.patch.modules[0].only_shown = {1};
        return built.graph();
    };
    const auto before = graph_of(false);
    (void)heard(*before, 0, 6400);
    const auto after = graph_of(true);
    after->take_over_from(*before);
    constexpr std::array<std::size_t, 1> blocks{128};
    const std::vector<double> out = heard(*after, 2, 6400, blocks, 6400);
    REQUIRE(std::abs(out.back()) > 0.1);
    for (std::size_t n = 1; n < out.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(std::abs(out[n] - out[n - 1]) < 0.01);
    }
}

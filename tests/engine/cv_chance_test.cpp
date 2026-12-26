// SPDX-License-Identifier: AGPL-3.0-or-later

// What makes other gates of those that come in: Div / Mult and the Bernoulli Gate.

#include "cv_patches.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/bernoulli_gate.hpp>
#include <evenflow/engine/div_mult.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

constexpr std::int64_t apart = 20; // the gates, which are half of that long

std::vector<std::int64_t> starts(std::size_t count)
{
    std::vector<std::int64_t> all;
    for (std::size_t n = 0; n < count; ++n) {
        all.push_back(3 + static_cast<std::int64_t>(n) * apart);
    }
    return all;
}

// The output by which each of so many gates went out, on its own frames; none by none.
template <ModuleKind Kind>
std::vector<std::optional<std::size_t>> ways(const Kind& tool, std::size_t count,
                                             std::uint64_t seed = 1, std::size_t block = 512)
{
    Built built;
    built.add<Gates>({}, starts(count), apart / 2);
    built.add_tool(tool, seed);
    built.join(0, 1);
    const auto graph = built.graph(block);
    std::vector<std::optional<std::size_t>> all(count);
    const std::size_t frames = count * apart;
    std::vector<std::vector<double>> out(tool.output_count(), std::vector<double>(frames));
    for (std::size_t at = 0; at < frames; at += block) {
        const std::size_t now = std::min(block, frames - at);
        graph->run(now, static_cast<std::int64_t>(at));
        for (std::size_t n = 0; n < out.size(); ++n) {
            graph->read(1, n, std::span{out[n]}.subspan(at, now));
        }
    }
    bool on_frame = true;
    for (std::size_t gate = 0; gate < count; ++gate) {
        const std::size_t start = 3 + gate * apart;
        for (std::size_t n = 0; n < out.size(); ++n) {
            if (out[n][start] > 0.0) {
                on_frame = on_frame && !all[gate] && out[n][start - 1] == 0.0
                           && out[n][start + apart / 2 - 1] == cv_gate_volts
                           && out[n][start + apart / 2] == 0.0;
                all[gate] = n;
            }
        }
    }
    CHECK(on_frame);
    return all;
}

std::vector<std::size_t> counted(const std::vector<std::optional<std::size_t>>& ways,
                                 std::size_t outputs)
{
    std::vector<std::size_t> all(outputs);
    for (const auto& way : ways) {
        REQUIRE(way);
        ++all[*way];
    }
    return all;
}

} // namespace

TEST_CASE("Dividing, every so manieth gate goes through", "[engine][cv][TOOL-16]")
{
    for (const auto& [by, shift] :
         {std::pair(2, 0), std::pair(3, 1), std::pair(64, 0), std::pair(5, 7)}) {
        CAPTURE(by, shift);
        const auto out = ways(DivMult{.by = by, .shift = shift}, 200);
        for (int n = 0; n < 200; ++n) {
            INFO(n);
            REQUIRE(out[static_cast<std::size_t>(n)].has_value()
                    == (n >= shift && (n - shift) % by == 0));
        }
    }
    CHECK_THROWS_AS(check_settings(DivMult{.by = 1}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(DivMult{.length = 0.0}), std::invalid_argument);
}

TEST_CASE("After a reset it counts from the next gate, or the one on the same frame",
          "[engine][cv][TOOL-16]")
{
    const auto passed = [](const DivMult& tool) {
        Built built;
        built.add<Gates>({}, starts(20), apart / 2);
        // Between two gates, and on the frame of the twelfth.
        built.add<Gates>({}, std::vector<std::int64_t>{3 + 5 * apart - 4, 3 + 11 * apart}, 2);
        built.add_tool(tool);
        built.join(0, 2);
        built.join(1, 2);
        built.patch.cables.back().input = DivMult::restarts;
        const auto graph = built.graph(400);
        graph->run(400, 0);
        std::vector<int> all;
        for (int n = 0; n < 20; ++n) {
            if (graph->at(2, 0, static_cast<std::size_t>(3 + n * apart)) > 0.0) {
                all.push_back(n);
            }
        }
        return all;
    };
    CHECK(passed({.by = 4}) == std::vector<int>{0, 4, 5, 9, 11, 15, 19});
    CHECK(passed({.by = 2, .shift = 1}) == std::vector<int>{1, 3, 6, 8, 10, 12, 14, 16, 18});
}

namespace {

// Where the gates of module 1 begin, a strike while it is on included, and how many frames it is
// on in all.
struct Struck {
    std::vector<std::size_t> at;
    std::size_t on = 0;
};
Struck struck(const DivMult& tool, const std::vector<std::int64_t>& gates, std::size_t frames,
              std::size_t block)
{
    Built built;
    built.add<Gates>({}, gates, 4);
    built.add_tool(tool);
    built.join(0, 1);
    const auto graph = built.graph(block);
    Struck all;
    for (std::size_t from = 0; from < frames; from += block) {
        graph->run(block, static_cast<std::int64_t>(from));
        std::array<std::size_t, 64> jumps{};
        const std::size_t count = graph->jumps(1, 0, jumps);
        REQUIRE(count <= jumps.size());
        for (std::size_t n = 0; n < count; ++n) {
            const bool again = !all.at.empty() && all.at.back() == from + jumps[n];
            if (graph->at(1, 0, jumps[n]) > 0.0 && !again) {
                all.at.push_back(from + jumps[n]);
            }
        }
        for (std::size_t n = 0; n < block; ++n) {
            all.on += graph->at(1, 0, n) > 0.0 ? 1U : 0U;
        }
    }
    return all;
}

} // namespace

TEST_CASE("Multiplying, so many gates go out for each, evenly over the time between two",
          "[engine][cv][TOOL-16][TOOL-39]")
{
    using Frames = std::vector<std::size_t>;
    const DivMult by_4{.mode = DivMultMode::multiply, .by = 4, .length = 0.25};
    for (const std::size_t block : {64U, 1U, 400U}) {
        CAPTURE(block);
        // The first goes through. Then 100 apart, and 41, which begins them anew.
        const Struck all = struck(by_4, {10, 110, 210, 251}, 400, block);
        CHECK(all.at == Frames{10, 110, 135, 160, 185, 210, 235, 251, 261, 272, 282});
        // 4 of the first, 6 of each 25, and 3 of each 10.25.
        CHECK(all.on == 4U + 4U * 6U + 2U * 6U + 4U * 3U);

        // One that lasts until the next is struck again there.
        DivMult whole = by_4;
        whole.length = 1.0;
        const Struck tied = struck(whole, {10, 110, 210}, 400, block);
        CHECK(tied.at == Frames{10, 110, 135, 160, 185, 210, 235, 260, 285});
        CHECK(tied.on == 4U + 200U);
    }
}

TEST_CASE("After a reset, multiplying waits for two gates again", "[engine][cv][TOOL-16]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{0, 100, 200, 300}, 4);
    built.add<Gates>({}, std::vector<std::int64_t>{120, 200}, 2);
    built.add_tool(DivMult{.mode = DivMultMode::multiply, .by = 2});
    built.join(0, 2);
    built.join(1, 2);
    built.patch.cables.back().input = DivMult::restarts;
    const auto graph = built.graph(400);
    graph->run(400, 0);
    std::vector<std::size_t> begin;
    for (std::size_t n = 0; n < 400; ++n) {
        if (graph->at(2, 0, n) > 0.0 && (n == 0 || graph->at(2, 0, n - 1) == 0.0)) {
            begin.push_back(n);
        }
    }
    CHECK(begin == std::vector<std::size_t>{0, 100, 200, 300, 350});
}

TEST_CASE("A new Div / Mult starts anew with the transport", "[engine][cv][TOOL-16][TOOL-47]")
{
    const TempFolder folder;
    Project project(folder.path(), 0);
    const ModulatorId id = project.add_module(DivMult{});
    REQUIRE(project.amounts().size() == 1);
    CHECK(project.amounts().front().source == ModulationSource{TransportSource{}});
    CHECK(project.amounts().front().destination
          == ModulationDestination{ModulatorSettingDestination{id, DivMult::restarts}});
    (void)project.add_module(BernoulliGate{}); // whose gate is an input like any other
    CHECK(project.amounts().size() == 1);
}

TEST_CASE("A Bernoulli Gate gives Tails as often as Balance says, and the same each time",
          "[engine][cv][TOOL-17][TOOL-7]")
{
    constexpr std::size_t gates = 10'000;
    for (const double balance : {0.3, 0.5, 0.95}) {
        CAPTURE(balance);
        const BernoulliGate tool{.balance = balance};
        const auto all = ways(tool, gates);
        const std::vector<std::size_t> each = counted(all, BernoulliGate::outputs);
        CHECK(std::abs(static_cast<double>(each[BernoulliGate::tails]) / gates - balance) < 0.02);
        CHECK(ways(tool, gates, 1, 64) == all);
        CHECK(ways(tool, gates, 2) != all);
        CHECK(ways(BernoulliGate{.balance = balance, .sequence = 1}, gates) != all);
    }
    for (const auto& way : ways(BernoulliGate{.balance = 1.0}, 1000)) {
        REQUIRE(way == BernoulliGate::tails);
    }
    for (const auto& way : ways(BernoulliGate{.balance = 0.0}, 1000)) {
        REQUIRE(way == BernoulliGate::heads);
    }
}

TEST_CASE("With Change sides the draw is whether to go on to the other output",
          "[engine][cv][TOOL-18]")
{
    const auto sides = ways(BernoulliGate{.balance = 1.0, .change_sides = true}, 100);
    for (std::size_t n = 0; n < sides.size(); ++n) {
        CHECK(sides[n] == (n + 1) % 2);
    }
    for (const auto& way : ways(BernoulliGate{.balance = 0.0, .change_sides = true}, 100)) {
        CHECK(way == BernoulliGate::heads);
    }
    // Over a quarter of the time.
    const auto some = ways(BernoulliGate{.balance = 0.25, .change_sides = true}, 10'000);
    std::size_t changed = 0;
    for (std::size_t n = 1; n < some.size(); ++n) {
        changed += some[n] != some[n - 1] ? 1U : 0U;
    }
    CHECK(std::abs(static_cast<double>(changed) / 10'000.0 - 0.25) < 0.02);
}

TEST_CASE("With Stay on an output is on until the other is chosen", "[engine][cv][TOOL-18]")
{
    Built built;
    built.add<Gates>({}, starts(200), apart / 2);
    built.add_tool(BernoulliGate{.stay_on = true});
    built.join(0, 1);
    const auto graph = built.graph(4000);
    graph->run(4000, 0);
    std::size_t changes = 0;
    for (std::size_t frame = 0; frame < 4000; ++frame) {
        INFO(frame);
        const bool heads = graph->at(1, BernoulliGate::heads, frame) > 0.0;
        const bool tails = graph->at(1, BernoulliGate::tails, frame) > 0.0;
        REQUIRE((frame < 3 ? !heads && !tails : heads != tails));
        if (frame > 3 && heads != (graph->at(1, BernoulliGate::heads, frame - 1) > 0.0)) {
            REQUIRE((frame - 3) % apart == 0);
            ++changes;
        }
    }
    CHECK(changes > 60);
}

TEST_CASE("A Bernoulli Gate draws the same again from each start of the transport",
          "[engine][cv][TOOL-7][TOOL-17]")
{
    Built built;
    built.add<Gates>({}, starts(400), apart / 2);
    built.add_tool(BernoulliGate{});
    built.join(0, 1);
    const auto graph = built.graph(4000);
    const auto drawn = [&](bool starts_here) {
        ModulationTime time{.seconds_per_frame = 1.0 / 48000.0, .ticks_per_frame = 3.5};
        time.playing = true;
        time.starts = starts_here;
        graph->run(4000, 0, time);
        std::vector<std::size_t> all;
        for (std::size_t gate = 0; gate < 200; ++gate) {
            for (std::size_t n = 0; n < BernoulliGate::outputs; ++n) {
                if (graph->at(1, n, 3 + gate * apart) > 0.0) {
                    all.push_back(n);
                }
            }
        }
        REQUIRE(all.size() == 200);
        return all;
    };
    const auto first = drawn(true);
    CHECK(drawn(true) == first);
}

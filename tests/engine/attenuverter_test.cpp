// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/attenuverter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

using Channel = Attenuverter::Channel;
constexpr std::array<std::size_t, 3> blocks{64, 1, 100};

} // namespace

TEST_CASE("An Attenuverter turns down, turns over and moves what comes in",
          "[engine][cv][TOOL-8][TOOL-9]")
{
    struct Row {
        double in;
        double level;
        double offset; // of Mix
        double out;
        double mix;
    };
    constexpr std::array<Row, 9> table{{{3.0, 1.0, 0.0, 3.0, 3.0},
                                        {3.0, -1.0, 0.0, -3.0, -3.0}, // an Inverter
                                        {3.0, 0.5, 0.0, 1.5, 1.5},
                                        {-4.0, -0.25, 0.0, 1.0, 1.0},
                                        {3.0, 0.0, 0.0, 0.0, 0.0},
                                        {3.0, 1.0, 2.0, 3.0, 5.0},
                                        {3.0, -1.0, -7.0, -3.0, -10.0},
                                        {8.0, 1.0, 5.0, 8.0, 10.0}, // the limit
                                        {-8.0, 1.0, -5.0, -8.0, -10.0}}};
    for (const Row& row : table) {
        CAPTURE(row.in, row.level, row.offset);
        for (const bool turns_over : {false, true}) {
            if (!turns_over && row.level < 0.0) {
                continue;
            }
            Built built;
            built.add_tool(Attenuverter{
                .offset = row.offset,
                .channels = {{.input = row.in, .level = row.level, .turns_over = turns_over}}});
            const auto graph = built.graph();
            graph->run(100, 0);
            for (const std::size_t frame : {0U, 99U}) {
                CHECK_THAT(graph->at(0, Attenuverter::mix, frame), WithinAbs(row.mix, 1e-12));
                CHECK_THAT(graph->at(0, Attenuverter::output(0), frame),
                           WithinAbs(row.out, 1e-12));
            }
        }
    }
}

TEST_CASE("A level goes from nothing to all, or from all turned over", "[engine][cv][TOOL-8]")
{
    constexpr std::size_t level = std::size_t{Attenuverter::channel} + Channel::by;
    constexpr std::size_t second = level + Channel::count;
    Attenuverter tool{.channels = {{}, {.turns_over = true}}};
    CHECK(tool.settings()[level].min == 0.0);
    CHECK(tool.settings()[second].min == -1.0);
    set_modulator_setting(tool, level, -0.5);
    set_modulator_setting(tool, second, -0.5);
    CHECK(tool.channels[0].level == 0.0);
    CHECK(tool.channels[1].level == -0.5);
    // One that no longer turns over is at nothing, not beyond its end.
    set_modulator_setting(tool, second + 1, 0.0);
    CHECK(tool.channels[1].level == 0.0);
    CHECK_THROWS_AS(check_settings(Attenuverter{.channels = {{.level = -0.5}}}),
                    std::invalid_argument);

    // CV goes over all of the way (TOOL-44): 5 V over half of it.
    for (const bool turns_over : {false, true}) {
        CAPTURE(turns_over);
        Built built;
        built.add_tool(Attenuverter{.offset = 5.0});
        built.add_tool(Attenuverter{.channels = {{.input = 4.0,
                                                  .level = turns_over ? -1.0 : 0.0,
                                                  .turns_over = turns_over}}});
        built.join(0, 1);
        built.patch.cables.back().input = level;
        built.patch.cables.back().per_volt = 0.1;
        const auto graph = built.graph();
        graph->run(64, 0);
        CHECK_THAT(graph->at(1, 0, 63), WithinAbs(turns_over ? 0.0 : 2.0, 1e-12));
    }

    const Attenuverter made;
    CHECK(made.channels == std::vector<Channel>(4, Channel{.level = 1.0, .turns_over = false}));
}

TEST_CASE("A channel leaves Mix over a few milliseconds when its output is patched, and keeps its "
          "place when others come and go",
          "[engine][cv][TOOL-9]")
{
    const auto graph_of = [](std::size_t channels, double first_left_out) {
        Built built;
        Attenuverter tool{.channels = std::vector<Channel>(channels)};
        tool.channels[0].input = 3.0;
        tool.channels[1].input = 1.0;
        built.add_tool(tool);
        std::vector<double>& settings = built.patch.modules.back().settings;
        settings.resize(settings.size() + channels);
        settings[settings.size() - channels] = first_left_out;
        return built.graph(4800);
    };
    std::vector<double> mix(4800);
    const auto from = graph_of(2, 0.0);
    from->run(100, 0);
    CHECK_THAT(from->at(0, 0, 99), WithinAbs(4.0, 1e-12));

    const auto patched = graph_of(2, 1.0);
    patched->take_over_from(*from);
    patched->run(4800, 100);
    patched->read(0, Attenuverter::mix, mix);
    CHECK_THAT(mix.back(), WithinAbs(1.0, 1e-12));
    double before = 4.0;
    for (const double now : mix) {
        REQUIRE(now <= before + 1e-9);
        REQUIRE(before - now < 0.1); // 3 V in one step would click
        before = now;
    }

    // With two channels more the first is still left out, all along.
    const auto more = graph_of(4, 1.0);
    more->take_over_from(*patched);
    more->run(4800, 4900);
    more->read(0, Attenuverter::mix, mix);
    for (const double now : mix) {
        REQUIRE_THAT(now, WithinAbs(1.0, 1e-9));
    }
}

TEST_CASE("Through three Attenuverters a gate is on the same frame, and a slope is cut at the "
          "limit",
          "[engine][cv][TOOL-5][TOOL-8][TOOL-39][TOOL-42]")
{
    // 0 or 10 V, turned over, moved up and turned over again: from -4 to 1 V.
    const auto chain = [](Built& built) {
        built.add_tool(Attenuverter{.channels = {{.level = -1.0, .turns_over = true}}});
        built.add_tool(Attenuverter{.offset = 4.0, .channels = {{.level = 0.5}}});
        built.add_tool(Attenuverter{.channels = {{.level = -1.0, .turns_over = true}}});
        for (const std::size_t n : {0U, 1U, 2U}) {
            built.join(n, n + 1);
            built.patch.cables.back().input = Attenuverter::channel;
        }
    };
    {
        Built built;
        built.add<Gates>({}, std::vector<std::int64_t>{333}, 50);
        chain(built);
        const auto graph = built.graph();
        const std::vector<double> out = heard(*graph, 3, 1000, blocks);
        for (std::size_t n = 0; n < out.size(); ++n) {
            INFO(n);
            REQUIRE_THAT(out[n], WithinAbs(n >= 333 && n < 383 ? 1.0 : -4.0, 1e-9));
        }
    }
    {
        // 0.01 V a frame, and 5 V on top: at the limit from frame 500 on.
        Built built;
        built.add<Saw>({}, 900, 0.01);
        built.add_tool(Attenuverter{.offset = 5.0});
        built.join(0, 1);
        built.patch.cables.back().input = Attenuverter::channel;
        const auto graph = built.graph();
        const std::vector<double> out = heard(*graph, 1, 900, blocks);
        for (std::size_t n = 0; n < out.size(); ++n) {
            INFO(n);
            // At most a point is rounded off.
            REQUIRE_THAT(out[n], WithinAbs(std::min(10.0, 5.0 + 0.01 * static_cast<double>(n)),
                                           0.05));
        }
    }
}

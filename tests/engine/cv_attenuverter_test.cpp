// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_attenuverter.hpp>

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
        Channel channel;
        double out;
    };
    constexpr std::array<Row, 9> table{{{3.0, {}, 3.0},
                                        {3.0, {.level = -1.0}, -3.0}, // an Inverter
                                        {3.0, {.level = 0.5}, 1.5},
                                        {-4.0, {.level = -0.25}, 1.0},
                                        {3.0, {.level = 0.0}, 0.0},
                                        {3.0, {.offset = 2.0}, 5.0},
                                        {3.0, {.level = -1.0, .offset = -7.0}, -10.0},
                                        {8.0, {.offset = 5.0}, 10.0},     // the limit
                                        {-8.0, {.offset = -5.0}, -10.0}}};
    for (const Row& row : table) {
        CAPTURE(row.in, row.channel.level, row.channel.offset);
        Built built;
        std::vector<double> settings = CvAttenuverter::settings_of({.channels = {row.channel}});
        settings[CvAttenuverter::signal] = row.in;
        built.add<CvAttenuverter>(settings, 1U);
        const auto graph = built.graph();
        graph->run(100, 0);
        CHECK_THAT(graph->at(0, 0, 0), WithinAbs(row.out, 1e-12));
        CHECK_THAT(graph->at(0, 0, 99), WithinAbs(row.out, 1e-12));
        CHECK_THAT(graph->at(0, 1, 99), WithinAbs(row.out, 1e-12)); // of the channel
    }
    CHECK_THROWS_AS(CvAttenuverter(0), std::invalid_argument);
    CHECK_THROWS_AS(CvAttenuverter(9), std::invalid_argument);
}

TEST_CASE("Each channel of an Attenuverter has its output, and Mix is the sum",
          "[engine][cv][TOOL-8]")
{
    std::vector<Channel> channels;
    double sum = 0.0;
    for (std::size_t n = 0; n < Attenuverter::max_channels; ++n) {
        channels.push_back({.level = 0.1 * static_cast<double>(n), .offset = 0.25});
        sum += 0.1 * static_cast<double>(n) + 0.25;
    }
    std::vector<double> settings = CvAttenuverter::settings_of({.channels = channels});
    for (std::size_t n = 0; n < channels.size(); ++n) {
        settings[CvAttenuverter::input(n, CvAttenuverter::signal)] = 1.0;
    }
    Built built;
    built.add<CvAttenuverter>(settings, channels.size());
    const auto graph = built.graph();
    graph->run(64, 0);
    for (std::size_t n = 0; n < channels.size(); ++n) {
        CHECK_THAT(graph->at(0, CvAttenuverter::output(n), 63), WithinAbs(0.1 * static_cast<double>(n) + 0.25, 1e-12));
    }
    CHECK_THAT(graph->at(0, CvAttenuverter::mix, 63), WithinAbs(sum, 1e-12));
}

TEST_CASE("Through three Attenuverters a gate is on the same frame, and a slope is cut at the "
          "limit",
          "[engine][cv][TOOL-5][TOOL-8][TOOL-39][TOOL-42]")
{
    // 0 or 10 V, turned over, moved up and turned over again: from -4 to 1 V.
    const auto chain = [](Built& built) {
        built.add<CvAttenuverter>(CvAttenuverter::settings_of({.channels = {{.level = -1.0}}}), 1U);
        built.add<CvAttenuverter>(CvAttenuverter::settings_of({.channels = {{.level = 0.5, .offset = 4.0}}}),
                                  1U);
        built.add<CvAttenuverter>(CvAttenuverter::settings_of({.channels = {{.level = -1.0}}}), 1U);
        built.join(0, 1);
        built.join(1, 2);
        built.join(2, 3);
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
        built.add<CvAttenuverter>(CvAttenuverter::settings_of({.channels = {{.offset = 5.0}}}), 1U);
        built.join(0, 1);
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

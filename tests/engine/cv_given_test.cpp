// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_given.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

TEST_CASE("What is given for each frame goes on as it is, and stays where nothing is",
          "[engine][cv][CV-17][TOOL-38]")
{
    Built built;
    CvGiven& given = built.add<CvGiven>({}, cv_bipolar, 5.0);
    built.add<Through>({});
    built.join(0, 1);
    const auto graph = built.graph(200);
    std::vector<double> in(2000);
    for (std::size_t n = 0; n < in.size(); ++n) {
        // Steps, a glide, and stillness.
        in[n] = n < 700 ? static_cast<double>((n / 37) % 3) * 0.5 - 0.5
                : n < 1400 ? static_cast<double>(n - 700) / 700.0
                           : 0.25;
    }
    std::vector<double> out(in.size());
    constexpr std::array<std::size_t, 4> blocks{200, 1, 64, 33};
    std::size_t at = 0;
    for (std::size_t n = 0; at < in.size(); ++n) {
        const std::size_t block = std::min(blocks[n % blocks.size()], in.size() - at);
        given.give(in.data() + at, block, graph->now());
        graph->run(block, graph->now());
        graph->read(1, 0, std::span{out}.subspan(at, block));
        at += block;
    }
    for (std::size_t n = 0; n < in.size(); ++n) {
        INFO("frame " << n);
        REQUIRE_THAT(out[n], Catch::Matchers::WithinAbs(5.0 * in[n], 1e-9));
    }
    given.give(nullptr, 0, graph->now());
    std::array<double, 200> still{};
    graph->run(200, graph->now());
    graph->read(1, 0, still);
    CHECK(still.front() == 1.25);
    CHECK(still.back() == 1.25);
}

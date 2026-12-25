// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_random.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 1> blocks{256};
// A step is 4800 frames.
constexpr double rate = 10.0;

std::unique_ptr<CvGraph> graph_of(const RandomModulator& random,
                                  std::vector<std::int64_t> resets = {}, std::uint64_t seed = 3)
{
    Built built;
    built.add<CvRandom>(CvRandom::settings_of(random), random, seed, cv_bipolar);
    built.add<Gates>({}, std::move(resets), 10);
    built.join(1, 0);
    built.patch.cables.back().input = CvRandom::reset;
    return built.graph(256);
}

double largest_step(const std::vector<double>& all, double before)
{
    double most = 0.0;
    for (const double value : all) {
        most = std::max(most, std::abs(value - before));
        before = value;
    }
    return most;
}

RandomModulator free(RandomAlgorithm algorithm)
{
    return {.algorithm = algorithm, .synced = false, .rate_hz = rate};
}

} // namespace

TEST_CASE("Hold takes a new value on the frame of each step, and Glide goes there",
          "[engine][cv][RND-1][RND-3][TOOL-39]")
{
    RandomModulator random = free(RandomAlgorithm::hold);
    const std::vector<double> out = heard(*graph_of(random), 0, 48000, blocks);
    std::vector<std::size_t> jumps;
    for (std::size_t n = 1; n < out.size(); ++n) {
        if (out[n] != out[n - 1]) {
            jumps.push_back(n);
        }
    }
    CHECK(jumps == std::vector<std::size_t>{4800, 9600, 14400, 19200, 24000, 28800, 33600, 38400,
                                            43200});
    random.glide = 0.5;
    const std::vector<double> gliding = heard(*graph_of(random), 0, 48000, blocks);
    for (std::size_t step = 1; step < 10; ++step) {
        const std::size_t at = 4800 * step;
        INFO("step " << step);
        CHECK_THAT(gliding[at + 1200], WithinAbs(0.5 * (out[at - 1] + out[at]), 1e-5));
        CHECK_THAT(gliding[at + 2401], WithinAbs(out[at], 1e-9));
    }
}

TEST_CASE("Random motion is smooth, and goes to nearly all of its range",
          "[engine][cv][RND-1][RND-4]")
{
    const RandomAlgorithm algorithm =
        GENERATE(RandomAlgorithm::drift, RandomAlgorithm::wander, RandomAlgorithm::turbulence);
    RandomModulator random = free(algorithm);
    random.step_size = 1.0;
    const std::vector<double> out = heard(*graph_of(random), 0, 480000, blocks);
    // The steepest is 1.5 times 10 V in a step, and in Turbulence's fastest layer more.
    CHECK(largest_step(out, out.front()) < 0.0125);
    CHECK(*std::ranges::max_element(out) > 3.0);
    CHECK(*std::ranges::max_element(out) <= 5.0);
    CHECK(*std::ranges::min_element(out) < -3.0);
    CHECK(*std::ranges::min_element(out) >= -5.0);
}

TEST_CASE("Wander goes no further in a step than Step Size", "[engine][cv][RND-4]")
{
    RandomModulator random = free(RandomAlgorithm::wander);
    random.step_size = 0.1;
    const std::vector<double> out = heard(*graph_of(random), 0, 480000, blocks);
    for (std::size_t step = 1; step < 100; ++step) {
        CHECK(std::abs(out[4800 * step] - out[4800 * (step - 1)]) <= 1.0 + 1e-6);
    }
}

TEST_CASE("Random values are the same each time, and others for another seed or sequence",
          "[engine][cv][RND-5][RND-8][TOOL-7]")
{
    RandomModulator random = free(GENERATE(RandomAlgorithm::drift, RandomAlgorithm::wander,
                                           RandomAlgorithm::turbulence, RandomAlgorithm::hold));
    const std::vector<double> out = heard(*graph_of(random), 0, 30000, blocks);
    CHECK(heard(*graph_of(random), 0, 30000, blocks) == out);
    CHECK(heard(*graph_of(random, {}, 4), 0, 30000, blocks) != out);
    // A gate starts them anew.
    const std::vector<double> twice = heard(*graph_of(random, {10007}), 0, 40007, blocks);
    double apart = 0.0;
    for (std::size_t n = 0; n < out.size(); ++n) {
        apart = std::max(apart, std::abs(twice[10007 + n] - out[n]));
    }
    CHECK(apart < 0.01);
    random.sequence = 1;
    CHECK(heard(*graph_of(random), 0, 30000, blocks) != out);
}

TEST_CASE("Synced, a place in the song has the same random value however it was got to",
          "[engine][cv][RND-2][RND-6]")
{
    RandomModulator random{.algorithm = GENERATE(RandomAlgorithm::drift, RandomAlgorithm::hold,
                                                 RandomAlgorithm::turbulence)};
    const std::vector<double> whole =
        heard(*graph_of(random), 0, 96000, blocks, 0, {.playing = true});
    const std::vector<double> later =
        heard(*graph_of(random), 0, 48000, blocks, 48000, {.playing = true, .frame = 48000});
    for (std::size_t n = 0; n < later.size(); n += 100) {
        REQUIRE_THAT(later[n], WithinAbs(whole[48000 + n], 1e-6));
    }
}

TEST_CASE("Random goes on without a click where the song jumps or it changes",
          "[engine][cv][RND-6][RND-7][RND-8]")
{
    RandomModulator random{.algorithm = GENERATE(RandomAlgorithm::drift, RandomAlgorithm::wander,
                                                 RandomAlgorithm::hold)};
    random.glide = 1.0;
    const auto graph = graph_of(random);
    const double before = heard(*graph, 0, 30000, blocks, 0, {.playing = true}).back();
    // 10 V in 5 ms.
    constexpr double most = 0.042;
    SECTION("the song jumps")
    {
        CHECK(largest_step(
                  heard(*graph, 0, 30000, blocks, 90000, {.playing = true, .frame = 90000}), before)
              < most);
    }
    SECTION("another algorithm")
    {
        graph->set(0, CvRandom::algorithm, random.algorithm == RandomAlgorithm::drift ? 0.125 : 0.0);
        CHECK(largest_step(
                  heard(*graph, 0, 30000, blocks, 30000, {.playing = true, .frame = 30000}), before)
              < most);
    }
    SECTION("reseeded")
    {
        random.sequence = 5;
        const auto next = graph_of(random);
        next->take_over_from(*graph);
        CHECK(largest_step(
                  heard(*next, 0, 30000, blocks, 30000, {.playing = true, .frame = 30000}), before)
              < most);
    }
}

TEST_CASE("Another voltage as it starts anew draws other values", "[engine][cv][VOX-1][RND-5]")
{
    const RandomModulator random =
        free(GENERATE(RandomAlgorithm::drift, RandomAlgorithm::wander, RandomAlgorithm::hold));
    const auto starts = [&](double volts) {
        const auto graph = graph_of(random, {16});
        graph->set(0, CvRandom::draw, volts);
        return heard(*graph, 0, 20000, blocks);
    };
    CHECK(starts(1.0) == starts(1.0));
    CHECK(starts(1.0) != starts(1.01));
}

TEST_CASE("Random is the same in blocks of any size", "[engine][cv][TOOL-39]")
{
    const RandomModulator random =
        free(GENERATE(RandomAlgorithm::drift, RandomAlgorithm::wander,
                      RandomAlgorithm::turbulence, RandomAlgorithm::hold, RandomAlgorithm::bell,
                      RandomAlgorithm::shuffle, RandomAlgorithm::loop, RandomAlgorithm::bursts,
                      RandomAlgorithm::chaos));
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    CHECK(heard(*graph_of(random, {333}), 0, 20000, blocks)
          == heard(*graph_of(random, {333}), 0, 20000, other));
}

namespace {

// What it has in the middle of each step.
std::vector<double> values_of(CvGraph& graph, std::size_t steps)
{
    const std::vector<double> out = heard(graph, 0, steps * 4800, blocks);
    std::vector<double> all;
    for (std::size_t n = 0; n < steps; ++n) {
        all.push_back(out[n * 4800 + 2400]);
    }
    return all;
}

} // namespace

TEST_CASE("Bell is near the middle more often than Hold", "[engine][cv][TOOL-71]")
{
    const auto near = [](RandomAlgorithm algorithm) {
        const std::vector<double> all = values_of(*graph_of(free(algorithm)), 400);
        return std::ranges::count_if(all, [](double volts) { return std::abs(volts) < 2.5; });
    };
    CHECK(near(RandomAlgorithm::hold) > 160); // half of 400 or so
    CHECK(near(RandomAlgorithm::hold) < 240);
    CHECK(near(RandomAlgorithm::bell) > 300);
}

TEST_CASE("Shuffle goes through all its values before any comes again", "[engine][cv][TOOL-71]")
{
    RandomModulator random = free(RandomAlgorithm::shuffle);
    random.values = GENERATE(1, 2, 3, 8, 64); // of one there is nothing to shuffle, so it has two
    const auto count = static_cast<std::size_t>(std::max(2, random.values));
    const std::vector<double> all = values_of(*graph_of(random), 4 * count);
    for (std::size_t round = 0; round < 4; ++round) {
        std::vector<double> these(all.begin() + static_cast<std::ptrdiff_t>(round * count),
                                  all.begin() + static_cast<std::ptrdiff_t>((round + 1) * count));
        std::ranges::sort(these);
        for (std::size_t n = 0; n < count; ++n) {
            INFO(round << " " << n);
            REQUIRE_THAT(these[n], WithinAbs(-5.0 + 10.0 * static_cast<double>(n)
                                                        / static_cast<double>(count - 1),
                                             1e-9));
        }
    }
    CHECK(std::ranges::adjacent_find(all) == all.end());
}

TEST_CASE("Loop repeats its pattern, which changes as much as it is let", "[engine][cv][TOOL-71]")
{
    RandomModulator random = free(RandomAlgorithm::loop);
    random.values = 5;
    const auto changed = [&](double change) {
        random.change = change;
        const std::vector<double> all = values_of(*graph_of(random), 200);
        std::size_t others = 0;
        for (std::size_t n = 5; n < all.size(); ++n) {
            others += all[n] != all[n - 5] ? 1U : 0U;
        }
        return others;
    };
    CHECK(changed(0.0) == 0);
    CHECK(changed(1.0) == 195);
    CHECK(changed(0.3) > 35);
    CHECK(changed(0.3) < 85);

    // What it has become stays when Change goes to 0, also when a gate starts it again.
    random.change = 1.0;
    const auto graph = graph_of(random, {4800 * 20 + 7});
    const std::vector<double> before = values_of(*graph, 10);
    graph->set(0, CvRandom::change, 0.0);
    // The step that begins as the setting moves can still draw a value.
    const std::vector<double> after = values_of(*graph, 10);
    CHECK(std::equal(after.begin() + 1, after.begin() + 5, before.begin() + 6));
    CHECK(std::equal(after.begin(), after.begin() + 5, after.begin() + 5));
    const std::vector<double> again = values_of(*graph, 5);
    CHECK(std::equal(again.begin(), again.end(), after.begin()));
}

TEST_CASE("Bursts stands still but for some of its steps", "[engine][cv][TOOL-71]")
{
    RandomModulator random = free(RandomAlgorithm::bursts);
    const auto moving = [&](double density) {
        random.density = density;
        const std::vector<double> out = heard(*graph_of(random), 0, 200 * 4800, blocks);
        std::size_t steps = 0;
        for (std::size_t n = 0; n < 200; ++n) {
            std::size_t jumps = 0;
            for (std::size_t frame = 1; frame < 4800; ++frame) {
                jumps += out[n * 4800 + frame] != out[n * 4800 + frame - 1] ? 1U : 0U;
            }
            CHECK((jumps == 0 || jumps == 7)); // 8 values, the first with the step
            steps += jumps > 0 ? 1U : 0U;
        }
        return steps;
    };
    CHECK(moving(0.0) == 0);
    CHECK(moving(0.25) > 30);
    CHECK(moving(0.25) < 70);
    CHECK(moving(1.0) == 200);
}

TEST_CASE("Chaos circles round both sides without a jump", "[engine][cv][TOOL-71]")
{
    const std::vector<double> out =
        heard(*graph_of(free(RandomAlgorithm::chaos)), 0, 100 * 4800, blocks);
    CHECK(largest_step(out, out.front()) < 0.05); // of 10 V
    std::size_t turns = 0;
    std::size_t sides = 0;
    for (std::size_t n = 2; n < out.size(); ++n) {
        turns += out[n - 1] > out[n - 2] && out[n] <= out[n - 1] ? 1U : 0U;
        sides += (out[n] > 0.0) != (out[n - 1] > 0.0) ? 1U : 0U;
    }
    CHECK(turns > 60); // about one a step
    CHECK(turns < 140);
    CHECK(sides > 10);
    CHECK(sides < turns);
    CHECK(std::ranges::max(out) > 3.0);
    CHECK(std::ranges::min(out) < -3.0);
}

TEST_CASE("Each algorithm is the same whenever the Project is played, and changes without a click",
          "[engine][cv][RND-5][RND-7][TOOL-71]")
{
    RandomModulator random{.algorithm = GENERATE(RandomAlgorithm::bell, RandomAlgorithm::shuffle,
                                                 RandomAlgorithm::loop, RandomAlgorithm::bursts,
                                                 RandomAlgorithm::chaos)};
    random.change = 0.5;
    const auto first = graph_of(random);
    const std::vector<double> once = heard(*first, 0, 48000, blocks);
    CHECK(heard(*graph_of(random), 0, 48000, blocks) == once);

    const auto next = graph_of(RandomModulator{.algorithm = RandomAlgorithm::drift});
    next->take_over_from(*first);
    const std::vector<double> after = heard(*next, 0, 1000, blocks, 48000);
    CHECK(largest_step(after, once.back()) < 0.2);
}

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

RandomModulator free(RandomCharacter character)
{
    return {.character = character, .synced = false, .rate_hz = rate};
}

} // namespace

TEST_CASE("Hold takes a new value on the frame of each step, and Glide goes there",
          "[engine][cv][RND-1][RND-3][TOOL-39]")
{
    RandomModulator random = free(RandomCharacter::hold);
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
    const RandomCharacter character =
        GENERATE(RandomCharacter::drift, RandomCharacter::wander, RandomCharacter::turbulence);
    RandomModulator random = free(character);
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
    RandomModulator random = free(RandomCharacter::wander);
    random.step_size = 0.1;
    const std::vector<double> out = heard(*graph_of(random), 0, 480000, blocks);
    for (std::size_t step = 1; step < 100; ++step) {
        CHECK(std::abs(out[4800 * step] - out[4800 * (step - 1)]) <= 1.0 + 1e-6);
    }
}

TEST_CASE("Random values are the same each time, and others for another seed or sequence",
          "[engine][cv][RND-5][RND-8][TOOL-7]")
{
    RandomModulator random = free(GENERATE(RandomCharacter::drift, RandomCharacter::wander,
                                           RandomCharacter::turbulence, RandomCharacter::hold));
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
    RandomModulator random{.character = GENERATE(RandomCharacter::drift, RandomCharacter::hold,
                                                 RandomCharacter::turbulence)};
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
    RandomModulator random{.character = GENERATE(RandomCharacter::drift, RandomCharacter::wander,
                                                 RandomCharacter::hold)};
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
    SECTION("another character")
    {
        graph->set(0, CvRandom::character, random.character == RandomCharacter::drift ? 0.34 : 0.0);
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
        free(GENERATE(RandomCharacter::drift, RandomCharacter::wander, RandomCharacter::hold));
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
        free(GENERATE(RandomCharacter::drift, RandomCharacter::wander,
                      RandomCharacter::turbulence, RandomCharacter::hold));
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    CHECK(heard(*graph_of(random, {333}), 0, 20000, blocks)
          == heard(*graph_of(random, {333}), 0, 20000, other));
}

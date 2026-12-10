// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/launch_quantization.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

using evenflow::engine::LaunchQuantization;
using evenflow::engine::next_launch_boundary;
using evenflow::engine::QuantizationGrid;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick four_four_bar = 4 * quarter;
constexpr Tick three_eight_bar = 3 * quarter / 2;

constexpr LaunchQuantization straight(QuantizationGrid grid)
{
    return {.grid = grid, .triplet = false};
}

constexpr LaunchQuantization triplet(QuantizationGrid grid)
{
    return {.grid = grid, .triplet = true};
}

} // namespace

TEST_CASE("The default launch quantization is one bar", "[engine][TR-10]")
{
    constexpr LaunchQuantization quantization;
    CHECK(quantization.grid == QuantizationGrid::one_bar);
    CHECK_FALSE(quantization.triplet);
    CHECK(quantization.step(four_four_bar) == four_four_bar);
}

TEST_CASE("Bar values are whole bars of the signature", "[engine][TR-10][TR-12]")
{
    CHECK(straight(QuantizationGrid::eight_bars).step(four_four_bar) == 8 * four_four_bar);
    CHECK(straight(QuantizationGrid::four_bars).step(four_four_bar) == 4 * four_four_bar);
    CHECK(straight(QuantizationGrid::two_bars).step(four_four_bar) == 2 * four_four_bar);
    CHECK(straight(QuantizationGrid::one_bar).step(four_four_bar) == four_four_bar);
    CHECK(straight(QuantizationGrid::one_bar).step(three_eight_bar) == three_eight_bar);
    CHECK(straight(QuantizationGrid::two_bars).step(three_eight_bar) == 2 * three_eight_bar);
}

TEST_CASE("Note values do not depend on the signature", "[engine][TR-10]")
{
    const Tick bar = GENERATE(four_four_bar, three_eight_bar);
    CHECK(straight(QuantizationGrid::half_note).step(bar) == 2 * quarter);
    CHECK(straight(QuantizationGrid::quarter_note).step(bar) == quarter);
    CHECK(straight(QuantizationGrid::eighth_note).step(bar) == quarter / 2);
    CHECK(straight(QuantizationGrid::sixteenth_note).step(bar) == quarter / 4);
    CHECK(straight(QuantizationGrid::thirty_second_note).step(bar) == quarter / 8);
}

TEST_CASE("Triplet values land on exact ticks", "[engine][TR-10][TR-12]")
{
    // Three in the time of two: exact, because 80 640 divides by 3 twice.
    CHECK(triplet(QuantizationGrid::quarter_note).step(four_four_bar) == 53'760);
    CHECK(triplet(QuantizationGrid::eighth_note).step(four_four_bar) == 26'880);
    CHECK(triplet(QuantizationGrid::sixteenth_note).step(four_four_bar) == 13'440);
    CHECK(triplet(QuantizationGrid::thirty_second_note).step(four_four_bar) == 6'720);
    CHECK(triplet(QuantizationGrid::half_note).step(four_four_bar) == 107'520);
    CHECK(triplet(QuantizationGrid::one_bar).step(four_four_bar) == 215'040);
    CHECK(triplet(QuantizationGrid::eight_bars).step(four_four_bar) == 8 * 215'040);
    // The shortest bar there is, 1/16, still splits into exact triplets.
    constexpr Tick one_sixteen_bar = quarter / 4;
    CHECK(triplet(QuantizationGrid::one_bar).step(one_sixteen_bar) * 3 == one_sixteen_bar * 2);

    // Three triplet steps are exactly two straight ones.
    for (const QuantizationGrid grid :
         {QuantizationGrid::eight_bars, QuantizationGrid::four_bars, QuantizationGrid::two_bars,
          QuantizationGrid::one_bar, QuantizationGrid::half_note, QuantizationGrid::quarter_note,
          QuantizationGrid::eighth_note, QuantizationGrid::sixteenth_note,
          QuantizationGrid::thirty_second_note}) {
        CHECK(3 * triplet(grid).step(three_eight_bar) == 2 * straight(grid).step(three_eight_bar));
    }
}

TEST_CASE("None has no boundaries", "[engine][TR-10]")
{
    CHECK(LaunchQuantization::none().step(four_four_bar) == 0);
    CHECK(LaunchQuantization{.grid = QuantizationGrid::none, .triplet = true}.step(four_four_bar)
          == 0);
    CHECK(LaunchQuantization::none() == straight(QuantizationGrid::none));
}

TEST_CASE("A launch waits for the next boundary counted from tick 0", "[engine][TR-12]")
{
    CHECK(next_launch_boundary(1, four_four_bar) == four_four_bar);
    CHECK(next_launch_boundary(four_four_bar - 1, four_four_bar) == four_four_bar);
    CHECK(next_launch_boundary(5 * four_four_bar + 1, four_four_bar) == 6 * four_four_bar);
    CHECK(next_launch_boundary(30'000, 26'880) == 53'760);
}

TEST_CASE("A launch exactly on a boundary takes effect at once", "[engine][TR-12]")
{
    CHECK(next_launch_boundary(0, four_four_bar) == 0);
    CHECK(next_launch_boundary(3 * four_four_bar, four_four_bar) == 3 * four_four_bar);
    CHECK(next_launch_boundary(53'760, 26'880) == 53'760);
}

TEST_CASE("Without quantization a launch takes effect at once", "[engine][TR-10][TR-12]")
{
    CHECK(next_launch_boundary(12'345, 0) == 12'345);
}

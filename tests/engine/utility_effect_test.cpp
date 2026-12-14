// SPDX-License-Identifier: AGPL-3.0-or-later

// What the utility does to the sound (UTL-1..4), measured by itself at every rate
// (TEST-6). In a track's chain it is in effect_playback_test.cpp.

#include "effect_measurements.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;
using Catch::Matchers::WithinAbs;

namespace {

using Setting = UtilitySetting;
constexpr double minus_inf = -std::numeric_limits<double>::infinity();

// A different tone on each side, so that what becomes of either can be told.
constexpr double left_hz = 1000.0;
constexpr double right_hz = 1500.0;

StereoSignal tones(double rate)
{
    const auto frames = static_cast<std::size_t>(rate / 5.0);
    return {.left = sine(left_hz, rate, frames, 0.5), .right = sine(right_hz, rate, frames, 0.5)};
}

// How much of each side's tone there is on each side, with a minus where it is
// upside down.
struct Matrix {
    double left_from_left = 0.0;
    double left_from_right = 0.0;
    double right_from_left = 0.0;
    double right_from_right = 0.0;
};
double part(const std::vector<double>& side, double hz, double rate)
{
    const Tone found = tone(side, hz, rate);
    return std::cos(found.phase) * found.amplitude / 0.5;
}
Matrix measured(MeasuredEffect& utility, double rate)
{
    const StereoSignal out = utility.run(tones(rate));
    return {.left_from_left = part(out.left, left_hz, rate),
            .left_from_right = part(out.left, right_hz, rate),
            .right_from_left = part(out.right, left_hz, rate),
            .right_from_right = part(out.right, right_hz, rate)};
}
void check(const Matrix& found, const Matrix& wanted)
{
    CHECK_THAT(found.left_from_left, WithinAbs(wanted.left_from_left, 1e-9));
    CHECK_THAT(found.left_from_right, WithinAbs(wanted.left_from_right, 1e-9));
    CHECK_THAT(found.right_from_left, WithinAbs(wanted.right_from_left, 1e-9));
    CHECK_THAT(found.right_from_right, WithinAbs(wanted.right_from_right, 1e-9));
}

} // namespace

TEST_CASE("A utility with the settings it starts with changes nothing, bit for bit",
          "[engine][FX-3][UTL-1][UTL-2][UTL-3][UTL-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    MeasuredEffect utility(EffectKind::utility, rate);
    const StereoSignal in{.left = noise(1, 20000), .right = noise(2, 20000)};
    CHECK(utility.run(in) == in);
}

TEST_CASE("A utility's gain is the one it says", "[engine][UTL-1][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double gain_db = GENERATE(24.0, 6.0, -6.0, -60.0);
    MeasuredEffect utility(EffectKind::utility, rate);
    utility.set(Setting::gain, gain_db);
    const StereoSignal out = utility.run(tones(rate));
    CHECK_THAT(decibels(tone(out.left, left_hz, rate).amplitude / 0.5), WithinAbs(gain_db, 1e-6));
    CHECK_THAT(decibels(tone(out.right, right_hz, rate).amplitude / 0.5), WithinAbs(gain_db, 1e-6));
}

TEST_CASE("A utility's gain goes down to silence", "[engine][UTL-1][TEST-6]")
{
    MeasuredEffect utility(EffectKind::utility, 48000.0);
    utility.set(Setting::gain, minus_inf);
    const std::vector<double> silence(1000, 0.0);
    const StereoSignal out =
        utility.run({.left = noise(1, 1000), .right = noise(2, 1000)});
    CHECK(out.left == silence);
    CHECK(out.right == silence);
}

TEST_CASE("A utility's width goes from mono to twice the sides' difference",
          "[engine][UTL-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double width = GENERATE(0.0, 50.0, 100.0, 200.0);
    MeasuredEffect utility(EffectKind::utility, rate);
    utility.set(Setting::width, width);
    // What both sides have in common stays; their difference is scaled.
    const double same = 0.5 + width / 200.0;
    const double other = 0.5 - width / 200.0;
    check(measured(utility, rate), {.left_from_left = same,
                                    .left_from_right = other,
                                    .right_from_left = other,
                                    .right_from_right = same});
}

TEST_CASE("A utility without width puts the same out on both sides", "[engine][UTL-2][TEST-6]")
{
    MeasuredEffect utility(EffectKind::utility, 48000.0);
    utility.set(Setting::width, 0.0);
    const StereoSignal in{.left = noise(1, 5000), .right = noise(2, 5000)};
    const StereoSignal out = utility.run(in);
    CHECK(out.left == out.right);
    CHECK(out.left[4000] == Approx((in.left[4000] + in.right[4000]) / 2.0));
}

TEST_CASE("A utility turns either side upside down", "[engine][UTL-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const bool left = GENERATE(false, true);
    const bool right = GENERATE(false, true);
    MeasuredEffect utility(EffectKind::utility, rate);
    utility.set(Setting::phase_left, left ? 1.0 : 0.0);
    utility.set(Setting::phase_right, right ? 1.0 : 0.0);
    check(measured(utility, rate), {.left_from_left = left ? -1.0 : 1.0,
                                    .left_from_right = 0.0,
                                    .right_from_left = 0.0,
                                    .right_from_right = right ? -1.0 : 1.0});
}

TEST_CASE("A utility's Sides say what goes to each side", "[engine][UTL-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const auto [sides, wanted] = GENERATE(
        std::pair{UtilitySides::stereo, Matrix{1.0, 0.0, 0.0, 1.0}},
        std::pair{UtilitySides::left, Matrix{1.0, 0.0, 1.0, 0.0}},
        std::pair{UtilitySides::right, Matrix{0.0, 1.0, 0.0, 1.0}},
        std::pair{UtilitySides::swapped, Matrix{0.0, 1.0, 1.0, 0.0}},
        std::pair{UtilitySides::mono, Matrix{0.5, 0.5, 0.5, 0.5}});
    MeasuredEffect utility(EffectKind::utility, rate);
    utility.set(Setting::sides, static_cast<double>(sides));
    check(measured(utility, rate), wanted);
}

TEST_CASE("A utility's Sides come first, then the phase, the width and the gain",
          "[engine][UTL-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    MeasuredEffect utility(EffectKind::utility, rate);
    utility.set(Setting::sides, static_cast<double>(UtilitySides::left));
    utility.set(Setting::phase_right, 1.0);
    utility.set(Setting::gain, 20.0 * std::log10(2.0));
    // The left side on both, and then one of them upside down: all difference.
    utility.set(Setting::width, 100.0);
    check(measured(utility, rate), {2.0, 0.0, -2.0, 0.0});

    MeasuredEffect narrow(EffectKind::utility, rate);
    narrow.set(Setting::sides, static_cast<double>(UtilitySides::left));
    narrow.set(Setting::phase_right, 1.0);
    narrow.set(Setting::width, 0.0);
    check(measured(narrow, rate), {0.0, 0.0, 0.0, 0.0});
}

TEST_CASE("A utility follows what moves its gain and width frame by frame",
          "[engine][FX-2][UTL-1][UTL-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::size_t frames = 4000;
    const auto width = [](std::size_t n) { return 100.0 + static_cast<double>(n % 100); };
    const auto gain_db = [](std::size_t n) { return -static_cast<double>(n % 700) / 50.0; };
    MeasuredEffect utility(EffectKind::utility, rate);
    utility.move(Setting::width, width);
    utility.move(Setting::gain, gain_db);
    const StereoSignal in{.left = noise(1, frames), .right = noise(2, frames)};
    const StereoSignal out = utility.run(in);
    for (std::size_t n = 0; n < frames; ++n) {
        const double middle = (in.left[n] + in.right[n]) / 2.0;
        const double side = (in.left[n] - in.right[n]) / 2.0 * width(n) / 100.0;
        const double gain = std::pow(10.0, gain_db(n) / 20.0);
        INFO("frame " << n);
        REQUIRE_THAT(out.left[n], WithinAbs(gain * (middle + side), 1e-12));
        REQUIRE_THAT(out.right[n], WithinAbs(gain * (middle - side), 1e-12));
    }
}

TEST_CASE("A utility's switch and list move without a click",
          "[engine][FX-2][UTL-3][UTL-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const auto [setting, to] = GENERATE(
        std::pair{Setting::phase_left, 1.0}, std::pair{Setting::phase_right, 1.0},
        std::pair{Setting::sides, static_cast<double>(UtilitySides::left)},
        std::pair{Setting::sides, static_cast<double>(UtilitySides::right)},
        std::pair{Setting::sides, static_cast<double>(UtilitySides::swapped)},
        std::pair{Setting::sides, static_cast<double>(UtilitySides::mono)});
    // Steady sound of a different level on each side, so any step is the setting's.
    const std::size_t frames = 9600;
    const StereoSignal steady{.left = std::vector<double>(frames, 0.5),
                              .right = std::vector<double>(frames, -0.5)};
    const bool modulated = GENERATE(false, true);
    MeasuredEffect utility(EffectKind::utility, rate);
    (void)utility.run(steady);
    if (modulated) {
        utility.move(setting, [to](std::size_t n) { return n < 3001 ? 0.0 : to; });
    } else {
        utility.set(setting, to);
    }
    const StereoSignal out = utility.run(steady);
    // 1.0 over 5 ms at the lowest rate.
    CHECK(largest_step(out.left) < 0.005);
    CHECK(largest_step(out.right) < 0.005);
    // It gets there, and stays.
    MeasuredEffect there(EffectKind::utility, rate);
    there.set(setting, to);
    const StereoSignal wanted = there.run(steady);
    CHECK(out.left.back() == wanted.left.back());
    CHECK(out.right.back() == wanted.right.back());
}

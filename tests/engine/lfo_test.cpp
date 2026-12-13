// SPDX-License-Identifier: AGPL-3.0-or-later

// What an LFO puts out over its cycle, against references worked out here.

#include <evenflow/engine/lfo.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <set>
#include <stdexcept>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

constexpr int points = 1000;

double phase_at(int n)
{
    return static_cast<double>(n) / points;
}

double at(const Lfo& lfo, double phase)
{
    return lfo_output(lfo, phase, 0);
}

// Straight lines through the corners given, from phase 0 to phase 1.
struct Corner {
    double phase;
    double value;
};
double lines(const std::vector<Corner>& corners, double phase)
{
    for (std::size_t n = 1; n < corners.size(); ++n) {
        const Corner& from = corners[n - 1];
        const Corner& to = corners[n];
        if (phase < to.phase) {
            return from.value
                   + (to.value - from.value) * (phase - from.phase) / (to.phase - from.phase);
        }
    }
    return corners.back().value;
}

} // namespace

TEST_CASE("Each LFO waveform matches its reference", "[engine][LFO-2]")
{
    for (int n = 0; n < points; ++n) {
        const double phase = phase_at(n);
        INFO("phase " << phase);
        REQUIRE(at({.waveform = LfoWaveform::sine}, phase)
                == Approx(std::sin(2.0 * std::numbers::pi * phase)).margin(1e-12));
        REQUIRE(at({.waveform = LfoWaveform::triangle}, phase)
                == Approx(lines({{0.0, 0.0}, {0.25, 1.0}, {0.75, -1.0}, {1.0, 0.0}}, phase))
                       .margin(1e-12));
        REQUIRE(at({.waveform = LfoWaveform::ramp_up}, phase)
                == Approx(2.0 * phase - 1.0).margin(1e-12));
        REQUIRE(at({.waveform = LfoWaveform::ramp_down}, phase)
                == Approx(1.0 - 2.0 * phase).margin(1e-12));
        REQUIRE(at({.waveform = LfoWaveform::square}, phase) == (phase < 0.5 ? 1.0 : -1.0));
    }
}

TEST_CASE("A random LFO has a new value each cycle, and its own", "[engine][LFO-2]")
{
    const Lfo lfo{.id = ModulatorId{7}, .waveform = LfoWaveform::random};
    const Lfo other{.id = ModulatorId{8}, .waveform = LfoWaveform::random};
    constexpr std::uint64_t cycles = 10'000;
    std::set<double> values;
    double sum = 0.0;
    double squares = 0.0;
    double follows = 0.0; // how much each goes with the one before
    double agrees = 0.0;  // and with the other LFO's
    double before = 0.0;
    for (std::uint64_t cycle = 0; cycle < cycles; ++cycle) {
        const double value = lfo_output(lfo, 0.0, cycle);
        REQUIRE(value >= -1.0);
        REQUIRE(value <= 1.0);
        // It stays there for the cycle, and comes out the same again.
        REQUIRE(lfo_output(lfo, 0.4, cycle) == value);
        REQUIRE(lfo_output(lfo, 0.999, cycle) == value);
        values.insert(value);
        sum += value;
        squares += value * value;
        follows += value * before;
        agrees += value * lfo_output(other, 0.0, cycle);
        before = value;
    }
    CHECK(values.size() == cycles);
    CHECK(*values.begin() < -0.99);
    CHECK(*values.rbegin() > 0.99);
    CHECK(sum / cycles == Approx(0.0).margin(0.03));
    CHECK(squares / cycles == Approx(1.0 / 3.0).margin(0.02)); // every value as likely
    CHECK(follows / cycles == Approx(0.0).margin(0.02));
    CHECK(agrees / cycles == Approx(0.0).margin(0.02));
}

TEST_CASE("Shape makes the way up of a triangle longer or shorter", "[engine][LFO-4]")
{
    const double shape = GENERATE(-1.0, -0.75, -0.2, 0.3, 0.5, 1.0);
    const double up = 0.5 + 0.5 * shape; // of the cycle
    const double top = 0.5 * up;
    for (int n = 1; n < points; ++n) {
        const double phase = phase_at(n);
        if (std::abs(phase - top) < 1e-9 || std::abs(phase - (1.0 - top)) < 1e-9) {
            continue; // at the corner itself, which is a jump at -1 and +1
        }
        INFO("shape " << shape << ", phase " << phase);
        const double expected =
            shape == -1.0  ? 1.0 - 2.0 * phase
            : shape == 1.0 ? (phase < 0.5 ? 2.0 * phase : 2.0 * phase - 2.0)
                           : lines({{0.0, 0.0}, {top, 1.0}, {1.0 - top, -1.0}, {1.0, 0.0}}, phase);
        REQUIRE(at({.waveform = LfoWaveform::triangle, .shape = shape}, phase)
                == Approx(expected).margin(1e-9));
        // A sine takes the same times, in its own curve.
        REQUIRE(at({.waveform = LfoWaveform::sine, .shape = shape}, phase)
                == Approx(std::sin(0.5 * std::numbers::pi * expected)).margin(1e-9));
    }
}

TEST_CASE("Shape sets how much of a square's cycle is high", "[engine][LFO-4]")
{
    const double shape = GENERATE(-1.0, -0.5, 0.0, 0.25, 1.0);
    int high = 0;
    for (int n = 0; n < points; ++n) {
        const double value = at({.waveform = LfoWaveform::square, .shape = shape}, phase_at(n));
        REQUIRE(std::abs(value) == 1.0);
        high += value > 0.0 ? 1 : 0;
    }
    CHECK(high == static_cast<int>(std::lround(points * (0.5 + 0.5 * shape))));
    CHECK(at({.waveform = LfoWaveform::square, .shape = shape}, 0.0)
          == (shape == -1.0 ? -1.0 : 1.0));
}

TEST_CASE("Shape bends a ramp, whose ends stay", "[engine][LFO-4]")
{
    const double shape = GENERATE(-1.0, -0.5, 0.5, 1.0);
    const Lfo up{.waveform = LfoWaveform::ramp_up, .shape = shape};
    const Lfo down{.waveform = LfoWaveform::ramp_down, .shape = shape};
    CHECK(at(up, 0.0) == Approx(-1.0));
    CHECK(at(up, 1.0 - 1e-9) == Approx(1.0));
    // Above 0 the first half of the way takes longer.
    CHECK(at(up, 0.5 + 0.4 * shape) == Approx(0.0).margin(1e-12));
    double before = -1.0;
    for (int n = 0; n < points; ++n) {
        const double value = at(up, phase_at(n));
        REQUIRE(value >= before - 1e-12);
        REQUIRE(at(down, phase_at(n)) == Approx(-value).margin(1e-12));
        before = value;
    }
}

TEST_CASE("Steps quantize an LFO to so many levels", "[engine][LFO-4]")
{
    const int steps = GENERATE(2, 3, 5, 24);
    const auto waveform = GENERATE(LfoWaveform::sine, LfoWaveform::triangle, LfoWaveform::ramp_up,
                                   LfoWaveform::ramp_down);
    const Lfo lfo{.waveform = waveform, .steps = steps};
    std::set<double> levels;
    for (int n = 0; n < 10 * points; ++n) {
        const double phase = phase_at(n) / 10.0;
        const double value = at(lfo, phase);
        levels.insert(value);
        // The range in as many equal parts, each at its level.
        const double plain = at({.waveform = waveform}, phase);
        const double part = std::clamp(std::floor((plain + 1.0) * 0.5 * steps), 0.0, steps - 1.0);
        REQUIRE(value == Approx(-1.0 + 2.0 * part / (steps - 1)).margin(1e-12));
    }
    CHECK(levels.size() == static_cast<std::size_t>(steps));
    CHECK(*levels.begin() == -1.0);
    CHECK(*levels.rbegin() == 1.0);
}

TEST_CASE("A stepped ramp stays at each level as long", "[engine][LFO-4]")
{
    const Lfo lfo{.waveform = LfoWaveform::ramp_up, .steps = 4};
    CHECK(at(lfo, 0.1) == -1.0);
    CHECK(at(lfo, 0.3) == Approx(-1.0 / 3.0));
    CHECK(at(lfo, 0.6) == Approx(1.0 / 3.0));
    CHECK(at(lfo, 0.9) == 1.0);
}

TEST_CASE("Shape and Steps do nothing where they are not available", "[engine][LFO-4]")
{
    CHECK_FALSE(takes_shape(LfoWaveform::random));
    CHECK_FALSE(takes_steps(LfoWaveform::random));
    CHECK(takes_shape(LfoWaveform::square));
    CHECK_FALSE(takes_steps(LfoWaveform::square));
    for (const LfoWaveform waveform : {LfoWaveform::sine, LfoWaveform::triangle,
                                       LfoWaveform::ramp_up, LfoWaveform::ramp_down}) {
        CHECK(takes_shape(waveform));
        CHECK(takes_steps(waveform));
    }

    for (std::uint64_t cycle = 0; cycle < 20; ++cycle) {
        CHECK(lfo_output({.waveform = LfoWaveform::random, .shape = 0.5, .steps = 3}, 0.3, cycle)
              == lfo_output({.waveform = LfoWaveform::random}, 0.3, cycle));
    }
    for (int n = 0; n < points; ++n) {
        CHECK(at({.waveform = LfoWaveform::square, .steps = 3}, phase_at(n))
              == at({.waveform = LfoWaveform::square}, phase_at(n)));
        // Fewer than two levels is off.
        CHECK(at({.steps = 1}, phase_at(n)) == at({}, phase_at(n)));
    }
}

TEST_CASE("Jitter goes over from the waveform to a random wander", "[engine][LFO-5]")
{
    const Lfo plain{.id = ModulatorId{7}, .waveform = LfoWaveform::square};
    Lfo wander = plain;
    wander.jitter = 1.0;
    Lfo half = plain;
    half.jitter = 0.5;
    Lfo other = wander;
    other.id = ModulatorId{8};
    double least = 1.0;
    double most = -1.0;
    double agrees = 0.0;
    double before = lfo_output(wander, 0.0, 0);
    constexpr std::uint64_t cycles = 100;
    for (std::uint64_t cycle = 0; cycle < cycles; ++cycle) {
        for (int n = 0; n < points; ++n) {
            const double phase = phase_at(n);
            const double value = lfo_output(wander, phase, cycle);
            REQUIRE(std::abs(value) <= 1.0);
            // It makes no jumps, whatever the waveform does: 8 ways a cycle.
            REQUIRE(std::abs(value - before) <= 2.0 * 8.0 / points + 1e-9);
            REQUIRE(lfo_output(half, phase, cycle)
                    == Approx(0.5 * (value + lfo_output(plain, phase, cycle))).margin(1e-12));
            agrees += value * lfo_output(other, phase, cycle) / (points * cycles);
            least = std::min(least, value);
            most = std::max(most, value);
            before = value;
        }
    }
    CHECK(least < -0.95);
    CHECK(most > 0.95);
    CHECK(agrees == Approx(0.0).margin(0.05));
    CHECK(lfo_output(wander, 0.3, 1) != lfo_output(wander, 0.3, 2));
}

TEST_CASE("An LFO's settings have limits", "[engine][LFO-2][LFO-4][LFO-5][LFO-6]")
{
    CHECK_THROWS_AS(check_settings(Lfo{.jitter = 1.01}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.smooth = -0.01}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.level = 1.01}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.bias = -1.01}), std::invalid_argument);
    CHECK_NOTHROW(check_settings(Lfo{}));
    CHECK_NOTHROW(check_settings(Lfo{.shape = -1.0, .steps = 24}));
    CHECK_THROWS_AS(check_settings(Lfo{.rate_hz = 0.0}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.shape = 1.01}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.shape = std::numeric_limits<double>::quiet_NaN()}),
                    std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.steps = 25}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.steps = -1}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Lfo{.waveform = static_cast<LfoWaveform>(17)}),
                    std::invalid_argument);
}

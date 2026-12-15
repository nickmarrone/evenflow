// SPDX-License-Identifier: AGPL-3.0-or-later

// What the three-band EQ does to the sound (EQ-1..4), measured by itself at
// every rate (TEST-6). In a track's chain it is in effect_playback_test.cpp.

#include "effect_measurements.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <functional>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;
using Catch::Matchers::WithinAbs;

namespace {

using Setting = EqSetting;
constexpr double minus_inf = -std::numeric_limits<double>::infinity();

// The gain of `effect` at `hz`, once it has settled, in decibels.
double response_db(MeasuredEffect& effect, double rate, double hz, double amplitude = 0.25)
{
    // Long enough for the filters to settle, then a whole number of cycles.
    const std::size_t settle = static_cast<std::size_t>(std::llround(rate * 0.3));
    const std::size_t tail = static_cast<std::size_t>(std::llround(rate * 0.1));
    const double cycles = std::floor(static_cast<double>(tail) * hz / rate);
    const std::size_t frames = settle + static_cast<std::size_t>(std::llround(cycles * rate / hz));
    const std::vector<double> in = sine(hz, rate, frames, amplitude);
    const StereoSignal out = effect.run({.left = in, .right = in});
    std::vector<double> measured(out.left.begin() + static_cast<std::ptrdiff_t>(settle),
                                 out.left.end());
    const Tone found = tone(measured, hz, rate);
    return decibels(found.amplitude / amplitude);
}

void set_eq(MeasuredEffect& effect, std::size_t setting, double value)
{
    effect.set(setting, value);
}

// A broadband signal with about 30 tones, each an exact bin of `period`
// frames, so the response at each can be read from a DFT of one period.
struct Broadband {
    std::vector<double> input;
    std::vector<double> frequencies;

    Broadband(double rate, std::size_t period)
    {
        constexpr std::size_t count = 30;
        std::vector<std::size_t> bins;
        for (std::size_t n = 0; n < count; ++n) {
            const double target =
                20.0 * std::pow(20000.0 / 20.0,
                                static_cast<double>(n) / static_cast<double>(count - 1));
            auto bin = static_cast<std::size_t>(std::llround(target * static_cast<double>(period)
                                                             / rate));
            bin = std::max<std::size_t>(1, bin);
            if (!bins.empty() && bin <= bins.back()) {
                bin = bins.back() + 1;
            }
            if (static_cast<double>(bin) * rate / static_cast<double>(period) >= rate / 2.0) {
                break;
            }
            bins.push_back(bin);
            frequencies.push_back(static_cast<double>(bin) * rate / static_cast<double>(period));
        }
        input.assign(2 * period, 0.0);
        constexpr double amplitude = 0.05;
        for (const std::size_t bin : bins) {
            const double w = 2.0 * std::numbers::pi * static_cast<double>(bin)
                             / static_cast<double>(period);
            const double c = std::cos(w);
            const double s = std::sin(w);
            double sine_value = 0.0;
            double cosine_value = 1.0;
            for (std::size_t n = 0; n < input.size(); ++n) {
                input[n] += amplitude * sine_value;
                const double next_sine = sine_value * c + cosine_value * s;
                const double next_cosine = cosine_value * c - sine_value * s;
                sine_value = next_sine;
                cosine_value = next_cosine;
            }
        }
    }

    // The response in decibels at each tone, from the second period of `left`.
    std::vector<double> gains(double rate, std::size_t period,
                              const std::vector<double>& left) const
    {
        constexpr double amplitude = 0.05;
        std::vector<double> found;
        found.reserve(frequencies.size());
        for (const double hz : frequencies) {
            const double w = 2.0 * std::numbers::pi * hz / rate;
            const double c = std::cos(w);
            const double s = std::sin(w);
            double cosine_value = 1.0;
            double sine_value = 0.0;
            double re = 0.0;
            double im = 0.0;
            for (std::size_t n = 0; n < period; ++n) {
                const double sample = left[period + n];
                re += sample * cosine_value;
                im -= sample * sine_value;
                const double next_cosine = cosine_value * c - sine_value * s;
                const double next_sine = sine_value * c + cosine_value * s;
                cosine_value = next_cosine;
                sine_value = next_sine;
            }
            const double magnitude = std::abs(std::complex<double>(re, im));
            const double expected = amplitude * static_cast<double>(period) / 2.0;
            found.push_back(decibels(magnitude / expected));
        }
        return found;
    }
};

StereoSignal append(StereoSignal into, const StereoSignal& more)
{
    into.left.insert(into.left.end(), more.left.begin(), more.left.end());
    into.right.insert(into.right.end(), more.right.begin(), more.right.end());
    return into;
}

} // namespace

TEST_CASE("An EQ with equal gains is flat across the spectrum", "[engine][EQ-4][FX-1][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double slope = GENERATE(0.0, 1.0);
    const auto [low, high] = GENERATE(std::pair{250.0, 2500.0}, std::pair{50.0, 1000.0},
                                      std::pair{1000.0, 12000.0});
    MeasuredEffect eq(EffectKind::eq, rate);
    set_eq(eq, Setting::low, -3.0);
    set_eq(eq, Setting::mid, -3.0);
    set_eq(eq, Setting::high, -3.0);
    set_eq(eq, Setting::low_split, low);
    set_eq(eq, Setting::high_split, high);
    set_eq(eq, Setting::slope, slope);

    const auto period = static_cast<std::size_t>(std::llround(rate * 0.25));
    const Broadband signal(rate, period);
    const StereoSignal out = eq.run({.left = signal.input, .right = signal.input});
    for (const double gain : signal.gains(rate, period, out.left)) {
        CHECK_THAT(gain, WithinAbs(-3.0, 0.1));
    }
    CHECK(out.left == out.right);
}

TEST_CASE("A killed band is at least 48 dB down two octaves outside its edge",
          "[engine][EQ-2][EQ-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double slope = GENERATE(0.0, 1.0);
    const double wanted = slope == 0.0 ? -48.0 : -90.0;

    SECTION("low")
    {
        MeasuredEffect eq(EffectKind::eq, rate);
        set_eq(eq, Setting::low_split, 250.0);
        set_eq(eq, Setting::high_split, 2500.0);
        set_eq(eq, Setting::slope, slope);
        set_eq(eq, Setting::low_kill, 1.0);
        CHECK(response_db(eq, rate, 62.5) <= wanted);
    }
    SECTION("high")
    {
        MeasuredEffect eq(EffectKind::eq, rate);
        set_eq(eq, Setting::low_split, 250.0);
        set_eq(eq, Setting::high_split, 2500.0);
        set_eq(eq, Setting::slope, slope);
        set_eq(eq, Setting::high_kill, 1.0);
        CHECK(response_db(eq, rate, 10000.0) <= wanted);
    }
    SECTION("mid")
    {
        MeasuredEffect eq(EffectKind::eq, rate);
        set_eq(eq, Setting::low_split, 50.0);
        set_eq(eq, Setting::high_split, 12000.0);
        set_eq(eq, Setting::slope, slope);
        set_eq(eq, Setting::mid_kill, 1.0);
        CHECK(response_db(eq, rate, 200.0) <= wanted);
        CHECK(response_db(eq, rate, 3000.0) <= wanted);
    }
}

TEST_CASE("A killed band's leakage falls at the chosen slope", "[engine][EQ-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double slope = GENERATE(0.0, 1.0);
    const double drop = slope == 0.0 ? 24.0 : 48.0;
    const double margin = slope == 0.0 ? 2.0 : 4.0;

    MeasuredEffect eq(EffectKind::eq, rate);
    set_eq(eq, Setting::low_split, 250.0);
    set_eq(eq, Setting::high_split, 2500.0);
    set_eq(eq, Setting::slope, slope);
    set_eq(eq, Setting::low_kill, 1.0);
    const double at_two = response_db(eq, rate, 62.5);
    const double at_three = response_db(eq, rate, 31.25);
    CHECK_THAT(at_two - at_three, WithinAbs(drop, margin));
}

TEST_CASE("Each band at a gain has that gain in its middle", "[engine][EQ-1][EQ-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double gain_db = GENERATE(6.0, -12.0);
    for (const int band : {0, 1, 2}) {
        INFO("band " << band);
        MeasuredEffect eq(EffectKind::eq, rate);
        if (band == 0) {
            set_eq(eq, Setting::low_split, 1000.0);
            set_eq(eq, Setting::high_split, 12000.0);
            set_eq(eq, Setting::low, gain_db);
            set_eq(eq, Setting::mid_kill, 1.0);
            set_eq(eq, Setting::high_kill, 1.0);
            CHECK_THAT(response_db(eq, rate, 100.0), WithinAbs(gain_db, 0.1));
        } else if (band == 1) {
            set_eq(eq, Setting::low_split, 50.0);
            set_eq(eq, Setting::high_split, 12000.0);
            set_eq(eq, Setting::mid, gain_db);
            set_eq(eq, Setting::low_kill, 1.0);
            set_eq(eq, Setting::high_kill, 1.0);
            CHECK_THAT(response_db(eq, rate, 800.0), WithinAbs(gain_db, 0.1));
        } else {
            set_eq(eq, Setting::low_split, 50.0);
            set_eq(eq, Setting::high_split, 1000.0);
            set_eq(eq, Setting::high, gain_db);
            set_eq(eq, Setting::low_kill, 1.0);
            set_eq(eq, Setting::mid_kill, 1.0);
            CHECK_THAT(response_db(eq, rate, 10000.0), WithinAbs(gain_db, 0.1));
        }
    }
}

TEST_CASE("At a split with a band killed the response is -6 dB",
          "[engine][EQ-1][EQ-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double slope = GENERATE(0.0, 1.0);
    MeasuredEffect low(EffectKind::eq, rate);
    set_eq(low, Setting::low_split, 250.0);
    set_eq(low, Setting::high_split, 2500.0);
    set_eq(low, Setting::slope, slope);
    set_eq(low, Setting::low_kill, 1.0);
    CHECK_THAT(response_db(low, rate, 250.0), WithinAbs(-6.0206, 0.2));

    MeasuredEffect high(EffectKind::eq, rate);
    set_eq(high, Setting::low_split, 250.0);
    set_eq(high, Setting::high_split, 2500.0);
    set_eq(high, Setting::slope, slope);
    set_eq(high, Setting::high_kill, 1.0);
    CHECK_THAT(response_db(high, rate, 2500.0), WithinAbs(-6.0206, 0.2));
}

TEST_CASE("An EQ with neutral settings leaves the sound bit for bit",
          "[engine][EQ-1][FX-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    MeasuredEffect eq(EffectKind::eq, rate);
    const StereoSignal in{.left = noise(1, 20000), .right = noise(2, 20000)};
    CHECK(eq.run(in) == in);

    // Use it, then bring it back to neutral and let the fade finish.
    set_eq(eq, Setting::mid, -6.0);
    const StereoSignal used{.left = noise(3, 4000), .right = noise(4, 4000)};
    CHECK(eq.run(used) != used);
    set_eq(eq, Setting::mid, 0.0);
    const auto fade = static_cast<std::size_t>(std::llround(rate * 0.05));
    (void)eq.run({.left = noise(5, fade), .right = noise(6, fade)});
    const StereoSignal again{.left = noise(7, 20000), .right = noise(8, 20000)};
    CHECK(eq.run(again) == again);
}

TEST_CASE("An EQ's kills, slope and neutral changes are click-free",
          "[engine][EQ-1][EQ-2][EQ-3][FX-2][FX-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const bool modulated = GENERATE(false, true);
    const auto frames = static_cast<std::size_t>(std::llround(rate * 0.1));
    const StereoSignal sine_wave{.left = sine(1000.0, rate, frames, 0.5),
                                 .right = sine(1000.0, rate, frames, 0.5)};
    const double clean_step = largest_step(sine_wave.left);

    SECTION("kill mid")
    {
        MeasuredEffect eq(EffectKind::eq, rate);
        StereoSignal out;
        if (modulated) {
            eq.move(Setting::mid_kill, [at = frames](std::size_t n) {
                return n < at ? 0.0 : n < 2 * at ? 1.0 : 0.0;
            });
            out = eq.run({.left = sine(1000.0, rate, 3 * frames, 0.5),
                          .right = sine(1000.0, rate, 3 * frames, 0.5)});
        } else {
            out = eq.run(sine_wave);
            eq.set(Setting::mid_kill, 1.0);
            out = append(std::move(out), eq.run(sine_wave));
            eq.set(Setting::mid_kill, 0.0);
            out = append(std::move(out), eq.run(sine_wave));
        }
        CHECK(largest_step(out.left) < 2.0 * clean_step);
        CHECK(largest_step(out.right) < 2.0 * clean_step);
    }
    SECTION("slope")
    {
        MeasuredEffect eq(EffectKind::eq, rate);
        set_eq(eq, Setting::low, -3.0);
        set_eq(eq, Setting::mid, -3.0);
        set_eq(eq, Setting::high, -3.0);
        StereoSignal out;
        if (modulated) {
            eq.move(Setting::slope, [at = frames](std::size_t n) {
                return n < at ? 0.0 : n < 2 * at ? 1.0 : 0.0;
            });
            out = eq.run({.left = sine(1000.0, rate, 3 * frames, 0.5),
                          .right = sine(1000.0, rate, 3 * frames, 0.5)});
        } else {
            out = eq.run(sine_wave);
            eq.set(Setting::slope, 1.0);
            out = append(std::move(out), eq.run(sine_wave));
            eq.set(Setting::slope, 0.0);
            out = append(std::move(out), eq.run(sine_wave));
        }
        CHECK(largest_step(out.left) < 2.0 * clean_step);
        CHECK(largest_step(out.right) < 2.0 * clean_step);
    }
    SECTION("entering and leaving neutral")
    {
        MeasuredEffect eq(EffectKind::eq, rate);
        StereoSignal out = eq.run(sine_wave);
        eq.set(Setting::mid, -6.0);
        out = append(std::move(out), eq.run(sine_wave));
        eq.set(Setting::mid, 0.0);
        out = append(std::move(out), eq.run(sine_wave));
        CHECK(largest_step(out.left) < 2.0 * clean_step);
        CHECK(largest_step(out.right) < 2.0 * clean_step);
    }
}

TEST_CASE("An EQ's split moves sample by sample without instability",
          "[engine][EQ-1][FX-2][RT-5][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const auto frames = static_cast<std::size_t>(std::llround(rate * 0.25));
    MeasuredEffect eq(EffectKind::eq, rate);
    set_eq(eq, Setting::low, -3.0);
    set_eq(eq, Setting::mid, -3.0);
    set_eq(eq, Setting::high, -3.0);
    eq.move(Setting::low_split, [rate](std::size_t n) {
        const double phase =
            2.0 * std::numbers::pi * 20.0 * static_cast<double>(n) / rate;
        const double travel = 0.5 * (1.0 + std::sin(phase));
        return 50.0 * std::pow(1000.0 / 50.0, travel);
    });
    const StereoSignal in{.left = noise(3, frames), .right = noise(4, frames)};
    const StereoSignal out = eq.run(in);
    for (std::size_t n = 0; n < frames; ++n) {
        INFO("frame " << n);
        REQUIRE(std::isfinite(out.left[n]));
        REQUIRE(std::isfinite(out.right[n]));
        REQUIRE(std::abs(out.left[n]) < 4.0);
        REQUIRE(std::abs(out.right[n]) < 4.0);
    }
    CHECK(largest_step(out.left) < 3.0);
    CHECK(largest_step(out.right) < 3.0);
}

TEST_CASE("An EQ stops ringing once its output is below -120 dBFS",
          "[engine][EQ-1][FX-5][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    MeasuredEffect eq(EffectKind::eq, rate);
    set_eq(eq, Setting::low, -3.0);
    set_eq(eq, Setting::mid, -3.0);
    set_eq(eq, Setting::high, -3.0);
    const auto burst = static_cast<std::size_t>(std::llround(rate * 0.02));
    (void)eq.run({.left = noise(1, burst), .right = noise(2, burst)});
    REQUIRE(eq.rings());

    constexpr std::size_t block = 256;
    const auto limit = static_cast<std::size_t>(std::llround(rate * 0.5));
    std::size_t elapsed = 0;
    while (elapsed < limit && eq.rings()) {
        const StereoSignal silence{.left = std::vector<double>(block, 0.0),
                                   .right = std::vector<double>(block, 0.0)};
        (void)eq.run(silence);
        elapsed += block;
    }
    CHECK_FALSE(eq.rings());
    CHECK(elapsed < limit);
    const StereoSignal after = eq.run({.left = std::vector<double>(block, 0.0),
                                       .right = std::vector<double>(block, 0.0)});
    for (const double sample : after.left) {
        CHECK(std::abs(sample) < 1e-6);
    }
}

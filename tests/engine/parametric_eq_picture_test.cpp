// SPDX-License-Identifier: AGPL-3.0-or-later

// What the parametric EQ gives its panel (PEQ-7, PEQ-8): the curves it draws,
// measured against what the effect does, and Listen, which plays just the part of
// the sound a band works on.

#include "effect_measurements.hpp"

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/parametric_eq_curve.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <optional>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

using Setting = ParametricEqSetting;

std::vector<double> initial()
{
    return EffectDevice::of(EffectKind::parametric_eq).values;
}

void set_band(std::vector<double>& values, std::size_t band, double type, double frequency,
              double gain_db, double q, double sides = 0.0)
{
    values[Setting::band(band, Setting::on)] = 1.0;
    values[Setting::band(band, Setting::type)] = type;
    values[Setting::band(band, Setting::frequency)] = frequency;
    values[Setting::band(band, Setting::gain)] = gain_db;
    values[Setting::band(band, Setting::q)] = q;
    values[Setting::band(band, Setting::sides)] = sides;
}

MeasuredEffect effect_of(const std::vector<double>& values, double rate)
{
    MeasuredEffect effect(EffectKind::parametric_eq, rate);
    for (std::size_t s = 0; s < values.size(); ++s) {
        effect.set(s, values[s]);
    }
    return effect;
}

double response_db(const std::vector<double>& impulse, double hz, double rate)
{
    const double omega = 2.0 * std::numbers::pi * hz / rate;
    const std::complex<double> step{std::cos(-omega), std::sin(-omega)};
    std::complex<double> turn{1.0, 0.0};
    std::complex<double> sum{0.0, 0.0};
    for (const double sample : impulse) {
        sum += sample * turn;
        turn *= step;
    }
    return 20.0 * std::log10(std::abs(sum) + 1e-300);
}

std::vector<double> impulse_response(MeasuredEffect& effect, std::size_t frames)
{
    std::vector<double> left(frames, 0.0);
    std::vector<double> right(frames, 0.0);
    left[0] = 1.0;
    return effect.run({.left = left, .right = right}).left;
}

// The level, in dB, of a sine at `hz` after the effect has settled on it.
double level_db(const std::vector<double>& side, double hz, double rate)
{
    const std::size_t settled = side.size() / 2;
    const std::vector<double> tail(side.begin() + static_cast<std::ptrdiff_t>(settled),
                                   side.end());
    return decibels(tone(tail, hz, rate).amplitude);
}

} // namespace

TEST_CASE("The parametric EQ's band curves are the response it has",
          "[engine][PEQ-7][FX-8]")
{
    const double rate = 48000.0;
    const double type = GENERATE(double(ParametricEqTypes::bell),
                                 double(ParametricEqTypes::low_shelf),
                                 double(ParametricEqTypes::high_shelf),
                                 double(ParametricEqTypes::low_cut_12),
                                 double(ParametricEqTypes::low_cut_24),
                                 double(ParametricEqTypes::low_cut_48),
                                 double(ParametricEqTypes::high_cut_12),
                                 double(ParametricEqTypes::high_cut_24),
                                 double(ParametricEqTypes::high_cut_48),
                                 double(ParametricEqTypes::notch));
    const double q = GENERATE(0.5, 2.0);
    std::vector<double> values = initial();
    set_band(values, 3, type, 1000.0, 9.0, q);
    MeasuredEffect effect = effect_of(values, rate);
    const std::vector<double> impulse = impulse_response(effect, 65536);
    for (double hz = 25.0; hz < 16000.0; hz *= 1.25) {
        if (type == double(ParametricEqTypes::notch) && std::abs(hz - 1000.0) < 100.0) {
            continue;
        }
        const double drawn = parametric_eq_band_db(values, 3, hz);
        if (drawn < -60.0) {
            continue;
        }
        INFO("type " << type << " q " << q << " at " << hz << " Hz");
        CHECK_THAT(parametric_eq_db(values, hz), WithinAbs(drawn, 1e-9));
        CHECK_THAT(response_db(impulse, hz, rate), WithinAbs(drawn, 0.8));
    }
}

TEST_CASE("The parametric EQ's sum is its bands and Output together",
          "[engine][PEQ-7][PEQ-5]")
{
    std::vector<double> values = initial();
    set_band(values, 2, double(ParametricEqTypes::bell), 300.0, -6.0, 1.0);
    set_band(values, 5, double(ParametricEqTypes::high_shelf), 5000.0, 4.0, 0.71);
    values[Setting::output] = 2.5;
    const double rate = 48000.0;
    MeasuredEffect effect = effect_of(values, rate);
    const std::vector<double> impulse = impulse_response(effect, 65536);
    for (const double hz : {40.0, 300.0, 1200.0, 5000.0, 12000.0}) {
        const double sum =
            parametric_eq_band_db(values, 2, hz) + parametric_eq_band_db(values, 5, hz) + 2.5;
        INFO(hz << " Hz");
        CHECK_THAT(parametric_eq_db(values, hz), WithinAbs(sum, 1e-9));
        CHECK_THAT(response_db(impulse, hz, rate), WithinAbs(sum, 0.8));
    }
    // A band that is off draws nothing.
    values[Setting::band(2, Setting::on)] = 0.0;
    CHECK(parametric_eq_band_db(values, 2, 300.0) == 0.0);
}

TEST_CASE("Listen on a parametric EQ band plays just what it works on",
          "[engine][PEQ-8]")
{
    const double rate = 48000.0;
    std::vector<double> values = initial();
    set_band(values, 1, double(ParametricEqTypes::bell), 1000.0, -12.0, 2.0);
    set_band(values, 6, double(ParametricEqTypes::low_cut_24), 200.0, 0.0, 0.71);

    SECTION("a bell's own frequencies, at their level before the EQ")
    {
        MeasuredEffect effect = effect_of(values, rate);
        effect.effect().listen(1);
        for (const double hz : {100.0, 1000.0, 10000.0}) {
            const StereoSignal heard =
                effect.run({.left = sine(hz, rate, 24000), .right = sine(hz, rate, 24000)});
            const double level = level_db(heard.left, hz, rate);
            INFO(hz << " Hz");
            if (hz == 1000.0) {
                CHECK_THAT(level, WithinAbs(0.0, 0.5));
            } else {
                CHECK(level < -15.0);
            }
        }
    }
    SECTION("a low cut's lows, which it takes away")
    {
        MeasuredEffect effect = effect_of(values, rate);
        effect.effect().listen(6);
        const StereoSignal low =
            effect.run({.left = sine(50.0, rate, 48000), .right = sine(50.0, rate, 48000)});
        CHECK(level_db(low.right, 50.0, rate) > -1.0);
        const StereoSignal high =
            effect.run({.left = sine(4000.0, rate, 24000), .right = sine(4000.0, rate, 24000)});
        CHECK(level_db(high.right, 4000.0, rate) < -20.0);
    }
    SECTION("only on the sides the band works on")
    {
        values[Setting::band(1, Setting::sides)] = double(ParametricEqSides::left);
        MeasuredEffect effect = effect_of(values, rate);
        effect.effect().listen(1);
        const StereoSignal heard =
            effect.run({.left = sine(1000.0, rate, 24000), .right = sine(1000.0, rate, 24000)});
        CHECK_THAT(level_db(heard.left, 1000.0, rate), WithinAbs(0.0, 0.5));
        CHECK(level_db(heard.right, 1000.0, rate) < -80.0);
    }
    SECTION("and lets go back to the EQ without a click")
    {
        MeasuredEffect effect = effect_of(values, rate);
        const std::vector<double> tone_in = sine(1000.0, rate, 24000, 0.5);
        const StereoSignal before = effect.run({.left = tone_in, .right = tone_in});
        effect.effect().listen(1);
        const StereoSignal listening = effect.run({.left = tone_in, .right = tone_in});
        effect.effect().listen(std::nullopt);
        const StereoSignal after = effect.run({.left = tone_in, .right = tone_in});
        CHECK_THAT(level_db(listening.left, 1000.0, rate), WithinAbs(decibels(0.5), 0.5));
        CHECK_THAT(level_db(after.left, 1000.0, rate),
                   WithinAbs(level_db(before.left, 1000.0, rate), 0.1));
        // A 1 kHz sine of 0.5 moves at most 0.066 a frame; a fade adds little.
        CHECK(largest_step(listening.left) < 0.08);
        CHECK(largest_step(after.left) < 0.08);
    }
}

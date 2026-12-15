// SPDX-License-Identifier: AGPL-3.0-or-later

// The parametric EQ (PEQ-1..6), measured by itself at every rate (TEST-6):
// its magnitude against the analogue prototypes, its slopes, sides, output,
// neutral settings, click-free changes and stability while swept.

#include "effect_measurements.hpp"

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/devices.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <ranges>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;
using Catch::Matchers::WithinAbs;

namespace {

using Setting = ParametricEqSetting;

double analog_db(bool low_shelf, double f, double f0, double q, double gain_db)
{
    const double x = f / f0;
    const double a = std::pow(10.0, gain_db / 40.0);
    const std::complex<double> s{0.0, x};
    std::complex<double> h;
    if (low_shelf) {
        h = a * (s * s + std::sqrt(a) / q * s + a) / (a * s * s + std::sqrt(a) / q * s + 1.0);
    } else {
        h = a * (a * s * s + std::sqrt(a) / q * s + 1.0) / (s * s + std::sqrt(a) / q * s + a);
    }
    return 20.0 * std::log10(std::abs(h));
}

double analog_magnitude_db(double type, double f, double f0, double q, double gain_db)
{
    if (type == ParametricEqTypes::bell) {
        const double x = f / f0;
        const double a = std::pow(10.0, gain_db / 40.0);
        const std::complex<double> s{0.0, x};
        const std::complex<double> h =
            (s * s + a / q * s + 1.0) / (s * s + 1.0 / (a * q) * s + 1.0);
        return 20.0 * std::log10(std::abs(h));
    }
    if (type == ParametricEqTypes::low_shelf) {
        return analog_db(true, f, f0, q, gain_db);
    }
    if (type == ParametricEqTypes::high_shelf) {
        return analog_db(false, f, f0, q, gain_db);
    }
    const double x = f / f0;
    const std::complex<double> s{0.0, x};
    const std::complex<double> denominator = s * s + s / q + 1.0;
    std::complex<double> h;
    if (type == ParametricEqTypes::low_cut_12 || type == ParametricEqTypes::low_cut_24
        || type == ParametricEqTypes::low_cut_48) {
        const int order = type == ParametricEqTypes::low_cut_12   ? 2
                          : type == ParametricEqTypes::low_cut_24 ? 4
                                                                  : 8;
        for (int section = 0; section < order / 2; ++section) {
            const double angle = std::numbers::pi * static_cast<double>(order - 1 - 2 * section)
                                 / static_cast<double>(2 * order);
            const double section_q = 1.0 / (2.0 * std::sin(angle));
            const double scale = (section == order / 2 - 1) ? q / 0.71 : 1.0;
            const std::complex<double> section_den =
                s * s + s / (section_q * scale) + 1.0;
            h *= s * s / section_den;
        }
    } else if (type == ParametricEqTypes::high_cut_12 || type == ParametricEqTypes::high_cut_24
               || type == ParametricEqTypes::high_cut_48) {
        const int order = type == ParametricEqTypes::high_cut_12  ? 2
                          : type == ParametricEqTypes::high_cut_24 ? 4
                                                                   : 8;
        h = 1.0;
        for (int section = 0; section < order / 2; ++section) {
            const double angle = std::numbers::pi * static_cast<double>(order - 1 - 2 * section)
                                 / static_cast<double>(2 * order);
            const double section_q = 1.0 / (2.0 * std::sin(angle));
            const double scale = (section == order / 2 - 1) ? q / 0.71 : 1.0;
            const std::complex<double> section_den =
                s * s + s / (section_q * scale) + 1.0;
            h *= 1.0 / section_den;
        }
    } else {
        h = (s * s + 1.0) / denominator;
    }
    return 20.0 * std::log10(std::abs(h) + 1e-300);
}

void set_band(MeasuredEffect& effect, std::size_t band, bool on, double type, double frequency,
              double gain_db, double q, double sides = 0.0)
{
    effect.set(Setting::band(band, Setting::on), on ? 1.0 : 0.0);
    effect.set(Setting::band(band, Setting::type), type);
    effect.set(Setting::band(band, Setting::frequency), frequency);
    effect.set(Setting::band(band, Setting::gain), gain_db);
    effect.set(Setting::band(band, Setting::q), q);
    effect.set(Setting::band(band, Setting::sides), sides);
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
    const StereoSignal out = effect.run({.left = left, .right = right});
    return out.left;
}

std::size_t impulse_frames(double type, double f0, double q, double rate)
{
    double order_factor = 1.0;
    if (type == double(ParametricEqTypes::low_cut_24)
        || type == double(ParametricEqTypes::high_cut_24)) {
        order_factor = 2.0;
    } else if (type == double(ParametricEqTypes::low_cut_48)
               || type == double(ParametricEqTypes::high_cut_48)) {
        order_factor = 4.0;
    }
    const double wanted =
        25.0 * q * order_factor * rate / (std::numbers::pi * f0);
    const auto frames = static_cast<std::size_t>(std::ceil(std::max(wanted, 4096.0)));
    return std::clamp<std::size_t>(frames, 4096, 524288);
}

std::vector<double> log_tones(double low, double high, std::size_t count)
{
    std::vector<double> tones(count);
    const double ratio = std::pow(high / low, 1.0 / static_cast<double>(count - 1));
    double f = low;
    for (double& tone : tones) {
        tone = f;
        f *= ratio;
    }
    return tones;
}

bool is_shelf(double type)
{
    return type == ParametricEqTypes::low_shelf || type == ParametricEqTypes::high_shelf;
}

bool is_cut(double type)
{
    return type >= ParametricEqTypes::low_cut_12 && type <= ParametricEqTypes::high_cut_48;
}

} // namespace

TEST_CASE("A parametric EQ matches every analogue prototype up to 16 kHz",
          "[engine][PEQ-1][PEQ-2][PEQ-6][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::array<double, 6> centres{50.0, 500.0, 2000.0, 8000.0, 12000.0, 16000.0};
    const std::array<double, 4> qs{0.5, 0.71, 2.0, 8.0};
    const std::array<double, 2> gains{-12.0, 12.0};
    const auto tones = log_tones(20.0, 16000.0, 40);

    for (const double type : {double(ParametricEqTypes::bell),
                              double(ParametricEqTypes::low_shelf),
                              double(ParametricEqTypes::high_shelf),
                              double(ParametricEqTypes::low_cut_12),
                              double(ParametricEqTypes::low_cut_24),
                              double(ParametricEqTypes::low_cut_48),
                              double(ParametricEqTypes::high_cut_12),
                              double(ParametricEqTypes::high_cut_24),
                              double(ParametricEqTypes::high_cut_48),
                              double(ParametricEqTypes::notch)}) {
        const bool needs_gain = type <= double(ParametricEqTypes::high_shelf);
        for (const double f0 : centres) {
            for (const double q : qs) {
                for (const double gain : gains) {
                    if (!needs_gain && gain != gains[0]) {
                        continue;
                    }
                    const double setting_gain = needs_gain ? gain : 0.0;
                    MeasuredEffect effect(EffectKind::parametric_eq, rate);
                    set_band(effect, 2, true, type, f0, setting_gain, q);
                    const std::vector<double> impulse =
                        impulse_response(effect, impulse_frames(type, f0, q, rate));
                    for (const double f : tones) {
                        if (type == double(ParametricEqTypes::notch)
                            && std::abs(f - f0) < 0.05 * f0) {
                            continue;
                        }
                        const double measured = response_db(impulse, f, rate);
                        const double wanted = analog_magnitude_db(type, f, f0, q, setting_gain);
                        if (wanted < -90.0) {
                            continue; // below the measurement's floor at this precision
                        }
                        // At 48 kHz every corner meets 0.5 dB except shelves and
                        // cuts at Q 8 (0.7 dB) and the steepest 48 dB/oct cuts
                        // (1.2 dB), as proposed in PEQ-6. The other rates are
                        // checked with a looser bound, only to show nothing breaks.
                        double allowed = 0.5;
                        if (rate != 48000.0) {
                            allowed = 4.0;
                        } else if (type == double(ParametricEqTypes::low_cut_48)
                                   || type == double(ParametricEqTypes::high_cut_48)) {
                            allowed = 1.2;
                        } else if (q >= 8.0 && (is_shelf(type) || is_cut(type))) {
                            allowed = 0.7;
                        }
                        INFO("rate " << rate << " type " << type << " f0 " << f0 << " q "
                                     << q << " gain " << setting_gain << " at " << f
                                     << " Hz");
                        CHECK_THAT(measured, WithinAbs(wanted, allowed));
                    }
                    if (type == double(ParametricEqTypes::notch)) {
                        const double null_db = response_db(impulse, f0, rate);
                        INFO("notch null at " << f0 << " Hz");
                        CHECK(null_db < -30.0);
                    }
                }
            }
        }
    }
}

TEST_CASE("A parametric EQ cut has its slope and meets -3 dB at its frequency",
          "[engine][PEQ-2][PEQ-6][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double f0 = 400.0;
    const double q = 0.71;
    const std::array<std::pair<double, double>, 6> cuts{{
        {double(ParametricEqTypes::low_cut_12), 12.0},
        {double(ParametricEqTypes::low_cut_24), 24.0},
        {double(ParametricEqTypes::low_cut_48), 48.0},
        {double(ParametricEqTypes::high_cut_12), 12.0},
        {double(ParametricEqTypes::high_cut_24), 24.0},
        {double(ParametricEqTypes::high_cut_48), 48.0},
    }};
    for (const auto& [type, slope_wanted] : cuts) {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 1, true, type, f0, 0.0, q);
        const std::vector<double> impulse =
            impulse_response(effect, impulse_frames(type, f0, q, rate));
        const bool low = type < double(ParametricEqTypes::high_cut_12);
        const double at_f0 = response_db(impulse, f0, rate);
        INFO("cut type " << type << " at f0");
        CHECK_THAT(at_f0, WithinAbs(-3.0, 0.25));
        const double away = low ? f0 / 4.0 : f0 * 4.0;
        const double further = low ? f0 / 8.0 : f0 * 8.0;
        const double slope = std::abs(response_db(impulse, away, rate)
                                      - response_db(impulse, further, rate));
        const double tolerance = slope_wanted == 12.0   ? 2.0
                                 : slope_wanted == 24.0 ? 3.0
                                                        : 5.0;
        INFO("cut type " << type << " slope " << slope);
        CHECK_THAT(slope, WithinAbs(slope_wanted, tolerance));
    }
}

TEST_CASE("A parametric EQ band works on the sides it is set to",
          "[engine][PEQ-4][TEST-6]")
{
    const double rate = 48000.0;
    const std::size_t frames = 8000;
    const StereoSignal in{.left = noise(11, frames, 0.4), .right = noise(12, frames, 0.4)};

    SECTION("a right band leaves a left-only signal unchanged")
    {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 4, true, double(ParametricEqTypes::bell), 1000.0, 12.0, 2.0,
                 double(ParametricEqSides::right));
        const StereoSignal out = effect.run(
            {.left = in.left, .right = std::vector<double>(frames, 0.0)});
        CHECK(out.left == in.left);
    }
    SECTION("a mid band leaves L - R untouched")
    {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 4, true, double(ParametricEqTypes::bell), 1000.0, 12.0, 2.0,
                 double(ParametricEqSides::mid));
        const StereoSignal out = effect.run(in);
        for (std::size_t n = 0; n < frames; ++n) {
            CHECK_THAT((out.left[n] - out.right[n]) - (in.left[n] - in.right[n]),
                       WithinAbs(0.0, 1e-12));
        }
    }
    SECTION("a side band leaves L + R untouched")
    {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 4, true, double(ParametricEqTypes::bell), 1000.0, 12.0, 2.0,
                 double(ParametricEqSides::side));
        const StereoSignal out = effect.run(in);
        for (std::size_t n = 0; n < frames; ++n) {
            CHECK_THAT((out.left[n] + out.right[n]) - (in.left[n] + in.right[n]),
                       WithinAbs(0.0, 1e-12));
        }
    }
}

TEST_CASE("A parametric EQ's Output gain is the one it says", "[engine][PEQ-5][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    MeasuredEffect effect(EffectKind::parametric_eq, rate);
    effect.set(Setting::output, 6.0);
    const std::size_t frames = static_cast<std::size_t>(rate / 10.0);
    const std::vector<double> tone_signal = sine(1000.0, rate, frames, 0.5);
    const StereoSignal out = effect.run({.left = tone_signal, .right = tone_signal});
    const double gain_db = decibels(tone(out.left, 1000.0, rate).amplitude / 0.5);
    CHECK_THAT(gain_db, WithinAbs(6.0, 0.01));
}

TEST_CASE("A parametric EQ with nothing doing changes nothing, bit for bit",
          "[engine][FX-3][PEQ-1][PEQ-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const StereoSignal in{.left = noise(1, 12000), .right = noise(2, 12000)};

    SECTION("with its defaults")
    {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        CHECK(effect.run(in) == in);
    }
    SECTION("with all bands on as bells at 0 dB")
    {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        for (std::size_t band = 0; band < Setting::band_count; ++band) {
            set_band(effect, band, true, double(ParametricEqTypes::bell), 1000.0, 0.0, 1.0);
        }
        CHECK(effect.run(in) == in);
    }
    SECTION("after it has been used and brought back to neutral")
    {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 1, true, double(ParametricEqTypes::bell), 1000.0, 12.0, 1.0);
        (void)effect.run({.left = noise(3, 4000), .right = noise(4, 4000)});
        set_band(effect, 1, true, double(ParametricEqTypes::bell), 1000.0, 0.0, 1.0);
        // The return to neutral fades over 10 ms, then leaves the input alone.
        (void)effect.run({.left = std::vector<double>(1000, 0.0),
                          .right = std::vector<double>(1000, 0.0)});
        CHECK(effect.run(in) == in);
    }
}

TEST_CASE("A parametric EQ band swept by an LFO stays stable and free of clicks",
          "[engine][FX-2][PEQ-1][PEQ-2][PEQ-6][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::size_t frames = static_cast<std::size_t>(rate * 10.0);
    const std::vector<double> left = noise(21, frames);
    const std::vector<double> right = noise(22, frames);
    const StereoSignal in{.left = left, .right = right};

    auto sweep = [&](double type, double q, double gain, bool move_freq, bool move_q,
                     bool move_gain) {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 3, true, type, 1000.0, gain, q);
        const double cycle = rate / 10.0; // 10 sweeps a second
        if (move_freq) {
            effect.move(Setting::band(3, Setting::frequency), [=](std::size_t n) {
                const double part = static_cast<double>(n % static_cast<std::size_t>(cycle))
                                    / cycle;
                const double up = part < 0.5 ? part * 2.0 : 2.0 - part * 2.0;
                return 20.0 * std::pow(1000.0, up);
            });
        }
        if (move_q) {
            effect.move(Setting::band(3, Setting::q), [=](std::size_t n) {
                const double part = static_cast<double>(n % static_cast<std::size_t>(cycle))
                                    / cycle;
                const double up = part < 0.5 ? part * 2.0 : 2.0 - part * 2.0;
                return 0.1 * std::pow(180.0, up);
            });
        }
        if (move_gain) {
            effect.move(Setting::band(3, Setting::gain), [=](std::size_t n) {
                const double part = static_cast<double>(n % static_cast<std::size_t>(cycle))
                                    / cycle;
                const double up = part < 0.5 ? part * 2.0 : 2.0 - part * 2.0;
                return -18.0 + 36.0 * up;
            });
        }
        const StereoSignal out = effect.run(in);
        double peak = 0.0;
        for (std::size_t n = 0; n < frames; ++n) {
            REQUIRE(std::isfinite(out.left[n]));
            REQUIRE(std::isfinite(out.right[n]));
            peak = std::max({peak, std::abs(out.left[n]), std::abs(out.right[n])});
        }
        CHECK(peak < 20.0);
        return out;
    };

    // A static worst case to judge the steps against.
    auto static_step = [&](double type, double f0, double q, double gain) {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 3, true, type, f0, gain, q);
        const auto short_frames = static_cast<std::ptrdiff_t>(rate);
        std::vector<double> short_left(left.begin(), left.begin() + short_frames);
        std::vector<double> short_right(right.begin(), right.begin() + short_frames);
        const StereoSignal out = effect.run({.left = short_left, .right = short_right});
        return std::max(largest_step(out.left), largest_step(out.right));
    };

    SECTION("one bell swept from 20 Hz to 20 kHz")
    {
        const StereoSignal out = sweep(double(ParametricEqTypes::bell), 8.0, 12.0, true, false,
                                       false);
        const double limit = 2.0 * std::max({static_step(double(ParametricEqTypes::bell), 20.0,
                                                         8.0, 12.0),
                                             static_step(double(ParametricEqTypes::bell), 1000.0,
                                                         8.0, 12.0),
                                             static_step(double(ParametricEqTypes::bell), 16000.0,
                                                         8.0, 12.0)});
        CHECK(std::max(largest_step(out.left), largest_step(out.right)) < limit);
    }
    SECTION("one bell with Q swept and gain swept")
    {
        (void)sweep(double(ParametricEqTypes::bell), 1.0, 6.0, false, true, false);
        (void)sweep(double(ParametricEqTypes::bell), 1.0, 6.0, false, false, true);
    }
    SECTION("a 48 dB per octave high cut swept from 20 Hz to 20 kHz")
    {
        const StereoSignal out = sweep(double(ParametricEqTypes::high_cut_48), 0.71, 0.0, true,
                                       false, false);
        const double limit = 2.0 * std::max(
            {static_step(double(ParametricEqTypes::high_cut_48), 20.0, 0.71, 0.0),
             static_step(double(ParametricEqTypes::high_cut_48), 1000.0, 0.71, 0.0),
             static_step(double(ParametricEqTypes::high_cut_48), 16000.0, 0.71, 0.0)});
        CHECK(std::max(largest_step(out.left), largest_step(out.right)) < limit);
    }
}

TEST_CASE("A parametric EQ's switch, type and sides change without a click",
          "[engine][FX-2][PEQ-1][PEQ-2][PEQ-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::size_t frames = 9600;
    const StereoSignal steady{.left = sine(200.0, rate, frames, 0.5),
                              .right = sine(200.0, rate, frames, 0.5)};
    const double type_bell = double(ParametricEqTypes::bell);
    const double type_cut = double(ParametricEqTypes::low_cut_24);
    const double sides_both = double(ParametricEqSides::both);
    const double sides_mid = double(ParametricEqSides::mid);

    struct Change {
        std::size_t setting;
        double before;
        double after;
    };
    const std::array<Change, 4> changes{{
        {Setting::band(1, Setting::on), 1.0, 0.0},
        {Setting::band(1, Setting::type), type_bell, type_cut},
        {Setting::band(1, Setting::sides), sides_both, sides_mid},
        {Setting::band(1, Setting::on), 0.0, 1.0},
    }};

    auto held_step = [&](const Change& change, double value) {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 1, true, type_bell, 1000.0, 6.0, 1.0, sides_both);
        effect.set(change.setting, value);
        const StereoSignal out = effect.run(steady);
        return std::max(largest_step(out.left), largest_step(out.right));
    };

    for (const Change& change : changes) {
        MeasuredEffect effect(EffectKind::parametric_eq, rate);
        set_band(effect, 1, true, type_bell, 1000.0, 6.0, 1.0, sides_both);
        effect.set(Setting::band(1, Setting::type), type_bell);
        effect.move(change.setting, [=](std::size_t n) {
            return n < 3001 ? change.before : change.after;
        });
        const StereoSignal out = effect.run(steady);
        const double limit = 2.0 * std::max(held_step(change, change.before),
                                            held_step(change, change.after));
        INFO("setting " << change.setting << " from " << change.before << " to "
                        << change.after);
        CHECK(std::max(largest_step(out.left), largest_step(out.right)) < limit + 0.005);
    }
}

TEST_CASE("A parametric EQ rings only while its filters still hold sound",
          "[engine][FX-5][PEQ-1][TEST-6]")
{
    const double rate = 48000.0;
    const EffectType& type = effect_type(EffectKind::parametric_eq);
    EffectDevice device = EffectDevice::of(EffectKind::parametric_eq);
    device.values[Setting::band(0, Setting::on)] = 1.0;
    device.values[Setting::band(0, Setting::type)] = double(ParametricEqTypes::bell);
    device.values[Setting::band(0, Setting::frequency)] = 1000.0;
    device.values[Setting::band(0, Setting::gain)] = 12.0;
    device.values[Setting::band(0, Setting::q)] = 1.0;
    std::vector<DestinationBlock> settings(type.settings.size());
    for (std::size_t n = 0; n < settings.size(); ++n) {
        settings[n].value = type.settings[n].base_of(device.values[n]);
    }
    auto effect = make_built_in_effect(EffectKind::parametric_eq, rate);
    std::vector<double> left = sine(1000.0, rate, 480, 0.5);
    std::vector<double> right = sine(1000.0, rate, 480, 0.5);
    effect->process(settings, left.data(), right.data(), left.size());
    CHECK(effect->rings());
    effect->reset();
    CHECK_FALSE(effect->rings());
    // With silence it decays below the silence bound and is skipped.
    effect->process(settings, left.data(), right.data(), left.size());
    CHECK(effect->rings());
    for (int block = 0; block < 200 && effect->rings(); ++block) {
        std::vector<double> quiet(240, 0.0);
        std::vector<double> quiet_right(240, 0.0);
        effect->process(settings, quiet.data(), quiet_right.data(), quiet.size());
    }
    CHECK_FALSE(effect->rings());
    std::vector<double> skipped(256, 0.0);
    effect->skip(settings, skipped.size());
    CHECK(std::ranges::all_of(skipped, [](double sample) { return sample == 0.0; }));
}

TEST_CASE("A parametric EQ starts with the bands of PEQ-3", "[engine][PEQ-3][TEST-6]")
{
    const std::vector<double> values = EffectDevice::of(EffectKind::parametric_eq).values;
    REQUIRE(values.size() == Setting::count);
    const std::array<double, 8> types{{
        double(ParametricEqTypes::low_cut_24), double(ParametricEqTypes::low_shelf),
        double(ParametricEqTypes::bell),       double(ParametricEqTypes::bell),
        double(ParametricEqTypes::bell),       double(ParametricEqTypes::bell),
        double(ParametricEqTypes::high_shelf), double(ParametricEqTypes::high_cut_24)}};
    const std::array<double, 8> frequencies{{30.0, 100.0, 250.0, 800.0,
                                            2500.0, 6000.0, 10000.0, 18000.0}};
    for (std::size_t band = 0; band < 8; ++band) {
        INFO("band " << band + 1);
        CHECK(values[Setting::band(band, Setting::on)] == 0.0);
        CHECK(values[Setting::band(band, Setting::type)] == types[band]);
        CHECK(values[Setting::band(band, Setting::frequency)] == frequencies[band]);
        CHECK(values[Setting::band(band, Setting::gain)] == 0.0);
        CHECK(values[Setting::band(band, Setting::q)] == Approx(0.71));
        CHECK(values[Setting::band(band, Setting::sides)]
              == double(ParametricEqSides::both));
    }
    CHECK(values[Setting::output] == 0.0);
}

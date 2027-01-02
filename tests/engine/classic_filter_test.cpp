// SPDX-License-Identifier: AGPL-3.0-or-later

// What the Classic Filter does to the sound (CLF-1 to CLF-16), measured by itself and held
// against the circuits that its characters are after.

#include "effect_measurements.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;

namespace {

using S = ClassicFilterSetting;
using C = ClassicFilterCharacter;
constexpr double rate = 48000.0;

MeasuredEffect filter(std::size_t character, double hz = 20000.0, double resonance = 0.0)
{
    MeasuredEffect made(EffectKind::classic_filter, rate);
    made.set(S::character, static_cast<double>(character));
    made.set(S::frequency, hz);
    made.set(S::resonance, resonance);
    return made;
}

StereoSignal same(const std::vector<double>& side)
{
    return {.left = side, .right = side};
}

std::vector<double> end_of(const std::vector<double>& signal, std::size_t frames)
{
    return {signal.end() - static_cast<std::ptrdiff_t>(frames), signal.end()};
}

double level(const std::vector<double>& signal)
{
    double squares = 0.0;
    for (const double sample : signal) {
        squares += sample * sample;
    }
    return std::sqrt(squares / static_cast<double>(signal.size()));
}

double peak(const std::vector<double>& signal)
{
    double most = 0.0;
    for (const double sample : signal) {
        most = std::max(most, std::abs(sample));
    }
    return most;
}

// The gain at `hz` for a sound too quiet to saturate.
double quiet_gain(MeasuredEffect& effect, double hz)
{
    constexpr double quiet = 1.0e-3;
    const StereoSignal out = effect.run(same(sine(hz, rate, 24000, quiet)));
    return tone(end_of(out.left, 9600), hz, rate).amplitude / quiet;
}

// The same at several frequencies at once, from what a click comes out as.
std::vector<double> quiet_gains(MeasuredEffect& effect, const std::vector<double>& frequencies)
{
    constexpr double quiet = 1.0e-3;
    std::vector<double> click(16384, 0.0);
    click.front() = quiet;
    const std::vector<double> out = effect.run(same(click)).left;
    std::vector<double> gains;
    for (const double hz : frequencies) {
        const std::complex<double> step = std::polar(1.0, -2.0 * std::numbers::pi * hz / rate);
        std::complex<double> turn = 1.0;
        std::complex<double> sum;
        for (const double sample : out) {
            sum += sample * turn;
            turn *= step;
        }
        gains.push_back(std::abs(sum) / quiet);
    }
    return gains;
}

// The circuits, where 1 is the filter's frequency.
std::complex<double> circuit(std::size_t character, std::complex<double> u, double resonance)
{
    const double back = resonance / 90.0;
    switch (character) {
    case C::ladder:
    case C::four_stage: return 1.0 / (std::pow(1.0 + u, 4) + 4.0 * back);
    case C::smooth_ladder: return (1.0 + 4.0 * back) / (std::pow(1.0 + u, 4) + 4.0 * back);
    case C::twin: return 1.0 / (u * u + (2.0 - 2.0 * back) * u + 1.0);
    default: {
        const double q = std::numbers::sqrt2 / 2.0
                         * std::pow(15.0 * std::numbers::sqrt2, resonance * 0.01);
        return 1.0 / (u * u + u / q + 1.0);
    }
    }
}

constexpr std::size_t with_frequency[] = {C::ladder, C::twin, C::sweep, C::smooth_ladder,
                                          C::four_stage};
constexpr std::size_t singers[] = {C::ladder, C::twin, C::smooth_ladder, C::four_stage};

} // namespace

TEST_CASE("A character of the Classic Filter has the settings of its own and no others",
          "[engine][CLF-1][CLF-10]")
{
    const auto shared = {S::character, S::drive, S::quality, S::mix};
    const std::vector<std::vector<std::size_t>> own{
        {S::frequency, S::resonance, S::bass_compensation},
        {S::low_cut, S::low_cut_resonance, S::frequency, S::resonance},
        {S::frequency, S::resonance, S::shape, S::band_pass},
        {S::frequency, S::resonance},
        {S::frequency, S::resonance, S::bass_compensation},
        {S::open, S::decay, S::mode}};
    REQUIRE(own.size() == C::count);
    for (std::size_t character = 0; character < C::count; ++character) {
        for (std::size_t setting = 0; setting < S::count; ++setting) {
            INFO(character << " and " << setting);
            CHECK(classic_filter_has(character, setting)
                  == (std::ranges::find(shared, setting) != shared.end()
                      || std::ranges::find(own[character], setting) != own[character].end()));
        }
    }
}

TEST_CASE("A quiet sound goes through each character as through its circuit",
          "[engine][CLF-3][CLF-7][CLF-11][CLF-12][CLF-13][CLF-14][CLF-15]")
{
    for (const std::size_t character : with_frequency) {
        // Its fixed gain (CLF-6), from where nothing is taken away.
        MeasuredEffect open = filter(character, 2000.0);
        const double fixed = quiet_gain(open, 100.0) / std::abs(circuit(character, {0.0, 0.05}, 0.0));
        CHECK(std::abs(decibels(fixed)) < 2.0);
        for (const double hz : {200.0, 1000.0, 10000.0}) {
            for (const double resonance : {0.0, 50.0, 80.0}) {
                MeasuredEffect effect = filter(character, hz, resonance);
                const std::vector<double> frequencies{100.0,  500.0,  1000.0,
                                                      3000.0, 9000.0, 16000.0};
                const std::vector<double> gains = quiet_gains(effect, frequencies);
                for (std::size_t n = 0; n < frequencies.size(); ++n) {
                    const double at = frequencies[n];
                    const double wanted =
                        fixed * std::abs(circuit(character, {0.0, at / hz}, resonance));
                    if (decibels(wanted) < -70.0) {
                        continue;
                    }
                    INFO("character " << character << ", " << hz << " Hz, " << resonance
                                      << " %, at " << at << " Hz");
                    CHECK(std::abs(decibels(gains[n] / wanted)) < 1.0);
                }
            }
        }
    }
}

TEST_CASE("The characters with resonance to spare sing in tune, as long as something plays",
          "[engine][CLF-4]")
{
    for (const std::size_t character : singers) {
        for (const double hz : {50.0, 440.0, 10000.0}) {
            for (const double resonance : {95.0, 100.0}) {
                if (hz < 100.0 && resonance < 100.0) {
                    continue; // takes long, and differs only in how long
                }
                MeasuredEffect effect = filter(character, hz, resonance);
                // The lower, the longer it takes to begin and to end.
                const std::ptrdiff_t half = hz < 100.0 ? 72000 : 24000;
                std::vector<double> in = noise(7, static_cast<std::size_t>(4 * half), 1.0e-3);
                std::fill(in.begin() + 2 * half, in.end(), 0.0);
                const StereoSignal out = effect.run(same(in));
                const std::vector<double> sung(out.left.begin() + half,
                                               out.left.begin() + 2 * half);
                INFO("character " << character << ", " << hz << " Hz, " << resonance << " %");
                CHECK(peak(sung) > 0.03);
                double first = -1.0;
                double last = 0.0;
                int cycles = -1;
                for (std::size_t n = 1; n < sung.size(); ++n) {
                    if (sung[n - 1] < 0.0 && sung[n] >= 0.0) {
                        last = static_cast<double>(n) - sung[n] / (sung[n] - sung[n - 1]);
                        first = first < 0.0 ? last : first;
                        ++cycles;
                    }
                }
                CHECK(cycles / (last - first) * rate == Approx(hz).epsilon(0.01));
                CHECK(peak(end_of(out.left, 4800)) < 1.0e-4);
            }
        }
    }
    // At 85 % none does, and Sweep never.
    for (const auto& [character, resonance] :
         {std::pair{C::ladder, 85.0}, {C::twin, 85.0}, {C::four_stage, 85.0}, {C::sweep, 100.0}}) {
        MeasuredEffect effect = filter(character, 440.0, resonance);
        std::vector<double> in = noise(7, 2 * 48000, 1.0e-3);
        CHECK(peak(end_of(effect.run(same(in)).left, 24000)) < 0.02);
    }
}

TEST_CASE("Bass that a ladder loses with its resonance comes back with Bass Compensation",
          "[engine][CLF-5][CLF-14]")
{
    for (const std::size_t character : {C::ladder, C::four_stage}) {
        INFO("character " << character);
        const auto bass = [&](double resonance, double compensation) {
            MeasuredEffect effect = filter(character, 2000.0, resonance);
            effect.set(S::bass_compensation, compensation);
            return decibels(quiet_gain(effect, 40.0));
        };
        const double flat = bass(0.0, 0.0);
        CHECK(bass(89.0, 0.0) - flat == Approx(-13.9).margin(0.5));
        for (const double resonance : {30.0, 60.0, 89.0}) {
            CHECK(std::abs(bass(resonance, 100.0) - flat) < 1.0);
        }
    }
    MeasuredEffect flat = filter(C::smooth_ladder, 2000.0);
    MeasuredEffect resonant = filter(C::smooth_ladder, 2000.0, 89.0);
    CHECK(std::abs(decibels(quiet_gain(resonant, 40.0) / quiet_gain(flat, 40.0))) < 1.0);
}

TEST_CASE("The characters are as loud as each other with pink noise", "[engine][CLF-6]")
{
    // White noise through three poles and zeros, which is pink to within a few tenths.
    std::vector<double> pink = noise(3, 2 * 48000, 1.0);
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
    for (double& sample : pink) {
        a = 0.99765 * a + 0.0990460 * sample;
        b = 0.96300 * b + 0.2965164 * sample;
        c = 0.57000 * c + 1.0526913 * sample;
        sample = a + b + c + 0.1848 * sample;
    }
    // Nothing below what can be heard, which Twin's Low Cut would take away.
    const double stays = std::exp(-2.0 * std::numbers::pi * 25.0 / rate);
    for (int pole = 0; pole < 2; ++pole) {
        double before = 0.0;
        double kept = 0.0;
        for (double& sample : pink) {
            kept = stays * (kept + sample - std::exchange(before, sample));
            sample = kept;
        }
    }
    const double down = std::pow(10.0, -18.0 / 20.0) / level(pink);
    for (double& sample : pink) {
        sample *= down;
    }
    double least = 1000.0;
    double most = -1000.0;
    for (const std::size_t character : with_frequency) {
        MeasuredEffect effect = filter(character, 1000.0);
        const double loud = decibels(level(effect.run(same(pink)).left));
        UNSCOPED_INFO("character " << character << ": " << loud << " dB");
        least = std::min(least, loud);
        most = std::max(most, loud);
    }
    CHECK(most - least < 1.0);
}

TEST_CASE("Drive saturates, and is taken off again after it", "[engine][CLF-3]")
{
    for (std::size_t character = 0; character < C::count; ++character) {
        INFO("character " << character);
        // Twin has nothing to saturate without resonance (CLF-12).
        const double resonance = character == C::twin ? 50.0 : 0.0;
        MeasuredEffect plain = filter(character, 2000.0, resonance);
        MeasuredEffect driven = filter(character, 2000.0, resonance);
        driven.set(S::drive, 24.0);
        // What is quiet enough stays as loud as it was.
        CHECK(std::abs(decibels(quiet_gain(driven, 200.0) / quiet_gain(plain, 200.0))) < 0.2);
        const auto third = [&](MeasuredEffect& effect) {
            const auto out = end_of(effect.run(same(sine(200.0, rate, 48000, 0.5))).left, 24000);
            return decibels(tone(out, 600.0, rate).amplitude / tone(out, 200.0, rate).amplitude);
        };
        CHECK(third(driven) > third(plain) + 10.0);
    }
}

TEST_CASE("Over to another character goes without a click", "[engine][CLF-2]")
{
    // A tone that is far below the frequency: what jumps is heard as what is not the tone.
    const std::vector<double> in = sine(100.0, rate, 19200, 0.25);
    const auto roughest = [](const std::vector<double>& out, std::size_t from, std::size_t to) {
        double most = 0.0;
        for (std::size_t n = from; n + 1 < to; ++n) {
            most = std::max(most, std::abs(out[n + 1] - 2.0 * out[n] + out[n - 1]));
        }
        return most;
    };
    for (std::size_t from = 0; from < C::count; ++from) {
        for (std::size_t to = 0; to < C::count; ++to) {
            if (from == to) {
                continue;
            }
            MeasuredEffect effect = filter(from, 2000.0, 30.0);
            effect.move(S::character, [&](std::size_t n) {
                return static_cast<double>(n < 9600 ? from : to);
            });
            const std::vector<double> out = effect.run(same(in)).left;
            const double still = std::max(roughest(out, 4800, 9000), roughest(out, 14400, 19000));
            INFO("from " << from << " to " << to);
            CHECK(roughest(out, 9500, 11100) < still + 1.0e-3);
        }
    }
}

TEST_CASE("Nothing makes a character unstable, and its two sides do not hear each other",
          "[engine][CLF-9]")
{
    for (std::size_t character = 0; character < C::count; ++character) {
        INFO("character " << character);
        const auto thrown = [&](bool right_too) {
            MeasuredEffect effect = filter(character);
            effect.set(S::drive, 36.0);
            const auto by_chance = [](std::uint32_t seed, double low, double high) {
                return [source = std::mt19937(seed), low, high](std::size_t) mutable {
                    return low + (high - low) * static_cast<double>(source()) / 4294967296.0;
                };
            };
            effect.move(S::frequency, by_chance(1, 20.0, 20000.0));
            effect.move(S::resonance, by_chance(2, 0.0, 100.0));
            effect.move(S::low_cut, by_chance(3, 20.0, 20000.0));
            effect.move(S::low_cut_resonance, by_chance(4, 0.0, 100.0));
            effect.move(S::shape, by_chance(5, -100.0, 100.0));
            effect.move(S::open, by_chance(6, 0.0, 100.0));
            const std::vector<double> in = noise(9, 48000, 1.0);
            return effect.run({.left = in, .right = right_too ? noise(8, 48000, 1.0)
                                                              : std::vector<double>(48000, 0.0)});
        };
        const StereoSignal both = thrown(true);
        CHECK(std::ranges::all_of(both.left, [](double x) { return std::isfinite(x); }));
        CHECK(peak(both.left) < 20.0);
        CHECK((both == thrown(true))); // the same each time
        const StereoSignal one = thrown(false);
        CHECK((one.left == both.left));
        CHECK(peak(one.right) == 0.0);
    }
}

TEST_CASE("Sweep goes from low pass over notch to high pass, or takes the band",
          "[engine][CLF-13]")
{
    const auto gain = [](double shape, bool band, double hz) {
        MeasuredEffect effect = filter(C::sweep, 1000.0, 20.0);
        effect.set(S::shape, shape);
        effect.set(S::band_pass, band ? 1.0 : 0.0);
        return decibels(quiet_gain(effect, hz));
    };
    CHECK(gain(-100.0, false, 100.0) == Approx(0.0).margin(0.5));
    CHECK(gain(-100.0, false, 8000.0) < -34.0);
    CHECK(gain(0.0, false, 100.0) == Approx(0.0).margin(0.5));
    CHECK(gain(0.0, false, 1000.0) < -40.0);
    CHECK(gain(0.0, false, 8000.0) == Approx(0.0).margin(0.5));
    CHECK(gain(100.0, false, 125.0) < -34.0);
    CHECK(gain(100.0, false, 8000.0) == Approx(0.0).margin(0.5));
    CHECK(gain(0.0, true, 1000.0) == Approx(0.0).margin(0.5));
    CHECK(gain(0.0, true, 100.0) < -15.0);
    CHECK(gain(0.0, true, 10000.0) < -15.0);
}

TEST_CASE("The Low Pass Gate shuts, opens in 10 ms and closes as long as its Decay says",
          "[engine][CLF-16]")
{
    const std::vector<double> in = sine(200.0, rate, 2 * 48000, 0.01);
    for (const double mode : {0.0, 1.0, 2.0}) {
        MeasuredEffect shut = filter(C::low_pass_gate);
        shut.set(S::mode, mode);
        shut.set(S::open, 0.0);
        CHECK(peak(shut.run(same(in)).left) == 0.0);
    }
    for (const double decay : {50.0, 250.0}) {
        INFO("decay " << decay << " ms");
        MeasuredEffect gate = filter(C::low_pass_gate);
        gate.set(S::mode, static_cast<double>(GateMode::level));
        gate.set(S::decay, decay);
        gate.move(S::open, [](std::size_t n) { return n >= 4800 && n < 9600 ? 100.0 : 0.0; });
        const std::vector<double> out = gate.run(same(in)).left;
        const std::size_t late = gate.latency();
        const auto loud_at = [&](double ms) { // over one cycle
            const auto from = static_cast<std::ptrdiff_t>(late + static_cast<std::size_t>(ms * 48.0));
            return peak({out.begin() + from, out.begin() + from + 240}) / 0.01;
        };
        CHECK(loud_at(90.0) == 0.0);
        CHECK(loud_at(112.0) > 0.9);
        CHECK(loud_at(200.0 + decay) == Approx(0.1).margin(0.02));
        // Fast at first: after a tenth of the time far more than a tenth is gone.
        CHECK(loud_at(200.0 + decay * 0.1) < 0.75);
        CHECK(loud_at(200.0 + decay * 3.0) > 0.005);
    }
    // The highs go before the level does, unless it is the level alone.
    const auto highs = [&](double mode) {
        MeasuredEffect half = filter(C::low_pass_gate);
        half.set(S::mode, mode);
        half.set(S::open, 30.0);
        return decibels(quiet_gain(half, 10000.0) / quiet_gain(half, 100.0));
    };
    CHECK(highs(GateMode::both) < -12.0);
    CHECK(highs(GateMode::low_pass) < 1.8 * highs(GateMode::both));
    CHECK(std::abs(highs(GateMode::level)) < 0.5);
}

TEST_CASE("What aliases in the Classic Filter is far below the sound", "[engine][CLF-8]")
{
    const double hz = 997.0;
    for (std::size_t character = 0; character < C::count; ++character) {
        // Each where it saturates; Twin does so only with its resonance (CLF-12).
        MeasuredEffect effect = filter(character, 20000.0, character == C::twin ? 50.0 : 0.0);
        effect.set(S::drive, 12.0);
        const std::vector<double> out =
            end_of(effect.run(same(sine(hz, rate, 72000, 1.0))).left, 48000);
        // Over a second, each whole number of Hz is a tone of its own. Those that are no
        // harmonic below half the rate have been folded back.
        const double sound = tone(out, hz, rate).amplitude;
        double most = 0.0;
        for (int harmonic = 25; harmonic < 400; ++harmonic) {
            const double landed = std::abs(std::remainder(harmonic * hz, rate));
            if (landed > 20.0 && landed < 20000.0
                && std::abs(std::remainder(landed, hz)) > 0.5) {
                most = std::max(most, tone(out, landed, rate).amplitude);
            }
        }
        INFO("character " << character << ": " << decibels(most / sound) << " dB");
        CHECK(decibels(most / sound) < -80.0);
    }
}

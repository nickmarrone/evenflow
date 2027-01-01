// SPDX-License-Identifier: AGPL-3.0-or-later

// What the chorus, the phaser and the flanger do to the sound (FX-10, CHO-1, PHA-1, PHA-2,
// FLA-1, FLA-2), measured by themselves at every rate (TEST-27).

#include "effect_measurements.hpp"

#include "../../engine/src/phaser_notches.hpp"
#include "../../engine/src/swept_delay.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <tuple>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;

namespace {

using C = ChorusSetting;
using P = PhaserSetting;
using F = FlangerSetting;

std::vector<double> click(std::size_t frames)
{
    std::vector<double> signal(frames, 0.0);
    signal[0] = 1.0;
    return signal;
}

double gain_at(const std::vector<double>& response, double hz, double rate)
{
    std::complex<double> sum;
    for (std::size_t n = 0; n < response.size(); ++n) {
        sum += response[n]
               * std::polar(1.0, -2.0 * std::numbers::pi * hz * static_cast<double>(n) / rate);
    }
    return std::abs(sum);
}

// How late the loudest of it is, in frames.
std::size_t loudest(const std::vector<double>& signal, std::size_t from = 0)
{
    std::size_t at = from;
    for (std::size_t n = from; n < signal.size(); ++n) {
        at = std::abs(signal[n]) > std::abs(signal[at]) ? n : at;
    }
    return at;
}

double steepest(const std::vector<double>& signal, std::size_t from)
{
    double most = 0.0;
    for (std::size_t n = std::max<std::size_t>(from, 1); n < signal.size(); ++n) {
        most = std::max(most, std::abs(signal[n] - signal[n - 1]));
    }
    return most;
}

} // namespace

TEST_CASE("Between its samples a delay loses less than 1 dB up to 15 kHz, and never gains 2 %",
          "[engine][FLA-2][TEST-27]")
{
    const BetweenSamples between;
    for (double fraction = 0.0; fraction <= 1.0; fraction += 1.0 / 97.0) {
        const auto weights = between.weights(fraction);
        const std::vector<double> response(weights.begin(), weights.end());
        double least = 1.0;
        double most = 0.0;
        for (double hz = 0.0; hz <= 24000.0; hz += 250.0) {
            const double gain = gain_at(response, hz, 48000.0);
            most = std::max(most, gain);
            least = hz <= 15000.0 ? std::min(least, gain) : least;
        }
        INFO("at " << fraction);
        CHECK(decibels(least) > -1.0);
        CHECK(most < 1.02);
    }
}

TEST_CASE("Without Mix the three put out what comes in, and with it they have the LFO's settings",
          "[engine][FX-3][FX-4][FX-10][TEST-27]")
{
    const StereoSignal in{.left = noise(1, 6000), .right = noise(2, 6000)};
    for (const EffectKind kind :
         {EffectKind::chorus, EffectKind::phaser, EffectKind::flanger}) {
        MeasuredEffect effect(kind, 48000.0);
        effect.set(*effect_type(kind).setting("mix"), 0.0);
        CHECK(effect.latency() == 0);
        CHECK(effect.run(in) == in);
        for (const char* const key :
             {"lfo_waveform", "lfo_synced", "lfo_cycle", "lfo_rate", "lfo_phase"}) {
            const auto own = effect_type(kind).setting(key);
            const auto filters = effect_type(EffectKind::filter).setting(key);
            REQUIRE(own);
            REQUIRE(filters);
            CHECK(effect_type(kind).settings[*own].choices.size()
                  == effect_type(EffectKind::filter).settings[*filters].choices.size());
        }
    }
}

TEST_CASE("The chorus has its voices where the LFO moves them, spread evenly",
          "[engine][CHO-1][FX-10][TEST-27]")
{
    for (const double rate : measured_rates) {
        // The transport stands at the start: a triangle or a sine is where it begins, and the
        // voices a third of a cycle from each other.
        MeasuredEffect chorus(EffectKind::chorus, rate);
        chorus.set_playing(false);
        chorus.set(C::voices, 2.0);
        chorus.set(C::delay, 20.0);
        chorus.set(C::depth, 5.0);
        chorus.set(C::low_dry, 20.0);
        chorus.set(C::lfo_phase, 0.0);
        chorus.set(C::mix, 100.0);
        const auto frames = static_cast<std::size_t>(rate * 0.04);
        const StereoSignal out = chorus.run({.left = click(frames), .right = click(frames)});
        std::vector<double> places;
        std::vector<double> rest = out.left;
        for (int voice = 0; voice < 3; ++voice) {
            const std::size_t at = loudest(rest, 1);
            places.push_back(static_cast<double>(at) * 1000.0 / rate);
            for (std::size_t n = at - 4; n < std::min(at + 5, rest.size()); ++n) {
                rest[n] = 0.0;
            }
        }
        std::ranges::sort(places);
        INFO("at " << rate);
        const double apart = 5.0 * std::sin(2.0 * std::numbers::pi / 3.0);
        CHECK(places[0] == Approx(20.0 - apart).margin(0.05));
        CHECK(places[1] == Approx(20.0).margin(0.05));
        CHECK(places[2] == Approx(20.0 + apart).margin(0.05));
    }
}

TEST_CASE("Under Low Dry the chorus leaves the sound alone, and Width 0 makes its voices mono",
          "[engine][CHO-1][TEST-27]")
{
    MeasuredEffect chorus(EffectKind::chorus, 48000.0);
    chorus.set(C::low_dry, 1000.0);
    chorus.set(C::mix, 100.0);
    const std::vector<double> low = sine(30.0, 48000.0, 24000);
    const StereoSignal out = chorus.run({.left = low, .right = low});
    double off = 0.0;
    for (std::size_t n = 0; n < low.size(); ++n) {
        off = std::max(off, std::abs(out.left[n] - low[n]));
    }
    CHECK(off < 0.1);

    MeasuredEffect narrow(EffectKind::chorus, 48000.0);
    narrow.set(C::width, 0.0);
    narrow.set(C::low_dry, 20.0);
    narrow.set(C::mix, 100.0);
    const std::vector<double> high = sine(2000.0, 48000.0, 24000);
    const StereoSignal mono =
        narrow.run({.left = high, .right = std::vector<double>(high.size(), 0.0)});
    double apart = 0.0;
    double heard = 0.0;
    for (std::size_t n = 4800; n < high.size(); ++n) {
        apart = std::max(apart, std::abs(mono.left[n] - mono.right[n]));
        heard = std::max(heard, std::abs(mono.right[n]));
    }
    CHECK(apart < 0.03); // what is left of the lows' filter
    CHECK(heard > 0.2);
}

TEST_CASE("The phaser's notches lie where they belong at every rate, for any number of stages",
          "[engine][PHA-1][PHA-2][TEST-27]")
{
    for (const double rate : {44100.0, 48000.0, 88200.0, 96000.0, 192000.0}) {
        const PhaserNotches notches(rate);
        for (std::size_t pairs = 1; pairs <= PhaserNotches::most_pairs; ++pairs) {
            double worst = 0.0;
            for (double octaves = 0.03; octaves < 9.9; octaves += 0.17) {
                const double hz = PhaserNotches::lowest_hz * std::exp2(octaves);
                const PhaserNotches::Pairs at = notches.at(pairs, octaves);
                // Half of the phase of all of them, which grows with the frequency.
                const auto phase = [&](double f) {
                    const double t = std::tan(std::numbers::pi * f / rate);
                    double sum = 0.0;
                    for (std::size_t n = 0; n < pairs; ++n) {
                        sum += std::atan2(at.damping[n] * at.pitch[n] * t,
                                          at.pitch[n] * at.pitch[n] - t * t);
                    }
                    return sum;
                };
                for (std::size_t n = 0; n < pairs; ++n) {
                    const double turn = (2.0 * static_cast<double>(n) + 1.0) * std::numbers::pi;
                    const double wanted = hz * std::tan(turn / (4.0 * static_cast<double>(pairs)));
                    if (wanted > 20000.0) {
                        break;
                    }
                    double low = 0.5 * wanted;
                    double high = std::min(1.5 * wanted, 0.499 * rate);
                    for (int half = 0; half < 40; ++half) {
                        const double middle = 0.5 * (low + high);
                        (phase(middle) < 0.5 * turn ? low : high) = middle;
                    }
                    worst = std::max(worst, std::abs(low / wanted - 1.0));
                }
            }
            INFO(2 * pairs << " stages at " << rate);
            CHECK(worst < 0.01);
        }
    }
}

TEST_CASE("At half Mix the phaser takes out its notches and nothing far from them",
          "[engine][PHA-1][PHA-2][TEST-27]")
{
    for (const double rate : measured_rates) {
        MeasuredEffect phaser(EffectKind::phaser, rate);
        phaser.set(P::depth, 0.0);
        phaser.set(P::frequency, 2000.0);
        const auto frames = static_cast<std::size_t>(rate * 0.1);
        const std::vector<double> response =
            phaser.run({.left = click(frames), .right = click(frames)}).left;
        const double first = 2000.0 * std::tan(std::numbers::pi / 8.0);
        const double second = 2000.0 * std::tan(3.0 * std::numbers::pi / 8.0);
        INFO("at " << rate);
        CHECK(decibels(gain_at(response, first, rate)) < -30.0);
        CHECK(decibels(gain_at(response, second, rate)) < -30.0);
        CHECK(decibels(gain_at(response, 2000.0, rate)) == Approx(0.0).margin(0.1));
        CHECK(decibels(gain_at(response, 30.0, rate)) == Approx(0.0).margin(0.1));
    }
    // Feedback lifts what is between them, and never runs away.
    for (const double feedback : {-95.0, 95.0}) {
        MeasuredEffect phaser(EffectKind::phaser, 48000.0);
        phaser.set(P::stages, 5.0);
        phaser.set(P::feedback, feedback);
        phaser.set(P::lfo_synced, 0.0);
        phaser.set(P::lfo_rate, 7.0);
        phaser.set(P::depth, 4.0);
        const StereoSignal out =
            phaser.run({.left = noise(1, 96000), .right = noise(2, 96000)});
        CHECK(std::abs(out.left[loudest(out.left)]) < 20.0);
        std::vector<double> silence(96000, 0.0);
        const StereoSignal after = phaser.run({.left = silence, .right = silence});
        CHECK(std::abs(after.left.back()) < 1.0e-6);
        CHECK_FALSE(phaser.rings());
    }
}

TEST_CASE("The phaser follows the loudness of what comes in", "[engine][PHA-1][TEST-27]")
{
    const auto at = [](double follow, double amplitude) {
        MeasuredEffect phaser(EffectKind::phaser, 48000.0);
        phaser.set(P::stages, 0.0);
        phaser.set(P::frequency, 500.0);
        phaser.set(P::depth, 0.0);
        phaser.set(P::follow, follow);
        const std::vector<double> in = sine(500.0, 48000.0, 24000, amplitude);
        const StereoSignal out = phaser.run({.left = in, .right = in});
        const std::vector<double> late(out.left.begin() + 12000, out.left.end());
        return decibels(tone(late, 500.0, 48000.0).amplitude / amplitude);
    };
    CHECK(at(0.0, 0.5) < -40.0); // in its notch
    CHECK(at(50.0, 0.0001) < -40.0);
    CHECK(at(50.0, 0.5) > -10.0);
    CHECK(at(-50.0, 0.5) > -10.0);
}

TEST_CASE("The flanger is a comb of the delay it is set to, and Feedback makes it steep",
          "[engine][FLA-1][FLA-2][TEST-27]")
{
    for (const double rate : measured_rates) {
        for (const double ms : {0.1, 1.2, 20.0}) {
            MeasuredEffect flanger(EffectKind::flanger, rate);
            flanger.set(F::delay, ms);
            flanger.set(F::depth, 0.0);
            const auto frames = static_cast<std::size_t>(rate * 0.1);
            const std::vector<double> response =
                flanger.run({.left = click(frames), .right = click(frames)}).left;
            INFO(ms << " ms at " << rate);
            CHECK(decibels(gain_at(response, 500.0 / ms, rate)) < -40.0);
            CHECK(decibels(gain_at(response, 1000.0 / ms, rate)) == Approx(0.0).margin(0.3));
        }
    }
    for (const double feedback : {-98.0, 98.0}) {
        MeasuredEffect flanger(EffectKind::flanger, 48000.0);
        flanger.set(F::feedback, feedback);
        flanger.set(F::delay, 0.05);
        flanger.set(F::lfo_waveform, 4.0);
        const StereoSignal out =
            flanger.run({.left = noise(1, 96000), .right = noise(2, 96000)});
        CHECK(std::abs(out.left[loudest(out.left)]) < 5.0);
        std::vector<double> silence(240000, 0.0);
        const StereoSignal after = flanger.run({.left = silence, .right = silence});
        CHECK(std::abs(after.left.back()) < 1.0e-6);
        CHECK_FALSE(flanger.rings());
    }
}

TEST_CASE("In Through Zero the delay passes the dry sound, which is late by 5 ms",
          "[engine][FLA-1][FX-7][TEST-27]")
{
    for (const double rate : measured_rates) {
        MeasuredEffect flanger(EffectKind::flanger, rate);
        flanger.set(F::through_zero, 1.0);
        flanger.set(F::depth, 0.0);
        const std::size_t late = flanger.latency();
        CHECK(late == static_cast<std::size_t>(std::lround(rate * 0.005)));
        // Without a way to go, it is the dry sound itself.
        const std::vector<double> in = noise(3, 6000);
        const StereoSignal out = flanger.run({.left = in, .right = in});
        double off = 0.0;
        for (std::size_t n = late; n < in.size(); ++n) {
            off = std::max(off, std::abs(out.left[n] - in[n - late]));
        }
        CHECK(off < 1.0e-6);

        // The other goes from before it to after it.
        const auto place = [&](double phase) {
            MeasuredEffect moved(EffectKind::flanger, rate);
            moved.set_playing(false);
            moved.set(F::through_zero, 1.0);
            moved.set(F::depth, 3.0);
            moved.set(F::lfo_phase, phase);
            moved.set(F::mix, 100.0);
            const auto frames = static_cast<std::size_t>(rate * 0.02);
            const StereoSignal heard =
                moved.run({.left = click(frames), .right = click(frames)});
            return static_cast<double>(loudest(heard.right)) * 1000.0 / rate;
        };
        CHECK(place(90.0) == Approx(8.0).margin(0.05));
        CHECK(place(270.0) == Approx(2.0).margin(0.05));
    }
}

TEST_CASE("Nothing that is changed clicks, nor does an LFO with edges",
          "[engine][CHO-1][PHA-1][FLA-1][FX-2][TEST-27]")
{
    const double rate = 48000.0;
    const std::vector<double> in = sine(100.0, rate, 24000, 0.2);
    for (const auto& [kind, setting, value] :
         {std::tuple{EffectKind::chorus, C::voices, 0.0},
          std::tuple{EffectKind::chorus, C::delay, 30.0},
          std::tuple{EffectKind::chorus, C::lfo_waveform, 4.0},
          std::tuple{EffectKind::phaser, P::stages, 4.0},
          std::tuple{EffectKind::phaser, P::lfo_waveform, 4.0},
          std::tuple{EffectKind::flanger, F::delay, 10.0},
          std::tuple{EffectKind::flanger, F::lfo_waveform, 4.0},
          std::tuple{EffectKind::flanger, F::lfo_phase, 180.0}}) {
        MeasuredEffect effect(kind, rate);
        effect.set(*effect_type(kind).setting("lfo_synced"), 0.0);
        effect.set(*effect_type(kind).setting("lfo_rate"), 5.0);
        (void)effect.run({.left = in, .right = in});
        effect.set(setting, value);
        const StereoSignal out = effect.run({.left = in, .right = in});
        INFO("setting " << setting << " to " << value);
        // A sample's step of the sine is 0.0026; a glide of a few ms makes it some times that.
        CHECK(steepest(out.left, 0) < 0.03);
        CHECK(steepest(out.right, 0) < 0.03);
    }
}

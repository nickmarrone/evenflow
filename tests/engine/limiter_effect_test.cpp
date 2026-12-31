// SPDX-License-Identifier: AGPL-3.0-or-later

// What the limiter does to the sound (LIM-1 to LIM-3), measured by itself at every rate
// (TEST-27).

#include "effect_measurements.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;

namespace {

using S = LimiterSetting;

double largest(const std::vector<double>& signal, std::size_t from = 0)
{
    double most = 0.0;
    for (std::size_t n = from; n < signal.size(); ++n) {
        most = std::max(most, std::abs(signal[n]));
    }
    return most;
}

// The largest at 16 times the rate, by a sinc much longer than the limiter's own.
double largest_between(const std::vector<double>& signal, std::size_t from, std::size_t to)
{
    constexpr int reach = 128;
    constexpr int points = 16;
    std::vector<std::vector<double>> weights(points);
    for (int point = 0; point < points; ++point) {
        for (int n = -reach + 1; n <= reach; ++n) {
            const double x = n - static_cast<double>(point) / points;
            const double angle = std::numbers::pi * x;
            const double window = 0.5 + 0.5 * std::cos(angle / (reach + 1));
            weights[static_cast<std::size_t>(point)].push_back(
                x == 0.0 ? 1.0 : std::sin(angle) / angle * window);
        }
    }
    double most = 0.0;
    for (std::size_t at = from + reach; at + reach < to; ++at) {
        for (const auto& row : weights) {
            double sum = 0.0;
            for (std::size_t n = 0; n < row.size(); ++n) {
                sum += row[n] * signal[at + 1 + n - reach];
            }
            most = std::max(most, std::abs(sum));
        }
    }
    return most;
}

// Bursts, clicks, steps and noise, one after another: what is hard to limit.
std::vector<double> hard_signal(double rate, std::uint32_t seed)
{
    const auto part = static_cast<std::size_t>(rate / 20.0);
    std::vector<double> signal;
    const auto add = [&](std::vector<double> more) {
        signal.insert(signal.end(), more.begin(), more.end());
    };
    add(sine(60.0, rate, part, 3.0));
    add(std::vector<double>(part, 0.0));
    add(noise(seed, part, 2.0));
    add(std::vector<double>(part / 4, 1.7));
    add(std::vector<double>(part / 4, -1.7));
    add(sine(15000.0, rate, part, 1.4));
    std::vector<double> clicks(part, 0.01);
    for (std::size_t n = 0; n < clicks.size(); n += 97) {
        clicks[n] = n % 2 == 0 ? 12.0 : -5.0;
    }
    add(std::move(clicks));
    add(sine(997.0, rate, part, 0.2));
    return signal;
}

} // namespace

TEST_CASE("No sample of a limiter is above its ceiling", "[engine][LIM-1][LIM-2][TEST-27]")
{
    for (const double rate : measured_rates) {
        const std::vector<double> left = hard_signal(rate, 1);
        std::vector<double> right = hard_signal(rate, 2);
        std::ranges::reverse(right);
        for (const double place : {0.0, 1.0, 2.0}) {
            for (const double between : {0.0, 1.0}) {
                for (const double automatic : {0.0, 1.0}) {
                    MeasuredEffect limiter(EffectKind::limiter, rate);
                    limiter.set(S::gain, 9.0);
                    limiter.set(S::ceiling, -3.0);
                    limiter.set(S::release, 1.0);
                    limiter.set(S::release_auto, automatic);
                    limiter.set(S::between, between);
                    limiter.set(S::look_ahead, place);
                    limiter.set(S::link, 40.0);
                    const StereoSignal out = limiter.run({.left = left, .right = right});
                    INFO(rate << " Hz, look-ahead " << place << ", between " << between);
                    const double ceiling = std::pow(10.0, -3.0 / 20.0);
                    CHECK(largest(out.left) <= ceiling);
                    CHECK(largest(out.right) <= ceiling);
                    CHECK(largest(out.left) > 0.9 * ceiling);
                }
            }
        }
    }
}

TEST_CASE("Moving a limiter's settings lets no sample above its ceiling",
          "[engine][LIM-1][FX-2][TEST-27]")
{
    const double rate = 48000.0;
    MeasuredEffect limiter(EffectKind::limiter, rate);
    limiter.set(S::ceiling, -6.0);
    limiter.move(S::gain, [](std::size_t n) { return 12.0 + 12.0 * std::sin(0.003 * static_cast<double>(n)); });
    limiter.move(S::link, [](std::size_t n) { return n / 700 % 2 == 0 ? 0.0 : 100.0; });
    limiter.move(S::release, [](std::size_t n) { return n / 900 % 2 == 0 ? 1.0 : 1000.0; });
    const double ceiling = std::pow(10.0, -6.0 / 20.0);
    for (const double place : {1.0, 0.0, 2.0, 0.0}) { // each goes on from the last
        limiter.set(S::look_ahead, place);
        limiter.set(S::between, place);
        limiter.set(S::release_auto, place == 0.0 ? 1.0 : 0.0);
        const StereoSignal out =
            limiter.run({.left = hard_signal(rate, 3), .right = hard_signal(rate, 4)});
        CHECK(largest(out.left) <= ceiling);
        CHECK(largest(out.right) <= ceiling);
    }
}

TEST_CASE("Between the samples a limiter holds its ceiling within a tenth of a decibel",
          "[engine][LIM-2][TEST-27]")
{
    for (const double rate : measured_rates) {
        const auto frames = static_cast<std::size_t>(rate / 25.0);
        // The highest between its samples, a quarter of the rate, and others up to 20 kHz.
        for (const double hz : {997.0, 5000.0, 11025.1, rate / 4.0, 15000.0, 18000.0, 20000.0}) {
            std::vector<double> signal(frames);
            for (std::size_t n = 0; n < frames; ++n) {
                signal[n] = 1.6
                            * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(n) / rate
                                       + 0.25 * std::numbers::pi);
            }
            MeasuredEffect limiter(EffectKind::limiter, rate);
            const StereoSignal out = limiter.run({.left = signal, .right = signal});
            const double level = decibels(largest_between(out.left, frames / 2, frames));
            INFO(hz << " Hz at " << rate);
            CHECK(level < -0.3 + 0.1);
            CHECK(level > -0.3 - 0.2);
        }
        // Two tones that beat, so that the gain moves all the time.
        std::vector<double> beat = sine(9000.0, rate, frames, 1.5);
        const std::vector<double> other = sine(10700.0, rate, frames, 1.5);
        std::ranges::transform(beat, other, beat.begin(), std::plus{});
        MeasuredEffect limiter(EffectKind::limiter, rate);
        const StereoSignal out = limiter.run({.left = beat, .right = beat});
        CHECK(decibels(largest_between(out.left, frames / 2, frames)) < -0.2);
    }
}

TEST_CASE("A limiter with nothing to do puts out what comes in, as late as it looks ahead",
          "[engine][LIM-1][LIM-2][FX-3][FX-7][TEST-27]")
{
    for (const double rate : measured_rates) {
        for (std::size_t place = 0; place < LimiterLookAhead::count; ++place) {
            MeasuredEffect limiter(EffectKind::limiter, rate);
            limiter.set(S::look_ahead, static_cast<double>(place));
            const std::size_t late = limiter.latency();
            CHECK(late == static_cast<std::size_t>(std::llround(
                      LimiterLookAhead::milliseconds[place] * 1.0e-3 * rate)));
            const StereoSignal in{.left = noise(5, 6000, 0.3), .right = noise(6, 6000, 0.3)};
            const StereoSignal out = limiter.run(in);
            bool same = true;
            for (std::size_t n = late; n < 6000; ++n) {
                same = same && out.left[n] == in.left[n - late]
                       && out.right[n] == in.right[n - late];
            }
            CHECK(same);
            CHECK(limiter.take_reading()->reduction_db == 0.0);
        }
    }
}

TEST_CASE("A limiter lets go in its time, and by itself quickly after a peak",
          "[engine][LIM-1][TEST-27]")
{
    // Down by 12 dB, for a moment or for long; then how long until 1.2 dB are left.
    const auto time_ms = [](double rate, double loud_seconds, double release_ms, bool automatic) {
        MeasuredEffect limiter(EffectKind::limiter, rate);
        limiter.set(S::ceiling, 0.0);
        limiter.set(S::release, release_ms);
        limiter.set(S::between, 0.0); // a step goes higher between its samples
        limiter.set(S::release_auto, automatic ? 1.0 : 0.0);
        const auto loud = static_cast<std::size_t>(rate * loud_seconds);
        std::vector<double> in(loud + static_cast<std::size_t>(rate * 2.0), 0.1);
        std::fill_n(in.begin(), loud, std::pow(10.0, 12.0 / 20.0));
        const std::size_t late = limiter.latency();
        const StereoSignal out = limiter.run({.left = in, .right = in});
        std::size_t at = loud + late;
        while (at < out.left.size() && out.left[at] < 0.1 * std::pow(10.0, -1.2 / 20.0)) {
            ++at;
        }
        return static_cast<double>(at - loud - late) / rate * 1000.0;
    };
    for (const double rate : measured_rates) {
        // The look-ahead of 3 ms holds it, and smooths it.
        CHECK(time_ms(rate, 0.2, 100.0, false) == Approx(100.0).margin(5.0));
        CHECK(time_ms(rate, 0.2, 500.0, false) == Approx(500.0).margin(5.0));
        const double after_a_peak = time_ms(rate, 0.002, 500.0, true);
        const double after_long = time_ms(rate, 1.0, 1.0, true);
        CHECK(after_a_peak < 70.0);
        CHECK(after_long > 500.0);
    }
}

TEST_CASE("Link says how far one side of a limiter is turned down with the other",
          "[engine][LIM-3][TEST-27]")
{
    for (const auto& [link, quiet_side_db] :
         {std::pair{0.0, 0.0}, std::pair{50.0, -6.0}, std::pair{100.0, -12.0}}) {
        MeasuredEffect limiter(EffectKind::limiter, 48000.0);
        limiter.set(S::ceiling, 0.0);
        limiter.set(S::link, link);
        limiter.set(S::between, 0.0);
        const StereoSignal out =
            limiter.run({.left = std::vector<double>(4800, std::pow(10.0, 12.0 / 20.0)),
                         .right = std::vector<double>(4800, 0.1)});
        CHECK(decibels(out.left.back()) == Approx(0.0).margin(0.001));
        CHECK(decibels(out.right.back() / 0.1) == Approx(quiet_side_db).margin(0.001));
        const auto reading = limiter.take_reading();
        REQUIRE(reading);
        CHECK(reading->input_db == Approx(12.0).margin(0.001));
        CHECK(reading->reduction_db == Approx(12.0).margin(0.001));
    }
}

TEST_CASE("A limiter is silent again after its look-ahead, and goes on letting go meanwhile",
          "[engine][LIM-1][FX-5][TEST-27]")
{
    const double rate = 48000.0;
    MeasuredEffect limiter(EffectKind::limiter, rate);
    limiter.set(S::ceiling, 0.0);
    limiter.set(S::release_auto, 0.0);
    limiter.set(S::release, 100.0);
    CHECK_FALSE(limiter.rings());
    (void)limiter.run({.left = std::vector<double>(4800, 4.0), .right = std::vector<double>(4800, 4.0)});
    CHECK(limiter.rings());
    const std::vector<double> silence(limiter.latency(), 0.0);
    (void)limiter.run({.left = silence, .right = silence});
    CHECK_FALSE(limiter.rings());
    for (int n = 0; n < 150; ++n) {
        limiter.skip(64); // 200 ms in all
    }
    const std::vector<double> quiet(1000, 0.1);
    const StereoSignal out = limiter.run({.left = quiet, .right = quiet});
    CHECK(decibels(out.left[200] / 0.1) == Approx(-0.12).margin(0.02));
}

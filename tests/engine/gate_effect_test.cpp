// SPDX-License-Identifier: AGPL-3.0-or-later

// What the gate does to the sound (GAT-1 to GAT-3), measured by itself at every rate (TEST-27).

#include "effect_measurements.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;

namespace {

using S = GateSetting;

double gain_of(double db)
{
    return std::pow(10.0, db / 20.0);
}

// One level after another, each for as long as it says.
StereoSignal levels(double rate, const std::vector<std::pair<double, double>>& db_and_ms)
{
    std::vector<double> signal;
    for (const auto& [db, ms] : db_and_ms) {
        signal.insert(signal.end(), static_cast<std::size_t>(std::llround(ms * 1.0e-3 * rate)),
                      gain_of(db));
    }
    return {.left = signal, .right = signal};
}

std::size_t at_ms(double rate, double ms)
{
    return static_cast<std::size_t>(std::llround(ms * 1.0e-3 * rate));
}

} // namespace

TEST_CASE("A gate opens at its threshold and closes lower, by its hysteresis",
          "[engine][GAT-1][TEST-27]")
{
    for (const double rate : measured_rates) {
        MeasuredEffect gate(EffectKind::gate, rate);
        gate.set(S::threshold, -30.0);
        gate.set(S::hysteresis, 6.0);
        gate.set(S::attack, 0.02);
        gate.set(S::hold, 0.0);
        gate.set(S::release, 1.0);
        const StereoSignal in =
            levels(rate, {{-30.1, 20}, {-29.9, 20}, {-35.9, 20}, {-36.1, 20}, {-30.1, 20}});
        const StereoSignal out = gate.run(in);
        const auto gain_at = [&](double ms) {
            return out.left[at_ms(rate, ms)] / in.left[at_ms(rate, ms)];
        };
        CHECK(gain_at(19.0) == 0.0);
        CHECK(gain_at(39.0) == 1.0);
        CHECK(gain_at(59.0) == 1.0);
        CHECK(gain_at(79.0) == 0.0);
        CHECK(gain_at(99.0) == 0.0);
    }
}

TEST_CASE("A gate takes its attack, hold and release", "[engine][GAT-1][GAT-2][TEST-27]")
{
    for (const double rate : measured_rates) {
        MeasuredEffect gate(EffectKind::gate, rate);
        gate.set(S::threshold, -30.0);
        gate.set(S::range, -20.0); // a gain of 0.1 when it is shut
        gate.set(S::attack, 10.0);
        gate.set(S::hold, 40.0);
        gate.set(S::release, 100.0);
        const StereoSignal in = levels(rate, {{-60, 50}, {-10, 100}, {-60, 400}});
        const StereoSignal out = gate.run(in);
        const auto gain_at = [&](double ms) {
            return out.left[at_ms(rate, ms)] / in.left[at_ms(rate, ms)];
        };
        CHECK(gain_at(49.0) == Approx(0.1));
        CHECK(gain_at(60.0) == Approx(0.91).margin(0.005)); // 90 % of the way
        CHECK(gain_at(189.0) == 1.0);
        CHECK(gain_at(290.0) == Approx(0.19).margin(0.005));
        CHECK(gate.take_reading()->reduction_db == Approx(20.0).margin(0.01));
    }
}

TEST_CASE("Turned over, a gate lets through only what is below its threshold",
          "[engine][GAT-2][TEST-27]")
{
    MeasuredEffect gate(EffectKind::gate, 48000.0);
    gate.set(S::threshold, -30.0);
    gate.set(S::hold, 0.0);
    gate.set(S::release, 1.0);
    gate.set(S::turn_over, 1.0);
    const StereoSignal in = levels(48000.0, {{-40, 20}, {-10, 20}, {-40, 20}});
    const StereoSignal out = gate.run(in);
    CHECK(out.left[at_ms(48000.0, 10)] == in.left[at_ms(48000.0, 10)]);
    CHECK(out.left[at_ms(48000.0, 39)] == 0.0);
    CHECK(out.left[at_ms(48000.0, 59)] == in.left[at_ms(48000.0, 59)]);
}

TEST_CASE("A gate that looks ahead is open before the sound comes", "[engine][GAT-2][FX-7][TEST-27]")
{
    for (const double rate : measured_rates) {
        for (std::size_t place = 0; place < GateLookAhead::count; ++place) {
            MeasuredEffect gate(EffectKind::gate, rate);
            gate.set(S::attack, 0.1);
            gate.set(S::look_ahead, static_cast<double>(place));
            const std::size_t late = gate.latency();
            CHECK(late == at_ms(rate, GateLookAhead::milliseconds[place]));
            const StereoSignal in = levels(rate, {{-60, 20}, {-6, 20}});
            const StereoSignal out = gate.run(in);
            const std::size_t first = at_ms(rate, 20) + late;
            // It has gone at least 99.99 % of the way by then, or has only just begun.
            CHECK((out.left[first] / in.left[at_ms(rate, 20)] > 0.9999) == (place != 0));
        }
    }
}

TEST_CASE("A gate that turns nothing down, or is not mixed in, puts out what comes in",
          "[engine][GAT-1][FX-3][FX-4][TEST-27]")
{
    const StereoSignal in{.left = noise(1, 9000, 0.2), .right = noise(2, 9000, 0.01)};
    for (const std::size_t setting : {S::range, S::mix}) {
        MeasuredEffect gate(EffectKind::gate, 48000.0);
        gate.set(S::threshold, -15.0);
        gate.set(setting, 0.0);
        CHECK(gate.run(in) == in);
    }
    MeasuredEffect gate(EffectKind::gate, 48000.0);
    gate.set(S::threshold, -15.0);
    gate.set(S::hold, 0.0);
    CHECK_FALSE(gate.run(in) == in);
}

TEST_CASE("A gate goes on closing through silence", "[engine][GAT-2][FX-5][TEST-27]")
{
    const double rate = 48000.0;
    MeasuredEffect played(EffectKind::gate, rate);
    MeasuredEffect skipped(EffectKind::gate, rate);
    const StereoSignal loud = levels(rate, {{-6, 50}});
    const std::vector<double> silence(64 * 60, 0.0); // 80 ms
    for (MeasuredEffect* const gate : {&played, &skipped}) {
        gate->set(S::hold, 20.0);
        gate->set(S::release, 200.0);
        (void)gate->run(loud);
        CHECK_FALSE(gate->rings());
    }
    (void)played.run({.left = silence, .right = silence});
    for (int n = 0; n < 60; ++n) {
        skipped.skip(64);
    }
    // Heard on a sound that does not open it.
    const StereoSignal quiet = levels(rate, {{-50, 10}});
    const double as_played = played.run(quiet).left.front() / quiet.left.front();
    const double as_skipped = skipped.run(quiet).left.front() / quiet.left.front();
    CHECK(as_played == Approx(std::pow(0.1, 60.0 / 200.0)).margin(0.01));
    CHECK(as_skipped == Approx(as_played).margin(0.01));
}

// SPDX-License-Identifier: AGPL-3.0-or-later

// What the tuner hears (TUN-4): the pitch of a sound of any waveform, within 0.2 cents.

#include <evenflow/engine/heard_pitch.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using evenflow::engine::cents_above;
using evenflow::engine::hear_pitch;
using evenflow::engine::HeardPitch;

namespace {

enum class Wave { sine, saw, pulse };

// The wave with nothing above half the sample rate, at a level of 1, a frame at a time.
double wave_at(Wave wave, double phase, double hz, double rate)
{
    const int harmonics =
        wave == Wave::sine ? 1 : std::max(1, std::min(200, static_cast<int>(0.45 * rate / hz)));
    double sum = 0.0;
    for (int n = 1; n <= harmonics; ++n) {
        const double turn = 2.0 * std::numbers::pi * n * phase;
        const double each = wave == Wave::pulse // open for 5 % of the period
                                ? std::sin(std::numbers::pi * n * 0.05) * std::cos(turn)
                                : std::sin(turn);
        sum += each / n;
    }
    return wave == Wave::sine ? sum : sum * 2.0 / std::numbers::pi;
}

struct Sound {
    double rate = 48'000.0;
    double hz = 440.0;
    double level_db = -12.0;
    double noise_db = -200.0; // below the level
    double vibrato_cents = 0.0;
};

std::vector<float> sound(Wave wave, const Sound& of)
{
    std::vector<float> made(static_cast<std::size_t>(std::ceil(
        of.rate * std::max(HeardPitch::least_seconds, HeardPitch::least_periods / of.hz))));
    std::minstd_rand random(17);
    std::normal_distribution<double> noise(0.0, std::pow(10.0, of.noise_db / 20.0));
    const double level = std::pow(10.0, of.level_db / 20.0);
    double phase = 0.123;
    for (std::size_t n = 0; n < made.size(); ++n) {
        const double time = static_cast<double>(n) / of.rate;
        made[n] = static_cast<float>(level * (wave_at(wave, phase, of.hz, of.rate) + noise(random))
                                     + 0.01);
        const double bent =
            of.vibrato_cents * std::sin(2.0 * std::numbers::pi * 5.0 * time) / 1'200.0;
        phase += of.hz * std::exp2(bent) / of.rate;
        phase -= std::floor(phase);
    }
    return made;
}

} // namespace

TEST_CASE("The pitch of any waveform is told within 0.2 cents after 20 periods",
          "[engine][TUN-4]")
{
    const Wave wave = GENERATE(Wave::sine, Wave::saw, Wave::pulse);
    const double rate = GENERATE(44'100.0, 48'000.0, 96'000.0);
    for (const double hz : {16.0, 23.7, 32.703, 65.41, 110.3, 261.63, 443.21, 1'046.5, 2'093.7,
                            4'186.01, 7'902.1}) {
        const auto heard = hear_pitch(sound(wave, {.rate = rate, .hz = hz}), rate);
        INFO("wave " << static_cast<int>(wave) << " at " << hz << " Hz, " << rate);
        REQUIRE(heard);
        CHECK(std::abs(cents_above(heard->hz, hz)) < 0.2);
        CHECK(heard->steady());
    }
}

TEST_CASE("A faint sound with noise beneath it is told within 0.2 cents", "[engine][TUN-4]")
{
    const Wave wave = GENERATE(Wave::sine, Wave::saw, Wave::pulse);
    for (const double hz : {32.703, 73.4, 261.63, 1'046.5, 4'186.01}) {
        const auto heard = hear_pitch(
            sound(wave, {.hz = hz, .level_db = -37.0, .noise_db = -40.0}), 48'000.0);
        INFO("wave " << static_cast<int>(wave) << " at " << hz << " Hz");
        REQUIRE(heard);
        CHECK(std::abs(cents_above(heard->hz, hz)) < 0.2);
        CHECK(heard->steady());
    }
}

TEST_CASE("Vibrato is not steady, and silence and noise have no pitch", "[engine][TUN-4]")
{
    for (const double hz : {65.41, 440.0, 2'000.0}) {
        const auto heard = hear_pitch(sound(Wave::saw, {.hz = hz, .vibrato_cents = 15.0}), 48'000.0);
        INFO(hz);
        REQUIRE(heard);
        CHECK_FALSE(heard->steady());
    }
    const std::vector<float> silence(20'000, 0.2f);
    CHECK_FALSE(hear_pitch(silence, 48'000.0));
    CHECK_FALSE(hear_pitch({}, 48'000.0));
    std::vector<float> noise(20'000);
    std::minstd_rand random(3);
    std::normal_distribution<float> level(0.0f, 0.1f);
    std::ranges::generate(noise, [&] { return level(random); });
    CHECK_FALSE(hear_pitch(noise, 48'000.0));
}

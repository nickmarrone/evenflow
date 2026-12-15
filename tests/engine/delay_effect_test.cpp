// SPDX-License-Identifier: AGPL-3.0-or-later

// What the delay does to the sound (DLY-1..6, FX-2..6), measured by itself at
// every rate (TEST-6). In a track's chain it is in effect_playback_test.cpp.

#include "effect_measurements.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;

namespace {

using Setting = DelaySetting;

// A delay whose two sides have the same free time in milliseconds.
void set_free(MeasuredEffect& delay, double ms)
{
    delay.set(Setting::synced, 0.0);
    delay.set(Setting::left_time, ms);
    delay.set(Setting::right_time, ms);
}

// A delay on one synced note, on both sides.
void set_synced(MeasuredEffect& delay, std::size_t note)
{
    delay.set(Setting::synced, 1.0);
    delay.set(Setting::left_note, static_cast<double>(note));
    delay.set(Setting::right_note, static_cast<double>(note));
}

StereoSignal silence(double /*rate*/, std::size_t frames)
{
    return {.left = std::vector<double>(frames, 0.0), .right = std::vector<double>(frames, 0.0)};
}

// How many times a signal crosses zero going up, over `frames` frames.
std::size_t upward_crossings(const std::vector<double>& signal, std::size_t from, std::size_t to)
{
    std::size_t count = 0;
    for (std::size_t n = from + 1; n < to && n < signal.size(); ++n) {
        if (signal[n - 1] < 0.0 && signal[n] >= 0.0) {
            ++count;
        }
    }
    return count;
}

double rms(const std::vector<double>& signal, std::size_t from, std::size_t to)
{
    double sum = 0.0;
    const std::size_t count = std::min(to, signal.size()) - std::min(from, signal.size());
    for (std::size_t n = from; n < to && n < signal.size(); ++n) {
        sum += signal[n] * signal[n];
    }
    return count == 0 ? 0.0 : std::sqrt(sum / static_cast<double>(count));
}

double peak(const std::vector<double>& signal, std::size_t from, std::size_t to)
{
    double most = 0.0;
    for (std::size_t n = from; n < to && n < signal.size(); ++n) {
        most = std::max(most, std::abs(signal[n]));
    }
    return most;
}

// Whether a signal is silent apart from the places named.
void check_only_echoes(const std::vector<double>& signal,
                       const std::vector<std::pair<std::size_t, double>>& echoes)
{
    std::vector<double> copy = signal;
    for (const auto& [at, amplitude] : echoes) {
        REQUIRE(at < copy.size());
        INFO("echo at " << at);
        CHECK(copy[at] == Approx(amplitude).margin(1e-12));
        copy[at] = 0.0;
    }
    for (std::size_t n = 0; n < copy.size(); ++n) {
        if (copy[n] != 0.0) {
            INFO("unexpected sample at " << n << ": " << copy[n]);
            FAIL_CHECK("unexpected sample");
            break;
        }
    }
}

} // namespace

TEST_CASE("Delay echoes land on their exact samples, free and synced",
          "[engine][DLY-1][DLY-4][TEST-6]")
{
    SECTION("free 250 ms, feedback 50 %")
    {
        const double rate = GENERATE(from_range(measured_rates));
        const auto frames = static_cast<std::size_t>(std::lround(rate * 0.25));
        const auto length = 3 * frames + 100;
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, 250.0);
        delay.set(Setting::feedback, 50.0);
        StereoSignal in = silence(rate, length);
        in.left[0] = 1.0;
        const StereoSignal out = delay.run(std::move(in));
        check_only_echoes(out.left, {{frames, 1.0},
                                     {2 * frames, 0.5},
                                     {3 * frames, 0.25}});
        CHECK(out.right == std::vector<double>(length, 0.0));
    }

    SECTION("synced 1/8 dotted at 120 BPM, feedback 50 %")
    {
        constexpr double rate = 48000.0;
        // A 1/8 dotted note is 3 sixteenths: 60480 ticks. At 120 BPM and
        // 48 kHz one frame is 3.36 ticks, so it is 18000 frames.
        constexpr std::size_t samples = 18000;
        constexpr std::size_t length = 3 * samples + 100;
        MeasuredEffect delay(EffectKind::delay, rate);
        set_synced(delay, DelayNote::eighth_dotted);
        delay.set(Setting::feedback, 50.0);
        delay.move_tempo([](std::size_t) { return 120.0; });
        StereoSignal in = silence(rate, length);
        in.left[0] = 1.0;
        const StereoSignal out = delay.run(std::move(in));
        check_only_echoes(out.left, {{samples, 1.0},
                                     {2 * samples, 0.5},
                                     {3 * samples, 0.25}});
        CHECK(out.right == std::vector<double>(length, 0.0));
    }
}

TEST_CASE("A synced delay follows a tempo change, with Glide and with Fade",
          "[engine][DLY-1][DLY-2][TEST-6]")
{
    constexpr double rate = 48000.0;
    SECTION("Glide")
    {
        MeasuredEffect delay(EffectKind::delay, rate);
        set_synced(delay, DelayNote::quarter);
        delay.set(Setting::feedback, 0.0);
        delay.move_tempo([](std::size_t n) { return n < 40000 ? 120.0 : 150.0; });
        constexpr std::size_t changed = 100000;
        constexpr std::size_t at_150 = 19200; // 1/4 note at 150 BPM, 48 kHz
        const std::size_t length = changed + at_150 + 100;
        StereoSignal in = silence(rate, length);
        in.left[0] = 1.0;
        in.left[changed] = 1.0;
        const StereoSignal out = delay.run(std::move(in));
        CHECK(out.left[24000] == Approx(1.0).margin(1e-12));
        INFO("the echo of the impulse sent after the tempo change");
        CHECK(out.left[changed + at_150] == Approx(1.0).margin(1e-12));
        CHECK(out.right == std::vector<double>(length, 0.0));
    }

    SECTION("Fade")
    {
        MeasuredEffect delay(EffectKind::delay, rate);
        set_synced(delay, DelayNote::quarter);
        delay.set(Setting::feedback, 0.0);
        delay.set(Setting::change, static_cast<double>(DelayChange::fade));
        delay.move_tempo([](std::size_t n) { return n < 40000 ? 120.0 : 150.0; });
        constexpr std::size_t after_fade = 40000 + 2400; // 50 ms
        constexpr std::size_t at_150 = 19200;
        StereoSignal in = silence(rate, after_fade + at_150 + 100);
        in.left[0] = 1.0;
        in.left[after_fade] = 1.0;
        const StereoSignal out = delay.run(std::move(in));
        // The first echo is from before the change.
        CHECK(out.left[24000] == Approx(1.0).margin(1e-12));
        // The impulse sent as the fade completes echoes at the new time.
        CHECK(out.left[after_fade + at_150] == Approx(1.0).margin(1e-12));
    }
}

TEST_CASE("Glide bends the pitch of what is already in the delay", "[engine][DLY-2][TEST-6]")
{
    constexpr double rate = 48000.0;
    constexpr std::size_t change_at = 24000;
    const std::size_t frames = static_cast<std::size_t>(rate * 1.4);
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 500.0);
    delay.set(Setting::feedback, 0.0);
    delay.move(Setting::left_time, [](std::size_t n) {
        return n < 24000 ? 500.0 : 250.0;
    });
    delay.move(Setting::right_time, [](std::size_t n) {
        return n < 24000 ? 500.0 : 250.0;
    });
    StereoSignal in{.left = sine(1000.0, rate, frames, 0.5),
                    .right = sine(1000.0, rate, frames, 0.5)};
    const StereoSignal out = delay.run(std::move(in));

    // 100 ms after the change, the one-pole has done 90 % of its travel:
    // the read head has moved through about 325 ms of sound in 100 ms, so the
    // echo is well above 1 kHz.
    const std::size_t during_from = change_at;
    const std::size_t during_to = change_at + 4800;
    const double during =
        static_cast<double>(upward_crossings(out.left, during_from, during_to)) * rate
        / static_cast<double>(during_to - during_from);
    INFO("frequency during glide: " << during << " Hz");
    CHECK(during > 1300.0);

    // Once settled it is 1 kHz again.
    const std::size_t after_from = change_at + 28800;
    const std::size_t after_to = after_from + 9600;
    const double after =
        static_cast<double>(upward_crossings(out.left, after_from, after_to)) * rate
        / static_cast<double>(after_to - after_from);
    INFO("frequency after glide: " << after << " Hz");
    CHECK(after == Approx(1000.0).margin(25.0));

    // No click in the output: the highest pitch it reaches is a smooth
    // high-frequency sine, whose own largest step is about 0.44.
    CHECK(largest_step(out.left) < 0.5);
}

TEST_CASE("Fade crosses to a new time without changing pitch", "[engine][DLY-2][TEST-6]")
{
    constexpr double rate = 48000.0;
    constexpr std::size_t change_at = 24000;
    {
        const std::size_t frames = static_cast<std::size_t>(rate * 1.2);
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, 500.0);
        delay.set(Setting::change, static_cast<double>(DelayChange::fade));
        delay.set(Setting::feedback, 0.0);
        delay.move(Setting::left_time, [](std::size_t n) {
            return n < 24000 ? 500.0 : 250.0;
        });
        delay.move(Setting::right_time, [](std::size_t n) {
            return n < 24000 ? 500.0 : 250.0;
        });
        StereoSignal in{.left = sine(1000.0, rate, frames, 0.5),
                        .right = sine(1000.0, rate, frames, 0.5)};
        const StereoSignal out = delay.run(std::move(in));
        // Both heads carry 1 kHz: the sum is still 1 kHz.
        const std::size_t during_to = change_at + 9600;
        const double during =
            static_cast<double>(upward_crossings(out.left, change_at, during_to)) * rate
            / static_cast<double>(during_to - change_at);
        INFO("frequency during fade: " << during << " Hz");
        CHECK(during == Approx(1000.0).margin(25.0));
    }

    SECTION("within 50 ms the echo comes from the new time")
    {
        const std::size_t impulse_at = change_at + 2400 + 1000; // after the 50 ms fade
        constexpr std::size_t new_time = 12000;                // 250 ms
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, 500.0);
        delay.set(Setting::change, static_cast<double>(DelayChange::fade));
        delay.set(Setting::feedback, 0.0);
        delay.move(Setting::left_time, [](std::size_t n) {
            return n < 24000 ? 500.0 : 250.0;
        });
        delay.move(Setting::right_time, [](std::size_t n) {
            return n < 24000 ? 500.0 : 250.0;
        });
        StereoSignal in = silence(rate, impulse_at + new_time + 100);
        in.left[impulse_at] = 1.0;
        const StereoSignal out = delay.run(std::move(in));
        check_only_echoes(out.left, {{impulse_at + new_time, 1.0}});
    }
}

TEST_CASE("Ping-pong alternates the echoes from left to right", "[engine][DLY-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const auto samples = static_cast<std::size_t>(std::lround(rate * 0.02)); // 20 ms
    const auto length = 4 * samples + 100;
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 20.0);
    delay.set(Setting::ping_pong, 1.0);
    delay.set(Setting::feedback, 100.0);
    StereoSignal in = silence(rate, length);
    in.left[0] = 1.0; // right is silent: the mono sum is 0.5
    const StereoSignal out = delay.run(std::move(in));
    check_only_echoes(out.left, {{samples, 0.5}, {3 * samples, 0.5}});
    check_only_echoes(out.right, {{2 * samples, 0.5}, {4 * samples, 0.5}});
}

TEST_CASE("A feedback loop at 100 % keeps the echo exact for 100 rounds",
          "[engine][DLY-4][TEST-6]")
{
    constexpr double rate = 48000.0;
    constexpr double ms = 1000.0 * 1000.0 / rate; // 1000 samples
    constexpr std::size_t samples = 1000;
    constexpr std::size_t rounds = 100;
    for (const double sign : {1.0, -1.0}) {
        CAPTURE(sign);
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, ms);
        delay.set(Setting::feedback, 100.0);
        StereoSignal in = silence(rate, rounds * samples + 10);
        in.left[0] = sign * 0.25;
        const StereoSignal out = delay.run(std::move(in));
        for (std::size_t round = 1; round <= rounds; ++round) {
            INFO("round " << round);
            CHECK(out.left[round * samples] == sign * 0.25);
        }
    }
}

TEST_CASE("Feedback at 110 % stays bounded and self-sustaining",
          "[engine][DLY-4][TEST-6]")
{
    // Ten minutes at 44.1 kHz: 26 460 000 frames.
    constexpr double rate = 44100.0;
    constexpr std::size_t ten_minutes = 26'460'000;
    constexpr std::size_t one_second = 44100;
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 1000.0);
    delay.set(Setting::feedback, 110.0);
    StereoSignal in = silence(rate, ten_minutes);
    const std::vector<double> first = noise(7, one_second, 1.0);
    std::copy(first.begin(), first.end(), in.left.begin());
    std::copy(first.begin(), first.end(), in.right.begin());

    const auto started = std::chrono::steady_clock::now();
    const StereoSignal out = delay.run(std::move(in));
    const std::chrono::duration<double> spent = std::chrono::steady_clock::now() - started;
    INFO("ten minutes of 110 % feedback took " << spent.count() << " s");

    for (std::size_t n = 0; n < out.left.size(); ++n) {
        if (!(std::isfinite(out.left[n]) && std::isfinite(out.right[n]))
            || std::abs(out.left[n]) > 1.5 || std::abs(out.right[n]) > 1.5) {
            INFO("frame " << n << ": left " << out.left[n] << ", right " << out.right[n]);
            FAIL_CHECK("feedback left its bounds");
            break;
        }
    }
    // It is still sounding at the end, not decayed to nothing.
    CHECK(peak(out.left, ten_minutes - one_second, ten_minutes) > 0.2);
    CHECK(peak(out.right, ten_minutes - one_second, ten_minutes) > 0.2);
}

TEST_CASE("The low and high cuts filter each pass round the loop", "[engine][DLY-5][TEST-6]")
{
    constexpr double rate = 48000.0;
    // 80 ms between echoes, with 40 ms noise bursts: whole cycles at 4 kHz
    // (480 samples per 10 cycles? 1920 is 160 cycles) and 250 Hz, and enough
    // silence between them for the filters to settle.
    constexpr std::size_t period = 3840;
    constexpr std::size_t burst_len = 1920;
    constexpr double ms = 80.0;
    constexpr std::size_t length = 5 * period;

    // A whole delay period holds each echo and the filters' settling after it.
    const auto echoes = [](const StereoSignal& out, std::size_t which) {
        return std::vector<double>(
            out.left.begin() + static_cast<std::ptrdiff_t>(which * period),
            out.left.begin() + static_cast<std::ptrdiff_t>((which + 1) * period));
    };

    SECTION("off by default")
    {
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, ms);
        delay.set(Setting::feedback, 100.0);
        StereoSignal in = silence(rate, length);
        const std::vector<double> burst = noise(3, burst_len, 0.05);
        std::copy(burst.begin(), burst.end(), in.left.begin());
        const StereoSignal out = delay.run(std::move(in));
        // With the filters off and no limiter bend, every pass is the same.
        CHECK(echoes(out, 1) == echoes(out, 2));
        CHECK(echoes(out, 2) == echoes(out, 3));
    }

    SECTION("high cut at 1 kHz takes about 24 dB off 4 kHz each pass")
    {
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, ms);
        delay.set(Setting::feedback, 100.0);
        delay.set(Setting::high_cut, 1.0);
        delay.set(Setting::high_cut_frequency, 1000.0);
        StereoSignal in = silence(rate, length);
        const std::vector<double> burst = noise(4, burst_len, 0.05);
        std::copy(burst.begin(), burst.end(), in.left.begin());
        const StereoSignal out = delay.run(std::move(in));
        const double first = tone(echoes(out, 2), 4000.0, rate).amplitude;
        const double second = tone(echoes(out, 3), 4000.0, rate).amplitude;
        const double third = tone(echoes(out, 4), 4000.0, rate).amplitude;
        REQUIRE(first > 1e-6);
        REQUIRE(second > 1e-9);
        INFO("echo 3 over echo 2: " << decibels(second / first) << " dB");
        INFO("echo 4 over echo 3: " << decibels(third / second) << " dB");
        CHECK(decibels(second / first) == Approx(-24.1).margin(3.0));
        CHECK(decibels(third / second) == Approx(-24.1).margin(3.0));
    }

    SECTION("low cut at 1 kHz takes about 24 dB off 250 Hz each pass")
    {
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, ms);
        delay.set(Setting::feedback, 100.0);
        delay.set(Setting::low_cut, 1.0);
        delay.set(Setting::low_cut_frequency, 1000.0);
        StereoSignal in = silence(rate, length);
        const std::vector<double> burst = noise(5, burst_len, 0.05);
        std::copy(burst.begin(), burst.end(), in.left.begin());
        const StereoSignal out = delay.run(std::move(in));
        const double first = tone(echoes(out, 2), 250.0, rate).amplitude;
        const double second = tone(echoes(out, 3), 250.0, rate).amplitude;
        const double third = tone(echoes(out, 4), 250.0, rate).amplitude;
        REQUIRE(first > 1e-6);
        REQUIRE(second > 1e-9);
        INFO("echo 3 over echo 2: " << decibels(second / first) << " dB");
        INFO("echo 4 over echo 3: " << decibels(third / second) << " dB");
        CHECK(decibels(second / first) == Approx(-24.1).margin(3.0));
        CHECK(decibels(third / second) == Approx(-24.1).margin(3.0));
    }
}

TEST_CASE("Freeze keeps the loop bit-identical and ignores new input",
          "[engine][DLY-6][TEST-6]")
{
    constexpr double rate = 48000.0;
    constexpr double ms = 1000.0 * 1000.0 / rate; // 1000 samples
    constexpr std::size_t period = 1000;
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, ms);
    delay.set(Setting::feedback, 50.0);
    delay.set(Setting::mix, 100.0);

    // Fill the line with noise and let the feedback start.
    StereoSignal fill = silence(rate, 2 * period);
    fill.left = noise(11, 2 * period, 0.5);
    fill.right = noise(12, 2 * period, 0.5);
    (void)delay.run(std::move(fill));

    // Freeze: the input closes, and what is in the line repeats.
    delay.set(Setting::freeze, 1.0);
    (void)delay.run(silence(rate, period + 480)); // the 10 ms close, then one period

    constexpr std::size_t sixty_seconds = 60 * 48000;
    StereoSignal later = silence(rate, sixty_seconds);
    // Noise sent while frozen is not heard.
    const std::vector<double> loud = noise(13, 48000, 0.5);
    std::copy(loud.begin(), loud.end(), later.left.begin() + 48000);
    std::copy(loud.begin(), loud.end(), later.right.begin() + 48000);
    const StereoSignal held = delay.run(std::move(later));
    for (std::size_t n = period; n < held.left.size(); ++n) {
        if (held.left[n] != held.left[n - period] || held.right[n] != held.right[n - period]) {
            INFO("frame " << n);
            FAIL_CHECK("the frozen loop changed");
            break;
        }
    }
    // The test's loop also never died.
    CHECK(peak(held.left, held.left.size() - 48000, held.left.size()) > 0.01);

    // Unfreezing decays at the feedback setting.
    delay.set(Setting::freeze, 0.0);
    const StereoSignal thawed = delay.run(silence(rate, 8 * period + 480));
    const double early = rms(thawed.left, 480, 480 + period);
    const double late = rms(thawed.left, 480 + 7 * period, 480 + 8 * period);
    INFO("early " << early << ", late " << late);
    CHECK(late < early * 0.1);
}

TEST_CASE("Mix at 0 % is the input bit for bit", "[engine][FX-3][FX-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 25.0);
    delay.set(Setting::feedback, 80.0);
    delay.set(Setting::mix, 0.0);
    const StereoSignal in{.left = noise(21, 20000, 0.5), .right = noise(22, 20000, 0.5)};
    CHECK(delay.run(in) == in);
}

TEST_CASE("Moving the delay's continuous settings makes no click",
          "[engine][FX-2][DLY-1][DLY-2][DLY-4][DLY-5][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::size_t frames = 9600;
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 20.0);
    delay.set(Setting::feedback, 30.0);
    delay.set(Setting::low_cut, 1.0);
    delay.set(Setting::high_cut, 1.0);
    const StereoSignal steady{.left = std::vector<double>(frames, 0.25),
                              .right = std::vector<double>(frames, 0.25)};
    // Settle the echoes first.
    (void)delay.run({.left = std::vector<double>(frames, 0.25),
                     .right = std::vector<double>(frames, 0.25)});

    delay.move(Setting::left_time, [](std::size_t n) {
        return 20.0 + 20.0 * static_cast<double>(n) / 9600.0;
    });
    delay.move(Setting::right_time, [](std::size_t n) {
        return 20.0 + 20.0 * static_cast<double>(n) / 9600.0;
    });
    delay.move(Setting::offset, [](std::size_t n) {
        return 20.0 * std::sin(3.141592653589793 * static_cast<double>(n) / 9600.0);
    });
    delay.move(Setting::feedback, [](std::size_t n) {
        return 30.0 + 50.0 * static_cast<double>(n) / 9600.0;
    });
    delay.move(Setting::low_cut_frequency, [](std::size_t n) {
        return 100.0 + 1900.0 * static_cast<double>(n) / 9600.0;
    });
    delay.move(Setting::high_cut_frequency, [](std::size_t n) {
        return 8000.0 - 5000.0 * static_cast<double>(n) / 9600.0;
    });
    const StereoSignal out = delay.run(steady);
    for (const std::vector<double>* side : {&out.left, &out.right}) {
        for (const double sample : *side) {
            REQUIRE(std::isfinite(sample));
        }
    }
    CHECK(largest_step(out.left) < 0.05);
    CHECK(largest_step(out.right) < 0.05);
}

TEST_CASE("Changing the delay's switches and lists makes no click",
          "[engine][FX-2][DLY-1][DLY-2][DLY-3][DLY-6][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::size_t frames = 9600;
    const StereoSignal steady{.left = std::vector<double>(frames, 0.25),
                              .right = std::vector<double>(frames, 0.25)};

    struct Change {
        const char* name;
        std::function<void(MeasuredEffect&)> change;
    };
    const std::vector<Change> changes{
        {"Sync", [](MeasuredEffect& delay) { delay.set(Setting::synced, 1.0); }},
        {"Link", [](MeasuredEffect& delay) {
             delay.set(Setting::right_time, 35.0);
             delay.set(Setting::offset, 20.0);
             delay.set(Setting::linked, 0.0);
         }},
        {"Change", [](MeasuredEffect& delay) {
             delay.set(Setting::change, static_cast<double>(DelayChange::fade));
         }},
        {"Ping-pong", [](MeasuredEffect& delay) {
             delay.set(Setting::ping_pong, 1.0);
         }},
        {"Freeze on", [](MeasuredEffect& delay) { delay.set(Setting::freeze, 1.0); }},
        {"Freeze off", [](MeasuredEffect& delay) { delay.set(Setting::freeze, 1.0); }},
    };
    for (const Change& change : changes) {
        INFO(change.name);
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, 20.0);
        if (std::string_view(change.name) == "Freeze off") {
            delay.set(Setting::freeze, 1.0);
        }
        // Warm up with the settings the change starts from, long enough to
        // fill the longest synced time with the steady signal.
        const std::size_t warmup = static_cast<std::size_t>(std::lround(0.5 * rate));
        (void)delay.run({.left = std::vector<double>(warmup, 0.25),
                         .right = std::vector<double>(warmup, 0.25)});
        if (std::string_view(change.name) == "Freeze off") {
            delay.set(Setting::freeze, 0.0);
        } else {
            change.change(delay);
        }
        const StereoSignal out = delay.run(steady);
        CHECK(largest_step(out.left) < 0.01);
        CHECK(largest_step(out.right) < 0.01);
    }
}

TEST_CASE("A switch changed while the delay's time still moves makes no click",
          "[engine][FX-2][DLY-2][DLY-6][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    // A tone, so that a jump to another time is heard as one.
    constexpr double hz = 200.0;
    constexpr double level = 0.25;
    const double moves = 2.0 * std::numbers::pi * hz / rate * level;
    const auto ms = [rate](double milliseconds) {
        return static_cast<std::size_t>(std::lround(milliseconds * rate / 1000.0));
    };
    const double change = GENERATE(static_cast<double>(DelayChange::glide),
                                   static_cast<double>(DelayChange::fade));
    const double other = change == static_cast<double>(DelayChange::glide)
                             ? static_cast<double>(DelayChange::fade)
                             : static_cast<double>(DelayChange::glide);
    const std::vector<std::vector<std::pair<std::size_t, double>>> presses{
        {{Setting::freeze, 1.0}},
        {{Setting::freeze, 1.0}, {Setting::freeze, 0.0}},
        {{Setting::freeze, 1.0}, {Setting::freeze, 0.0}, {Setting::freeze, 1.0}},
        {{Setting::change, other}},
        {{Setting::change, other}, {Setting::change, change}},
    };
    for (std::size_t which = 0; which < presses.size(); ++which) {
        INFO("rate " << rate << ", change " << change << ", presses " << which);
        MeasuredEffect delay(EffectKind::delay, rate);
        set_free(delay, 100.0);
        delay.set(Setting::change, change);
        delay.set(Setting::feedback, 0.0);
        const std::vector<double> in = sine(hz, rate, ms(1000.0), level);
        std::vector<double> out;
        std::size_t at = 0;
        const auto play = [&](std::size_t frames) {
            const auto from = in.begin() + static_cast<std::ptrdiff_t>(at);
            const std::vector<double> part(from, from + static_cast<std::ptrdiff_t>(frames));
            const StereoSignal heard = delay.run({.left = part, .right = part});
            out.insert(out.end(), heard.left.begin(), heard.left.end());
            at += frames;
        };
        play(ms(400.0));
        // Half a cycle away, where a jump would be largest.
        set_free(delay, 102.5);
        play(ms(20.0));
        for (const auto& [setting, value] : presses[which]) {
            delay.set(setting, value);
            play(ms(4.0));
        }
        play(ms(200.0));
        const std::vector<double> after(out.begin() + static_cast<std::ptrdiff_t>(ms(300.0)),
                                        out.end());
        // A fade of 10 ms between two times adds a little to what the tone does.
        CHECK(largest_step(after) < 2.0 * moves);
    }
}

TEST_CASE("What a delay forgot is never heard again", "[engine][FX-5][TEST-6]")
{
    constexpr double rate = 8000.0;
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 5000.0);
    delay.set(Setting::feedback, 0.0);
    const std::vector<double> burst = noise(41, 8000);
    (void)delay.run({.left = burst, .right = burst});
    CHECK(delay.rings());
    delay.skip(64);
    CHECK_FALSE(delay.rings());
    // Longer than the lines hold, so that each read passes where the burst was.
    const StereoSignal out = delay.run(silence(rate, 80000));
    CHECK(peak(out.left, 0, out.left.size()) == 0.0);
    CHECK(peak(out.right, 0, out.right.size()) == 0.0);
}

TEST_CASE("A frozen delay rests once nothing is in it", "[engine][FX-5][DLY-6][TEST-6]")
{
    constexpr double rate = 48000.0;
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 10.0);
    delay.set(Setting::freeze, 1.0);
    (void)delay.run(silence(rate, 4800));
    CHECK_FALSE(delay.rings());

    delay.set(Setting::freeze, 0.0);
    (void)delay.run({.left = noise(42, 4800), .right = noise(43, 4800)});
    delay.set(Setting::freeze, 1.0);
    (void)delay.run(silence(rate, 480000));
    CHECK(delay.rings());
}

TEST_CASE("A decaying delay tail is finite, cheap and goes quiet",
          "[engine][FX-5][TEST-6]")
{
    constexpr double rate = 48000.0;
    constexpr std::size_t frames = 48000 * 10;
    MeasuredEffect delay(EffectKind::delay, rate);
    set_free(delay, 5.0); // 240 frames
    delay.set(Setting::feedback, 90.0);
    StereoSignal in = silence(rate, frames);
    const std::vector<double> burst_left = noise(31, 4800);
    const std::vector<double> burst_right = noise(32, 4800);
    std::copy(burst_left.begin(), burst_left.end(), in.left.begin());
    std::copy(burst_right.begin(), burst_right.end(), in.right.begin());
    const auto started = std::chrono::steady_clock::now();
    const StereoSignal out = delay.run(std::move(in));
    const std::chrono::duration<double> spent = std::chrono::steady_clock::now() - started;
    INFO("ten seconds of a decaying tail took " << spent.count() << " s");
    for (std::size_t n = 0; n < frames; ++n) {
        REQUIRE(std::isfinite(out.left[n]));
        REQUIRE(std::isfinite(out.right[n]));
    }
    // By the end the echoes have decayed far below -120 dBFS.
    CHECK(peak(out.left, frames - 4800, frames) < 1e-6);
    CHECK(peak(out.right, frames - 4800, frames) < 1e-6);
    CHECK(spent.count() < 10.0);
}

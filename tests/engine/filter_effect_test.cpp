// SPDX-License-Identifier: AGPL-3.0-or-later

// What the filter does to the sound (FLT-1..6, FX-2, FX-4), measured by itself
// at every rate (TEST-6). In a track's chain it is in effect_playback_test.cpp.

#include "../../engine/src/filter_effect.hpp"

#include "effect_measurements.hpp"

#include <evenflow/kernels/fft.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;
using Catch::Matchers::WithinAbs;

namespace {

using Setting = FilterSetting;
constexpr double pi = std::numbers::pi;

// One filter with settings that are set at once.
struct Direct {
    double rate;
    FilterEffect effect;
    const EffectType* type;
    std::vector<double> values;
    std::vector<DestinationBlock> blocks;
    // Where the transport is, which plays from the first frame run on.
    TickPosition position{};
    bool started = false;

    explicit Direct(double sample_rate, std::uint64_t seed = 1)
        : rate(sample_rate), effect(sample_rate, seed),
          type(&effect_type(EffectKind::filter)), values(type->initial()),
          blocks(values.size())
    {
        sync();
    }

    void sync()
    {
        for (std::size_t n = 0; n < values.size(); ++n) {
            blocks[n].value = type->settings[n].base_of(values[n]);
        }
    }

    void set(std::size_t setting, double value)
    {
        values[setting] = value;
        blocks[setting].value = type->settings[setting].base_of(value);
    }

    // Runs `frames` one at a time, so that the caller sees every frame's state.
    template <typename Observe>
    void run_each(std::vector<double> left, std::vector<double> right, Observe&& observe)
    {
        const auto rate_i = static_cast<std::uint32_t>(std::lround(rate));
        const TickRate tick_rate(rate_i, Tempo{});
        for (std::size_t n = 0; n < left.size(); ++n) {
            const ModulationTime time{
                .seconds_per_frame = 1.0 / rate,
                .ticks_per_frame = tick_rate.ticks_per_sample(),
                .tick = position.tick,
                .into_tick = static_cast<double>(position.fraction)
                             / static_cast<double>(tick_rate.fraction_denominator()),
                .playing = true,
                .starts = !started};
            effect.process(blocks, time, left.data() + n, right.data() + n, 1);
            observe(n, effect);
            position = tick_rate.advance(position, 1);
            started = true;
        }
    }
};

// The gain of the filter at `hz`, in decibels, after settling.
double measured_gain(MeasuredEffect& filter, double rate, double hz, double settle = 0.5,
                     double window = 0.5)
{
    const auto settle_frames = static_cast<std::size_t>(std::llround(rate * settle));
    const auto window_frames = static_cast<std::size_t>(std::llround(rate * window));
    const auto total = settle_frames + window_frames;
    StereoSignal in{.left = sine(hz, rate, total), .right = sine(hz, rate, total)};
    const StereoSignal out = filter.run(std::move(in));
    std::vector<double> tail(out.left.begin() + static_cast<std::ptrdiff_t>(settle_frames),
                             out.left.end());
    return decibels(tone(tail, hz, rate).amplitude);
}

struct Setup {
    double rate;
    std::size_t type;
    std::size_t slope;
    double frequency;
    double resonance = 0.0;
    double drive = 0.0;
    double mix = 100.0;
};

MeasuredEffect make_filter(const Setup& setup)
{
    MeasuredEffect filter(EffectKind::filter, setup.rate);
    filter.set(Setting::type, static_cast<double>(setup.type));
    filter.set(Setting::slope, static_cast<double>(setup.slope));
    filter.set(Setting::frequency, setup.frequency);
    filter.set(Setting::resonance, setup.resonance);
    filter.set(Setting::drive, setup.drive);
    filter.set(Setting::mix, setup.mix);
    return filter;
}

double gain_of(const Setup& setup, double hz, double settle = 0.5, double window = 0.5)
{
    MeasuredEffect filter = make_filter(setup);
    return measured_gain(filter, setup.rate, hz, settle, window);
}

// The largest sample of `signal` from `begin` to before `end`.
double largest(const std::vector<double>& signal, std::ptrdiff_t begin, std::ptrdiff_t end)
{
    double found = 0.0;
    for (auto at = signal.begin() + begin; at != signal.begin() + end; ++at) {
        found = std::max(found, std::abs(*at));
    }
    return found;
}

double lfo_cycle_index(std::string_view word)
{
    for (std::size_t n = 0; n < lfo_cycle_words.size(); ++n) {
        if (lfo_cycle_words[n].word == word) {
            return static_cast<double>(n);
        }
    }
    return -1.0;
}

// A Blackman-Harris windowed FFT: the largest component that is not a multiple
// of the fundamental, relative to the fundamental, in decibels.
double largest_alias_db(const std::vector<double>& signal, double rate, double hz)
{
    constexpr std::size_t size = 65536;
    REQUIRE(signal.size() >= size);
    const auto offset = signal.size() - size;
    std::vector<double> frames(size);
    const double a0 = 0.35875, a1 = 0.48829, a2 = 0.14128, a3 = 0.01168;
    for (std::size_t n = 0; n < size; ++n) {
        const double turn = 2.0 * pi * static_cast<double>(n) / static_cast<double>(size - 1);
        const double window =
            a0 - a1 * std::cos(turn) + a2 * std::cos(2.0 * turn) - a3 * std::cos(3.0 * turn);
        frames[n] = window * signal[offset + n];
    }
    evenflow::kernels::RealFft<double> fft(size);
    std::vector<double> real(fft.bins());
    std::vector<double> imag(fft.bins());
    fft.forward(frames.data(), real.data(), imag.data());
    std::vector<double> magnitude(fft.bins());
    for (std::size_t bin = 0; bin < magnitude.size(); ++bin) {
        magnitude[bin] = std::hypot(real[bin], imag[bin]);
    }
    const auto bin_of = [&](double frequency) {
        return static_cast<std::size_t>(
            std::llround(frequency / (rate * 0.5) * static_cast<double>(size / 2)));
    };
    const std::size_t fundamental = bin_of(hz);
    const double reference = *std::max_element(magnitude.begin() + static_cast<std::ptrdiff_t>(fundamental - 4),
                                               magnitude.begin() + static_cast<std::ptrdiff_t>(fundamental + 5));
    double worst = 0.0;
    for (std::size_t bin = 0; bin < magnitude.size(); ++bin) {
        const double frequency = static_cast<double>(bin) * rate / static_cast<double>(size);
        bool harmonic = frequency < 0.5 * hz || frequency > rate * 0.5 - 0.5 * hz;
        if (!harmonic) {
            const double multiple = std::round(frequency / hz) * hz;
            harmonic = std::abs(frequency - multiple) < 6.0; // the window's main lobe
        }
        if (!harmonic) {
            worst = std::max(worst, magnitude[bin]);
        }
    }
    return decibels(worst / reference);
}

} // namespace

TEST_CASE("The filter's cutoff, slopes and types match the spec",
          "[engine][FLT-1][FLT-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    // -3 dB at fc with resonance 0, for both slopes and types.
    for (const double fc : {100.0, 1000.0, 5000.0}) {
        for (const std::size_t slope : {FilterSlope::twelve, FilterSlope::twenty_four}) {
            for (const std::size_t type : {FilterType::low_pass, FilterType::high_pass}) {
                INFO("fc " << fc << " slope " << slope << " type " << type);
                const double gain = gain_of({rate, type, slope, fc}, fc, 0.4, 0.3);
                CHECK_THAT(gain, WithinAbs(-3.01, 0.2));
            }
        }
    }

    // The slope, between two and four octaves out.
    for (const std::size_t slope : {FilterSlope::twelve, FilterSlope::twenty_four}) {
        const double nominal = slope == FilterSlope::twelve ? 12.0 : 24.0;
        const double tolerance = slope == FilterSlope::twelve ? 1.0 : 2.0;
        const Setup low{rate, FilterType::low_pass, slope, 500.0};
        const double lp_near = gain_of(low, 2000.0, 0.4, 0.5);
        const double lp_far = gain_of(low, 8000.0, 0.4, 0.5);
        const double lp_slope = (lp_near - lp_far) / 2.0;
        INFO("LP near " << lp_near << " far " << lp_far << " slope " << lp_slope << " nominal "
                        << nominal);
        CHECK(lp_slope >= nominal - tolerance);

        const Setup high{rate, FilterType::high_pass, slope, 2000.0};
        const double hp_near = gain_of(high, 500.0, 0.4, 0.5);
        const double hp_far = gain_of(high, 125.0, 0.4, 1.0);
        const double hp_slope = (hp_near - hp_far) / 2.0;
        INFO("HP near " << hp_near << " far " << hp_far << " slope " << hp_slope << " nominal "
                        << nominal);
        CHECK_THAT(hp_slope, WithinAbs(nominal, tolerance));
    }

    // Band pass peaks at fc at 0 dB; the notch is deeper than -40 dB there.
    for (const std::size_t slope : {FilterSlope::twelve, FilterSlope::twenty_four}) {
        const Setup band{rate, FilterType::band_pass, slope, 1000.0};
        const double peak = gain_of(band, 1000.0, 0.4, 0.5);
        INFO("BP peak " << peak);
        CHECK_THAT(peak, WithinAbs(0.0, 0.2));
        const Setup notch{rate, FilterType::notch, slope, 1000.0};
        const double dip = gain_of(notch, 1000.0, 0.4, 0.5);
        INFO("notch " << dip);
        CHECK(dip < -40.0);
    }

    // The default low pass, at 20 kHz, is open.
    const Setup open{rate, FilterType::low_pass, FilterSlope::twenty_four, 20000.0};
    const double at_1k = gain_of(open, 1000.0, 0.3, 0.2);
    const double at_10k = gain_of(open, 10000.0, 0.3, 0.2);
    CHECK_THAT(at_10k - at_1k, WithinAbs(0.0, 0.5));
    CHECK_THAT(at_1k, WithinAbs(0.0, 0.2));
}

TEST_CASE("The filter's resonance peaks and rings away", "[engine][FLT-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    for (const std::size_t slope : {FilterSlope::twelve, FilterSlope::twenty_four}) {
        // Below where it sounds by itself.
        const Setup resonant{rate, FilterType::low_pass, slope, 1000.0, 90.0};
        MeasuredEffect quiet = make_filter(resonant);
        const auto window = static_cast<std::size_t>(std::llround(rate * 0.5));
        const StereoSignal rung = quiet.run({.left = sine(1000.0, rate, 2 * window, 0.001),
                                             .right = sine(1000.0, rate, 2 * window, 0.001)});
        const std::vector<double> settled(
            rung.left.begin() + static_cast<std::ptrdiff_t>(window), rung.left.end());
        const double peak = decibels(tone(settled, 1000.0, rate).amplitude / 0.001);
        INFO("slope " << slope << " peak " << peak);
        CHECK(peak > 25.0);

        // An impulse's ring-down dies away: below -120 dB within 5 s.
        MeasuredEffect filter = make_filter(resonant);
        const auto frames = static_cast<std::size_t>(std::llround(rate * 5.0));
        StereoSignal impulse{.left = std::vector<double>(frames, 0.0),
                             .right = std::vector<double>(frames, 0.0)};
        impulse.left[0] = 1.0;
        impulse.right[0] = 1.0;
        const StereoSignal out = filter.run(std::move(impulse));
        const auto last_second = static_cast<std::ptrdiff_t>(frames)
                                 - static_cast<std::ptrdiff_t>(rate);
        CHECK(largest(out.left, 0, static_cast<std::ptrdiff_t>(rate * 0.05)) > 0.01);
        CHECK(largest(out.left, last_second, static_cast<std::ptrdiff_t>(frames)) < 1.0e-6);
    }
}

TEST_CASE("At full resonance a low or high pass sounds by itself while something plays",
          "[engine][FLT-2][FX-5][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::size_t type = GENERATE(FilterType::low_pass, FilterType::high_pass);
    const std::size_t slope = GENERATE(FilterSlope::twelve, FilterSlope::twenty_four);
    using Case = std::pair<double, double>;
    const auto [drive, hz] = GENERATE(Case{0.0, 100.0}, Case{0.0, 5000.0}, Case{24.0, 1000.0});
    CAPTURE(rate, type, slope, drive, hz);
    MeasuredEffect filter = make_filter({rate, type, slope, hz, 100.0, drive});
    // Three seconds of noise far quieter than what it brings out, then silence.
    const auto second = static_cast<std::size_t>(std::llround(rate));
    std::vector<double> in = noise(21, 3 * second, 0.003);
    in.resize(7 * second, 0.0);
    const StereoSignal out = filter.run({.left = in, .right = in});
    const auto at = [second](double seconds) {
        return static_cast<std::ptrdiff_t>(seconds * static_cast<double>(second));
    };
    const double loudest = largest(out.left, at(2.0), at(3.0));
    INFO("loudest " << loudest);
    CHECK(loudest > 0.4);
    CHECK(loudest < 1.0);
    // It is a tone at the cutoff: over twenty of its periods, what is there is there.
    const std::vector<double> steady(out.left.begin() + at(2.0),
                                     out.left.begin() + at(2.0 + 20.0 / hz));
    CHECK(tone(steady, hz, rate).amplitude > 0.4);
    // Without anything playing it dies away, and does not go on for ever.
    CHECK(largest(out.left, at(6.0), at(7.0)) < 1.0e-6);
}

TEST_CASE("The filter's resonance holds a loud sound to about full scale",
          "[engine][FLT-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const std::size_t slope = GENERATE(FilterSlope::twelve, FilterSlope::twenty_four);
    const double resonance = GENERATE(75.0, 90.0, 100.0);
    CAPTURE(rate, slope, resonance);
    MeasuredEffect filter =
        make_filter({rate, FilterType::low_pass, slope, 1000.0, resonance});
    const auto frames = static_cast<std::size_t>(std::llround(rate));
    const StereoSignal out = filter.run(
        {.left = sine(1000.0, rate, frames), .right = sine(1000.0, rate, frames)});
    const double loudest = largest(out.left, 0, static_cast<std::ptrdiff_t>(frames));
    INFO("loudest " << loudest);
    CHECK(loudest > 1.0);
    CHECK(loudest < 4.0);
}

TEST_CASE("The filter stays stable with its frequency and resonance at audio rate",
          "[engine][FLT-2][FLT-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    const auto frames = static_cast<std::size_t>(std::llround(rate * 5.0));
    const StereoSignal full{
        .left = noise(11, frames, 1.0), .right = noise(12, frames, 1.0)};

    // Frequency moved over the whole travel at 1 kHz, then at 5 kHz.
    for (const double move_hz : {1000.0, 5000.0}) {
        MeasuredEffect filter(EffectKind::filter, rate);
        filter.move(Setting::frequency, [=](std::size_t n) {
            const double phase = 2.0 * pi * move_hz * static_cast<double>(n) / rate;
            return 20.0 * std::pow(1000.0, 0.5 * (1.0 + std::sin(phase)));
        });
        const StereoSignal out = filter.run(full);
        bool finite = true;
        double bound = 0.0;
        for (std::size_t n = 0; n < frames; ++n) {
            finite = finite && std::isfinite(out.left[n]) && std::isfinite(out.right[n]);
            bound = std::max({bound, std::abs(out.left[n]), std::abs(out.right[n])});
        }
        INFO("move_hz " << move_hz);
        CHECK(finite);
        CHECK(bound < 50.0);
    }

    // Resonance moved 0 to 100 % at audio rate.
    {
        MeasuredEffect filter(EffectKind::filter, rate);
        filter.move(Setting::resonance, [=](std::size_t n) {
            const double phase = 2.0 * pi * 1000.0 * static_cast<double>(n) / rate;
            return 50.0 * (1.0 + std::sin(phase));
        });
        const StereoSignal out = filter.run(full);
        bool finite = true;
        double bound = 0.0;
        for (std::size_t n = 0; n < frames; ++n) {
            finite = finite && std::isfinite(out.left[n]) && std::isfinite(out.right[n]);
            bound = std::max({bound, std::abs(out.left[n]), std::abs(out.right[n])});
        }
        CHECK(finite);
        CHECK(bound < 50.0);
    }

    // Both, with every type and slope, with and without drive.
    for (const std::size_t type : {FilterType::low_pass, FilterType::high_pass,
                                  FilterType::band_pass, FilterType::notch}) {
        for (const std::size_t slope : {FilterSlope::twelve, FilterSlope::twenty_four}) {
            for (const double drive : {0.0, 12.0}) {
                MeasuredEffect filter(EffectKind::filter, rate);
                filter.set(Setting::type, static_cast<double>(type));
                filter.set(Setting::slope, static_cast<double>(slope));
                filter.set(Setting::drive, drive);
                filter.move(Setting::frequency, [=](std::size_t n) {
                    const double phase = 2.0 * pi * 1000.0 * static_cast<double>(n) / rate;
                    return 20.0 * std::pow(1000.0, 0.5 * (1.0 + std::sin(phase)));
                });
                filter.move(Setting::resonance, [=](std::size_t n) {
                    const double phase = 2.0 * pi * 5000.0 * static_cast<double>(n) / rate;
                    return 50.0 * (1.0 + std::sin(phase));
                });
                const StereoSignal out = filter.run(full);
                double bound = 0.0;
                bool finite = true;
                for (std::size_t n = 0; n < frames; ++n) {
                    finite = finite && std::isfinite(out.left[n]) && std::isfinite(out.right[n]);
                    bound = std::max({bound, std::abs(out.left[n]), std::abs(out.right[n])});
                }
                INFO("type " << type << " slope " << slope << " drive " << drive);
                CHECK(finite);
                CHECK(bound < 50.0);
            }
        }
    }
}

TEST_CASE("The filter's drive keeps aliases below -80 dB", "[engine][FLT-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double hz = rate == 44100.0 ? 1000.0 : 997.0;
    INFO("rate " << rate << " hz " << hz);
    const Setup setup{rate, FilterType::low_pass, FilterSlope::twenty_four, 20000.0, 0.0,
                      12.0};
    MeasuredEffect filter = make_filter(setup);
    const auto settle = static_cast<std::size_t>(std::llround(rate * 0.5));
    const auto total = settle + 131072;
    StereoSignal in{.left = sine(hz, rate, total), .right = sine(hz, rate, total)};
    const StereoSignal out = filter.run(std::move(in));
    CHECK(largest_alias_db(out.left, rate, hz) < -80.0);
}

TEST_CASE("Drive pushes into saturation and takes the gain off after",
          "[engine][FLT-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const Setup setup{rate, FilterType::low_pass, FilterSlope::twenty_four, 20000.0, 0.0, 12.0};
    MeasuredEffect filter = make_filter(setup);
    const double input_db = -40.0;
    const double amplitude = db_to_gain(input_db);
    const auto frames = static_cast<std::size_t>(std::llround(rate * 0.7));
    const auto settle = static_cast<std::size_t>(std::llround(rate * 0.4));
    StereoSignal in{.left = sine(1000.0, rate, frames, amplitude),
                    .right = sine(1000.0, rate, frames, amplitude)};
    const StereoSignal out = filter.run(std::move(in));
    std::vector<double> tail(out.left.begin() + static_cast<std::ptrdiff_t>(settle),
                             out.left.end());
    const double output = decibels(tone(tail, 1000.0, rate).amplitude / amplitude);
    INFO("rate " << rate << " output " << output);
    CHECK_THAT(output, WithinAbs(0.0, 0.1));
}

TEST_CASE("The filter's envelope moves the cutoff and has its times",
          "[engine][FLT-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    const double base = 1000.0;
    const double attack_ms = 20.0;
    const double release_ms = 80.0;
    Direct direct(rate);
    direct.set(Setting::frequency, base);
    direct.set(Setting::envelope, 4.0);
    direct.set(Setting::attack, attack_ms);
    direct.set(Setting::release, release_ms);
    const auto hold = static_cast<std::size_t>(std::llround(rate * 0.5));
    const auto rest = static_cast<std::size_t>(std::llround(rate * 0.5));
    const std::size_t total = hold + rest;
    std::vector<double> left(total, 0.0);
    std::vector<double> right(total, 0.0);
    for (std::size_t n = 0; n < hold; ++n) {
        left[n] = 1.0;
        right[n] = 1.0;
    }
    std::vector<double> octaves(total);
    direct.run_each(left, right, [&](std::size_t n, FilterEffect& effect) {
        octaves[n] = std::log2(effect.cutoff_hz(0) / base);
    });
    const double top = octaves[hold - 1];
    INFO("top " << top);
    CHECK_THAT(top, WithinAbs(4.0, 0.05));
    // The time to reach 90 % of the rise, and to fall back to 10 % of it.
    const auto rise_frames = static_cast<std::size_t>(
        std::find_if(octaves.begin(), octaves.end(), [&](double value) {
            return value >= 0.9 * top;
        }) - octaves.begin());
    const auto fall_begin = hold;
    const auto fall_frames = static_cast<std::size_t>(
        std::find_if(octaves.begin() + static_cast<std::ptrdiff_t>(fall_begin), octaves.end(),
                     [&](double value) { return value <= 0.1 * top; })
        - octaves.begin()) - fall_begin;
    const double attack_actual = static_cast<double>(rise_frames) / rate * 1000.0;
    const double release_actual = static_cast<double>(fall_frames) / rate * 1000.0;
    INFO("attack " << attack_actual << " ms, release " << release_actual << " ms");
    CHECK(attack_actual == Approx(attack_ms).margin(attack_ms * 0.1));
    CHECK(release_actual == Approx(release_ms).margin(release_ms * 0.1));
}

TEST_CASE("The filter's LFO swings the cutoff freely, in stereo, and synced",
          "[engine][FLT-5][FX-10][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    SECTION("free 1 Hz, 2 octaves, sine")
    {
        Direct direct(rate);
        direct.set(Setting::frequency, 1000.0);
        direct.set(Setting::lfo, 2.0);
        direct.set(Setting::lfo_waveform, static_cast<double>(0));
        direct.set(Setting::lfo_synced, 0.0);
        direct.set(Setting::lfo_rate, 1.0);
        const auto total = static_cast<std::size_t>(std::llround(rate * 2.0));
        std::vector<double> left(total, 0.0);
        std::vector<double> right(total, 0.0);
        std::vector<double> octaves(total);
        direct.run_each(left, right, [&](std::size_t n, FilterEffect& effect) {
            octaves[n] = std::log2(effect.cutoff_hz(0) / 1000.0);
        });
        const auto at = static_cast<std::size_t>(std::llround(rate * 0.25));
        CHECK_THAT(octaves[at], WithinAbs(2.0, 0.02));
        const auto trough = static_cast<std::size_t>(std::llround(rate * 0.75));
        CHECK_THAT(octaves[trough], WithinAbs(-2.0, 0.02));
        CHECK_THAT(octaves[total - 1], WithinAbs(0.0, 0.02));
    }
    SECTION("stereo phase 180 degrees")
    {
        Direct direct(rate);
        direct.set(Setting::frequency, 1000.0);
        direct.set(Setting::lfo, 2.0);
        direct.set(Setting::lfo_synced, 0.0);
        direct.set(Setting::lfo_rate, 1.0);
        direct.set(Setting::lfo_phase, 180.0);
        const auto total = static_cast<std::size_t>(std::llround(rate * 0.3));
        std::vector<double> left(total, 0.0);
        std::vector<double> right(total, 0.0);
        double left_oct = 0.0;
        double right_oct = 0.0;
        const auto at = static_cast<std::size_t>(std::llround(rate * 0.25));
        direct.run_each(left, right, [&](std::size_t n, FilterEffect& effect) {
            if (n == at) {
                left_oct = std::log2(effect.cutoff_hz(0) / 1000.0);
                right_oct = std::log2(effect.cutoff_hz(1) / 1000.0);
            }
        });
        CHECK_THAT(left_oct, WithinAbs(2.0, 0.02));
        CHECK_THAT(right_oct, WithinAbs(-2.0, 0.02));
    }
    SECTION("synced 1/4 at 120 BPM")
    {
        Direct direct(rate);
        direct.set(Setting::frequency, 1000.0);
        direct.set(Setting::lfo, 2.0);
        direct.set(Setting::lfo_waveform, static_cast<double>(0));
        direct.set(Setting::lfo_synced, 1.0);
        direct.set(Setting::lfo_cycle, lfo_cycle_index("1/4"));
        CHECK(lfo_cycle_index("1/4") >= 0.0);
        const auto total = static_cast<std::size_t>(std::llround(rate * 0.6));
        std::vector<double> left(total, 0.0);
        std::vector<double> right(total, 0.0);
        std::vector<double> octaves(total);
        direct.run_each(left, right, [&](std::size_t n, FilterEffect& effect) {
            octaves[n] = std::log2(effect.cutoff_hz(0) / 1000.0);
        });
        const auto at = [&](double seconds) {
            return static_cast<std::size_t>(std::llround(rate * seconds));
        };
        CHECK_THAT(octaves[0], WithinAbs(0.0, 0.05));
        CHECK_THAT(octaves[at(0.125)], WithinAbs(2.0, 0.02));
        CHECK_THAT(octaves[at(0.25)], WithinAbs(0.0, 0.02));
        CHECK_THAT(octaves[at(0.375)], WithinAbs(-2.0, 0.02));
        CHECK_THAT(octaves[at(0.5)], WithinAbs(0.0, 0.05));
    }
    SECTION("synced, where the transport jumps, it goes over without a step")
    {
        Direct direct(rate);
        direct.set(Setting::frequency, 1000.0);
        direct.set(Setting::lfo, 2.0);
        direct.set(Setting::lfo_synced, 1.0);
        direct.set(Setting::lfo_cycle, lfo_cycle_index("1/4"));
        const auto run = [&](double seconds) {
            const std::vector<double> silence(
                static_cast<std::size_t>(std::llround(rate * seconds)), 0.0);
            std::vector<double> octaves(silence.size());
            direct.run_each(silence, silence, [&](std::size_t n, FilterEffect& effect) {
                octaves[n] = std::log2(effect.cutoff_hz(0) / 1000.0);
            });
            return octaves;
        };
        // From the top of a cycle to the bottom of one, as a Loop may jump.
        const double before = run(0.125).back();
        CHECK_THAT(before, WithinAbs(2.0, 0.02));
        direct.position = {.tick = ticks_per_quarter_note * 19 / 4};
        const std::vector<double> after = run(0.25);
        CHECK_THAT(after.front(), WithinAbs(before, 0.05));
        CHECK(largest_step(after) < 4.5 / (0.01 * rate));
        CHECK_THAT(after[static_cast<std::size_t>(std::llround(rate * 0.0101))],
                   WithinAbs(-2.0, 0.05));
        CHECK_THAT(after.back(), WithinAbs(2.0, 0.02));
    }
}

TEST_CASE("Envelope and LFO add after outside modulation", "[engine][FLT-6][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    const double base = 1000.0;
    MeasuredEffect filter(EffectKind::filter, rate);
    filter.set(Setting::frequency, base);
    filter.set(Setting::envelope, 1.0);
    filter.set(Setting::attack, 0.0);
    filter.set(Setting::release, 0.0);
    filter.move(Setting::frequency,
                [base](std::size_t) { return base * 0.5; }); // -1 octave from outside
    const auto frames = static_cast<std::size_t>(std::llround(rate * 0.05));
    StereoSignal in{.left = std::vector<double>(frames, 1.0),
                    .right = std::vector<double>(frames, 1.0)};
    (void)filter.run(std::move(in));
    const auto* const effect = dynamic_cast<FilterEffect*>(&filter.effect());
    REQUIRE(effect != nullptr);
    INFO("cutoff " << effect->cutoff_hz(0));
    CHECK_THAT(effect->cutoff_hz(0), WithinAbs(base, base * 0.01));
}

TEST_CASE("The filter's Mix blends the input and the effect in time",
          "[engine][FLT-2][FX-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    SECTION("0 % is the input bit for bit")
    {
        MeasuredEffect filter(EffectKind::filter, rate);
        filter.set(Setting::frequency, 200.0);
        filter.set(Setting::drive, 12.0);
        filter.set(Setting::mix, 0.0);
        const StereoSignal in{.left = noise(31, 20000, 1.0), .right = noise(32, 20000, 1.0)};
        CHECK(filter.run(in) == in);
    }
    SECTION("50 % with a low pass at 100 Hz is half the level at 5 kHz")
    {
        const Setup setup{rate, FilterType::low_pass, FilterSlope::twenty_four, 100.0, 0.0, 0.0,
                          50.0};
        const double gain = gain_of(setup, 5000.0, 0.4, 0.3);
        INFO("gain " << gain);
        CHECK_THAT(gain, WithinAbs(-6.02, 0.1));
    }
}

TEST_CASE("A filter rings out on silence and then rests", "[engine][FLT-2][FX-5][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    Direct direct(rate);
    direct.set(Setting::frequency, 1000.0);
    direct.set(Setting::resonance, 100.0);
    const auto rate_i = static_cast<std::uint32_t>(std::lround(rate));
    const TickRate tick_rate(rate_i, Tempo{});
    ModulationTime time{.seconds_per_frame = 1.0 / rate,
                        .ticks_per_frame = tick_rate.ticks_per_sample(),
                        .playing = true};
    const auto process = [&](std::size_t frames, bool impulse) {
        std::vector<double> left(frames, 0.0);
        std::vector<double> right(frames, 0.0);
        if (impulse) {
            left[0] = 1.0;
            right[0] = 1.0;
        }
        direct.effect.process(direct.blocks, time, left.data(), right.data(), frames);
        return left;
    };
    const std::vector<double> first = process(64, true);
    double peak = 0.0;
    for (const double sample : first) {
        peak = std::max(peak, std::abs(sample));
    }
    CHECK(peak > 0.01);
    CHECK(direct.effect.rings());
    std::size_t elapsed = 64;
    const auto limit = static_cast<std::size_t>(std::llround(rate * 5.0));
    while (direct.effect.rings() && elapsed < limit) {
        (void)process(480, false);
        elapsed += 480;
    }
    INFO("frames " << elapsed);
    CHECK(elapsed < limit);
    direct.effect.skip(direct.blocks, time, 480);
    CHECK_FALSE(direct.effect.rings());
    // Silence skipped puts nothing back out.
    const std::vector<double> after = process(64, false);
    CHECK(std::ranges::all_of(after, [](double sample) { return sample == 0.0; }));
}

TEST_CASE("A free random filter LFO is seeded per filter", "[engine][FLT-5][LFO-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    const auto trace = [&](std::uint64_t seed) {
        Direct direct(rate, seed);
        direct.set(Setting::frequency, 1000.0);
        direct.set(Setting::lfo, 2.0);
        direct.set(Setting::lfo_waveform, 5.0);
        direct.set(Setting::lfo_synced, 0.0);
        direct.set(Setting::lfo_rate, 2.0);
        const auto frames = static_cast<std::size_t>(std::llround(rate * 0.1));
        std::vector<double> left(frames, 0.0);
        std::vector<double> right(frames, 0.0);
        std::vector<double> cutoffs(frames);
        direct.run_each(left, right, [&](std::size_t n, FilterEffect& effect) {
            cutoffs[n] = effect.cutoff_hz(0);
        });
        return cutoffs;
    };
    const std::vector<double> one = trace(1);
    const std::vector<double> same = trace(1);
    const std::vector<double> other = trace(2);
    CHECK(one == same);
    CHECK(one != other);
}

TEST_CASE("Changes of list and switch settings, and drive crossing 0, make no click",
          "[engine][FLT-1][FLT-3][FLT-5][FX-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    INFO("rate " << rate);
    const auto settle = static_cast<std::size_t>(std::llround(rate * 0.25));
    const auto changed = static_cast<std::size_t>(std::llround(rate * 0.25));
    const auto steady_signal = [&](double hz, double amplitude) {
        const auto frames = settle + changed;
        return StereoSignal{.left = sine(hz, rate, frames, amplitude),
                            .right = sine(hz, rate, frames, amplitude)};
    };

    SECTION("type changes")
    {
        MeasuredEffect filter(EffectKind::filter, rate);
        filter.set(Setting::frequency, 1000.0);
        filter.set(Setting::slope, 0.0);
        StereoSignal signal = steady_signal(200.0, 0.5);
        const StereoSignal first = filter.run({.left = std::vector<double>(
                                                   signal.left.begin(),
                                                   signal.left.begin()
                                                       + static_cast<std::ptrdiff_t>(settle)),
                                               .right = std::vector<double>(
                                                   signal.right.begin(),
                                                   signal.right.begin()
                                                       + static_cast<std::ptrdiff_t>(settle))});
        (void)first;
        filter.set(Setting::type, static_cast<double>(FilterType::high_pass));
        const StereoSignal out = filter.run(signal);
        CHECK(largest_step(out.left) < 0.05);
        CHECK(largest_step(out.right) < 0.05);
    }
    SECTION("slope changes and drive crossing 0")
    {
        MeasuredEffect filter(EffectKind::filter, rate);
        filter.set(Setting::frequency, 200.0);
        filter.set(Setting::slope, 0.0);
        const StereoSignal initial = steady_signal(400.0, 0.5);
        (void)filter.run(initial);
        filter.set(Setting::slope, 1.0);
        filter.set(Setting::drive, 12.0);
        const StereoSignal out = filter.run(initial);
        CHECK(largest_step(out.left) < 0.05);
        CHECK(largest_step(out.right) < 0.05);
    }
    SECTION("drive crossing 0 back down")
    {
        MeasuredEffect filter(EffectKind::filter, rate);
        filter.set(Setting::frequency, 1000.0);
        filter.set(Setting::drive, 12.0);
        const StereoSignal initial = steady_signal(200.0, 0.5);
        (void)filter.run(initial);
        filter.set(Setting::drive, 0.0);
        const StereoSignal out = filter.run(initial);
        CHECK(largest_step(out.left) < 0.05);
        CHECK(largest_step(out.right) < 0.05);
    }
    SECTION("LFO waveform and sync changes")
    {
        MeasuredEffect filter(EffectKind::filter, rate);
        filter.set(Setting::frequency, 500.0);
        filter.set(Setting::lfo, 1.0);
        filter.set(Setting::lfo_synced, 0.0);
        filter.set(Setting::lfo_rate, 1.0);
        const StereoSignal initial = steady_signal(200.0, 0.5);
        (void)filter.run(initial);
        filter.set(Setting::lfo_waveform, static_cast<double>(4)); // square
        filter.set(Setting::lfo_synced, 1.0);
        const StereoSignal out = filter.run(initial);
        CHECK(largest_step(out.left) < 0.05);
        CHECK(largest_step(out.right) < 0.05);
    }
}

TEST_CASE("The filter's LFO and envelope depths are fine near nothing",
          "[engine][FLT-4][FLT-5][FX-2]")
{
    const EffectType& type = effect_type(EffectKind::filter);
    // An octave is half way from nothing to the most, 8 octaves.
    const DestinationRange lfo = type.settings[Setting::lfo].range();
    CHECK(lfo.value_at(0.0) == 0.0);
    CHECK(lfo.value_at(0.5) == Approx(1.0));
    CHECK(lfo.value_at(1.0) == Approx(8.0));
    const DestinationRange envelope = type.settings[Setting::envelope].range();
    CHECK(envelope.value_at(0.0) == Approx(-8.0));
    CHECK(envelope.value_at(0.25) == Approx(-1.0));
    CHECK(envelope.value_at(0.5) == 0.0);
    CHECK(envelope.value_at(0.75) == Approx(1.0));
    CHECK(envelope.value_at(1.0) == Approx(8.0));
    for (const double octaves : {-8.0, -2.5, -0.1, 0.0, 0.1, 1.0, 8.0}) {
        CAPTURE(octaves);
        CHECK(envelope.value_at(envelope.travel_of(octaves))
              == Approx(octaves).margin(1e-12));
        CHECK(envelope.setting_at(envelope.travel_of_setting(octaves))
              == Approx(octaves).margin(1e-12));
    }
}

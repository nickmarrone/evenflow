// SPDX-License-Identifier: AGPL-3.0-or-later

// What the compressor does to the sound (CMP-1..5, CMP-7, FX-3, FX-4, FX-7),
// measured by itself at every rate (TEST-6), and its latency in a track's chain.

#include "effect_measurements.hpp"
#include "wav_writer.hpp"

#include "../../engine/src/chain.hpp"

#include <evenflow/engine/compressor_curve.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

using S = CompressorSetting;
constexpr double infinity = std::numeric_limits<double>::infinity();

StereoSignal constant(double amplitude, std::size_t frames)
{
    return {.left = std::vector<double>(frames, amplitude),
            .right = std::vector<double>(frames, amplitude)};
}

StereoSignal delayed(const StereoSignal& in, std::size_t frames)
{
    StereoSignal late{.left = std::vector<double>(in.left.size(), 0.0),
                      .right = std::vector<double>(in.right.size(), 0.0)};
    if (frames < in.left.size()) {
        std::copy(in.left.begin(),
                  in.left.begin() + static_cast<std::ptrdiff_t>(in.left.size() - frames),
                  late.left.begin() + static_cast<std::ptrdiff_t>(frames));
        std::copy(in.right.begin(),
                  in.right.begin() + static_cast<std::ptrdiff_t>(in.right.size() - frames),
                  late.right.begin() + static_cast<std::ptrdiff_t>(frames));
    }
    return late;
}

void neutral_settings(MeasuredEffect& effect)
{
    effect.set(S::threshold, -20.0);
    effect.set(S::ratio, 1.0);
    effect.set(S::limit, 0.0);
    effect.set(S::knee, 0.0);
    effect.set(S::attack, 0.05);
    effect.set(S::release, 5.0);
    effect.set(S::release_auto, 0.0);
    effect.set(S::detect, static_cast<double>(DetectChoice::peak));
    effect.set(S::makeup, 0.0);
    effect.set(S::makeup_auto, 0.0);
    effect.set(S::look_ahead, 0.0);
    effect.set(S::mix, 100.0);
}

void compressing_settings(MeasuredEffect& effect, double attack_ms = 0.05,
                          double release_ms = 5.0)
{
    effect.set(S::threshold, -20.0);
    effect.set(S::ratio, 4.0);
    effect.set(S::limit, 0.0);
    effect.set(S::knee, 0.0);
    effect.set(S::attack, attack_ms);
    effect.set(S::release, release_ms);
    effect.set(S::release_auto, 0.0);
    effect.set(S::detect, static_cast<double>(DetectChoice::peak));
    effect.set(S::makeup, 0.0);
    effect.set(S::makeup_auto, 0.0);
    effect.set(S::look_ahead, 0.0);
    effect.set(S::mix, 100.0);
}

double largest_step_between(const std::vector<double>& signal, std::size_t from,
                            std::size_t to)
{
    double largest = 0.0;
    from = std::max<std::size_t>(from, 1);
    to = std::min(to, signal.size());
    for (std::size_t n = from; n < to; ++n) {
        largest = std::max(largest, std::abs(signal[n] - signal[n - 1]));
    }
    return largest;
}

double reduction_db_of(const StereoSignal& out, const StereoSignal& in, std::size_t frame)
{
    const double gain = std::abs(out.left[frame] / in.left[frame]);
    return -20.0 * std::log10(std::max(gain, 1.0e-300));
}

double release_time_ms(MeasuredEffect& effect, double rate, double sustain_seconds,
                       double release_ms)
{
    const auto sustain = static_cast<std::size_t>(std::llround(rate * sustain_seconds));
    const auto tail = static_cast<std::size_t>(
        std::llround(rate * std::max(0.05, release_ms * 0.001 * 15.0)));
    StereoSignal in{.left = std::vector<double>(sustain + tail, 0.01),
                    .right = std::vector<double>(sustain + tail, 0.01)};
    std::fill_n(in.left.begin(), static_cast<std::ptrdiff_t>(sustain), 1.0);
    std::fill_n(in.right.begin(), static_cast<std::ptrdiff_t>(sustain), 1.0);
    const StereoSignal out = effect.run(in);
    std::size_t at = sustain;
    for (; at < out.left.size(); ++at) {
        if (reduction_db_of(out, in, at) <= 1.5) {
            break;
        }
    }
    REQUIRE(at < out.left.size());
    return static_cast<double>(at - sustain) / rate * 1000.0;
}

struct Song {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    std::filesystem::path file;

    explicit Song(const std::vector<std::vector<float>>& clip, std::uint32_t block = 64)
        : renderer(engine, AudioFormat{.sample_rate = 48000.0,
                                       .max_block_frames = block,
                                       .output_channels = 2})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        file = sources.write("clip.wav", float_wav_file(48000, clip));
    }

    TrackId add_track()
    {
        tracks.push_back(project.add_audio_track("track " + std::to_string(tracks.size())));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        return tracks.back();
    }

    void launch_all()
    {
        for (std::size_t t = 0; t < tracks.size(); ++t) {
            REQUIRE(engine.launch_clip(tracks[t], clips[t]));
        }
    }
};

std::vector<std::vector<float>> varied_clip(std::size_t frames)
{
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        left[n] = 0.25f * static_cast<float>(
                             std::sin(2.0 * std::numbers::pi * 100.0 * static_cast<double>(n)
                                      / 48000.0));
        right[n] = left[n];
    }
    return {left, right};
}

} // namespace

TEST_CASE("A compressor's static curve matches threshold, ratio and knee",
          "[engine][CMP-1][TEST-6]")
{
    struct Config {
        const char* name;
        double threshold;
        double ratio;
        bool limit;
        double knee;
    };
    const std::array configs{
        Config{"knee off", -20.0, 4.0, false, 0.0},
        Config{"knee 6", -20.0, 4.0, false, 6.0},
        Config{"knee 12", -30.0, 2.0, false, 12.0},
        Config{"knee 24", -10.0, 20.0, false, 24.0},
        Config{"limit", -20.0, 4.0, true, 6.0},
        Config{"ratio 1", -20.0, 1.0, false, 6.0},
    };
    const double rate = GENERATE(from_range(measured_rates));
    const auto frames = static_cast<std::size_t>(
        std::max(512.0, static_cast<double>(std::lround(rate * 0.01))));
    for (const Config& config : configs) {
        INFO(config.name);
        MeasuredEffect compressor(EffectKind::compressor, rate);
        neutral_settings(compressor);
        compressor.set(S::threshold, config.threshold);
        compressor.set(S::ratio, config.ratio);
        compressor.set(S::limit, config.limit ? 1.0 : 0.0);
        compressor.set(S::knee, config.knee);
        for (int level = -70; level <= 0; ++level) {
            const double amplitude = std::pow(10.0, static_cast<double>(level) / 20.0);
            const StereoSignal in = constant(amplitude, frames);
            const StereoSignal out = compressor.run(in);
            const double measured = 20.0 * std::log10(
                std::max(std::abs(out.left.back() / amplitude), 1.0e-300));
            const double expected = compressor_gain_reduction_db(
                static_cast<double>(level), config.threshold,
                config.limit ? infinity : config.ratio, config.knee);
            INFO("level " << level);
            CHECK_THAT(measured, WithinAbs(expected, 0.1));
        }
    }
}

TEST_CASE("A compressor's RMS detection applies the curve to the RMS level",
          "[engine][CMP-3][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double peak_db = GENERATE(-8.0, -16.0);
    CAPTURE(peak_db);
    MeasuredEffect compressor(EffectKind::compressor, rate);
    compressing_settings(compressor, 10.0, 100.0);
    compressor.set(S::detect, static_cast<double>(DetectChoice::rms));
    const double amplitude = std::pow(10.0, peak_db / 20.0);
    const auto frames = static_cast<std::size_t>(std::llround(rate * 0.6));
    StereoSignal in{.left = sine(1000.0, rate, frames, amplitude),
                    .right = sine(1000.0, rate, frames, amplitude)};
    const StereoSignal out = compressor.run(in);
    const std::size_t from = frames / 2;
    const std::vector<double> tail(out.left.begin() + static_cast<std::ptrdiff_t>(from),
                                   out.left.end());
    const double heard = tone(tail, 1000.0, rate).amplitude;
    const double rms_db = peak_db - 10.0 * std::log10(2.0);
    const double expected =
        compressor_gain_reduction_db(rms_db, -20.0, 4.0, 0.0);
    CHECK_THAT(decibels(heard / amplitude), WithinAbs(expected, 0.1));
}

TEST_CASE("A compressor's make-up adds its gain, and auto follows the curve",
          "[engine][CMP-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const auto frames = static_cast<std::size_t>(std::llround(rate * 0.05));
    const StereoSignal in = constant(0.05, frames); // below the threshold
    SECTION("manual")
    {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor);
        compressor.set(S::makeup, 6.0);
        const StereoSignal out = compressor.run(in);
        CHECK_THAT(decibels(out.left.back() / in.left.back()), WithinAbs(6.0, 0.01));
    }
    SECTION("auto")
    {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor);
        compressor.set(S::makeup_auto, 1.0);
        const StereoSignal out = compressor.run(in);
        CHECK_THAT(decibels(out.left.back() / in.left.back()), WithinAbs(7.5, 0.01));
    }
    SECTION("auto with a knee")
    {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor);
        compressor.set(S::knee, 6.0);
        compressor.set(S::makeup_auto, 1.0);
        const StereoSignal out = compressor.run(in);
        const double wanted = compressor_auto_makeup_db(-20.0, 4.0, false, 6.0);
        CHECK_THAT(wanted, WithinAbs(-compressor_gain_reduction_db(0.0, -20.0, 4.0, 6.0) / 2.0,
                                     1.0e-12));
        CHECK_THAT(decibels(out.left.back() / in.left.back()), WithinAbs(wanted, 0.01));
    }
}

TEST_CASE("A compressor's attack and release take the time they say",
          "[engine][CMP-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    SECTION("attack")
    {
        for (const double attack_ms : {1.0, 10.0, 100.0}) {
            INFO("attack " << attack_ms << " ms");
            MeasuredEffect compressor(EffectKind::compressor, rate);
            compressing_settings(compressor, attack_ms, 5.0);
            const auto low = static_cast<std::size_t>(std::llround(rate * 0.05));
            const auto high = static_cast<std::size_t>(
                std::llround(rate * std::max(0.05, attack_ms * 0.001 * 4.0)));
            StereoSignal step{.left = std::vector<double>(low + high, 0.01),
                              .right = std::vector<double>(low + high, 0.01)};
            std::fill(step.left.begin() + static_cast<std::ptrdiff_t>(low), step.left.end(),
                      1.0);
            std::fill(step.right.begin() + static_cast<std::ptrdiff_t>(low), step.right.end(),
                      1.0);
            const StereoSignal out = compressor.run(step);
            std::size_t at = low;
            for (; at < out.left.size(); ++at) {
                if (reduction_db_of(out, step, at) >= 13.5) {
                    break;
                }
            }
            REQUIRE(at < out.left.size());
            const double elapsed = static_cast<double>(at - low);
            const double expected = attack_ms * 0.001 * rate;
            CHECK_THAT(elapsed, WithinAbs(expected, std::max(2.0, 0.05 * expected)));
        }
    }
    SECTION("release")
    {
        for (const double release_ms : {10.0, 100.0, 1000.0}) {
            INFO("release " << release_ms << " ms");
            MeasuredEffect compressor(EffectKind::compressor, rate);
            compressing_settings(compressor, 0.05, release_ms);
            const auto high = static_cast<std::size_t>(std::llround(rate * 0.1));
            const auto low = static_cast<std::size_t>(
                std::llround(rate * std::max(0.05, release_ms * 0.001 * 1.5)));
            StereoSignal step{.left = std::vector<double>(high + low, 1.0),
                              .right = std::vector<double>(high + low, 1.0)};
            std::fill(step.left.begin() + static_cast<std::ptrdiff_t>(high), step.left.end(),
                      0.01);
            std::fill(step.right.begin() + static_cast<std::ptrdiff_t>(high), step.right.end(),
                      0.01);
            const StereoSignal out = compressor.run(step);
            std::size_t at = high;
            for (; at < out.left.size(); ++at) {
                if (reduction_db_of(out, step, at) <= 1.5) {
                    break;
                }
            }
            REQUIRE(at < out.left.size());
            const double elapsed = static_cast<double>(at - high);
            const double expected = release_ms * 0.001 * rate;
            CHECK_THAT(elapsed, WithinAbs(expected, std::max(2.0, 0.05 * expected)));
        }
    }
}

TEST_CASE("A compressor's Auto Release gets slower the longer it has worked",
          "[engine][CMP-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const auto make = [&] {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, 0.05, 100.0);
        compressor.set(S::release_auto, 1.0);
        return compressor;
    };
    MeasuredEffect quick = make();
    const double short_ms = release_time_ms(quick, rate, 0.2, 100.0);
    MeasuredEffect long_worked = make();
    const double long_ms = release_time_ms(long_worked, rate, 5.0, 100.0);
    INFO("after 0.2 s: " << short_ms << " ms; after 5 s: " << long_ms << " ms");
    CHECK(short_ms > 130.0);
    CHECK(short_ms < 250.0);
    CHECK(long_ms > 450.0);
    CHECK(long_ms > 3.0 * short_ms);
}

TEST_CASE("A compressor's look-ahead delays exactly and reduces on arrival",
          "[engine][CMP-5][FX-7][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const auto latency = static_cast<std::size_t>(std::llround(0.005 * rate));
    SECTION("delay")
    {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        neutral_settings(compressor);
        compressor.set(S::look_ahead, static_cast<double>(LookAheadChoice::five_ms));
        StereoSignal in{.left = std::vector<double>(3 * latency + 100, 0.0),
                        .right = std::vector<double>(3 * latency + 100, 0.0)};
        in.left[20] = 0.75;
        in.right[20] = 0.75;
        const StereoSignal out = compressor.run(in);
        CHECK(compressor.latency() == latency);
        for (std::size_t n = 0; n < out.left.size(); ++n) {
            const double wanted = n == 20 + latency ? 0.75 : 0.0;
            INFO("frame " << n);
            CHECK(out.left[n] == wanted);
            CHECK(out.right[n] == wanted);
        }
    }
    SECTION("a sudden peak is already reduced")
    {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, 0.5, 50.0);
        compressor.set(S::look_ahead, static_cast<double>(LookAheadChoice::five_ms));
        const auto start = static_cast<std::size_t>(std::llround(rate * 0.05));
        StereoSignal step{.left = std::vector<double>(start + latency + 128, 0.0),
                          .right = std::vector<double>(start + latency + 128, 0.0)};
        std::fill(step.left.begin() + static_cast<std::ptrdiff_t>(start), step.left.end(), 1.0);
        std::fill(step.right.begin() + static_cast<std::ptrdiff_t>(start), step.right.end(), 1.0);
        const StereoSignal out = compressor.run(step);
        CHECK(std::abs(out.left[start + latency - 1]) < 1.0e-12);
        CHECK(reduction_db_of(out, step, start + latency) >= 14.0);
    }
}

TEST_CASE("A compressor at 1:1 without make-up is neutral, delayed by its look-ahead",
          "[engine][CMP-1][CMP-4][FX-3][FX-7][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    for (const double look_ahead : {0.0, 2.0}) {
        INFO("look ahead choice " << look_ahead);
        const auto latency = look_ahead == 0.0
                                 ? std::size_t{0}
                                 : static_cast<std::size_t>(std::llround(0.005 * rate));
        MeasuredEffect compressor(EffectKind::compressor, rate);
        neutral_settings(compressor);
        compressor.set(S::look_ahead, look_ahead);
        StereoSignal in{.left = noise(1, 12000), .right = noise(2, 12000)};
        const StereoSignal wanted = delayed(in, latency);
        CHECK(compressor.run(in) == wanted);

        // After working, and brought back to neutral, it is neutral again.
        compressor.set(S::ratio, 4.0);
        compressor.set(S::threshold, -30.0);
        (void)compressor.run({.left = noise(3, 4000), .right = noise(4, 4000)});
        compressor.set(S::ratio, 1.0);
        compressor.set(S::threshold, -20.0);
        const StereoSignal silence = constant(0.0, static_cast<std::size_t>(rate * 0.05));
        (void)compressor.run(silence);
        StereoSignal in2{.left = noise(4, 6000), .right = noise(5, 6000)};
        CHECK(compressor.run(in2) == delayed(in2, latency));
    }
}

TEST_CASE("A compressor's Mix keeps the dry in time with the wet",
          "[engine][CMP-4][FX-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    SECTION("Mix 0 is the delayed input")
    {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor);
        compressor.set(S::threshold, -40.0);
        compressor.set(S::ratio, 20.0);
        compressor.set(S::look_ahead, static_cast<double>(LookAheadChoice::five_ms));
        compressor.set(S::mix, 0.0);
        const auto latency = static_cast<std::size_t>(std::llround(0.005 * rate));
        StereoSignal in{.left = noise(1, 8000), .right = noise(2, 8000)};
        CHECK(compressor.run(in) == delayed(in, latency));
    }
    SECTION("Mix 50 has no comb filtering")
    {
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, 10.0, 100.0);
        compressor.set(S::detect, static_cast<double>(DetectChoice::rms));
        compressor.set(S::look_ahead, static_cast<double>(LookAheadChoice::five_ms));
        compressor.set(S::mix, 50.0);
        const double amplitude = 0.5;
        const auto frames = static_cast<std::size_t>(std::llround(rate * 0.6));
        StereoSignal in{.left = sine(1000.0, rate, frames, amplitude),
                        .right = sine(1000.0, rate, frames, amplitude)};
        const StereoSignal out = compressor.run(in);
        const std::size_t from = frames / 2;
        const std::vector<double> tail(out.left.begin() + static_cast<std::ptrdiff_t>(from),
                                       out.left.end());
        const double heard = tone(tail, 1000.0, rate).amplitude;
        const double rms_db = decibels(amplitude) - 10.0 * std::log10(2.0);
        const double reduction =
            compressor_gain_reduction_db(rms_db, -20.0, 4.0, 0.0);
        const double gain = std::pow(10.0, reduction / 20.0);
        const double expected = amplitude * (0.5 + 0.5 * gain);
        CHECK_THAT(decibels(heard / expected), WithinAbs(0.0, 0.1));
    }
}

TEST_CASE("A compressor's settings and switches move without clicks",
          "[engine][FX-2][CMP-1][CMP-2][CMP-3][CMP-4][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    SECTION("continuous settings move over noise")
    {
        const std::size_t frames = static_cast<std::size_t>(std::llround(rate * 0.25));
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor);
        compressor.move(S::threshold, [frames](std::size_t n) {
            return -40.0 + 30.0 * static_cast<double>(n) / static_cast<double>(frames);
        });
        compressor.move(S::ratio, [frames](std::size_t n) {
            return 1.5 + 10.0 * static_cast<double>(n) / static_cast<double>(frames);
        });
        compressor.move(S::knee, [frames](std::size_t n) {
            return 24.0 * std::sin(std::numbers::pi * static_cast<double>(n)
                                   / static_cast<double>(frames));
        });
        compressor.move(S::attack, [frames](std::size_t n) {
            return 1.0 + 80.0 * std::abs(std::sin(2.0 * std::numbers::pi
                                                  * static_cast<double>(n)
                                                  / static_cast<double>(frames)));
        });
        compressor.move(S::release, [frames](std::size_t n) {
            return 20.0 + 600.0 * static_cast<double>(n) / static_cast<double>(frames);
        });
        const StereoSignal in{.left = noise(1, frames, 0.5), .right = noise(2, frames, 0.5)};
        const StereoSignal out = compressor.run(in);
        for (std::size_t n = 0; n < frames; ++n) {
            INFO("frame " << n);
            REQUIRE(std::isfinite(out.left[n]));
            REQUIRE(std::isfinite(out.right[n]));
            CHECK(std::abs(out.left[n]) <= 0.5 + 1.0e-9);
            CHECK(std::abs(out.right[n]) <= 0.5 + 1.0e-9);
        }
        CHECK(largest_step(out.left) < largest_step(in.left) * 1.2 + 0.01);
        CHECK(largest_step(out.right) < largest_step(in.right) * 1.2 + 0.01);
    }
    SECTION("Limit switches without a click")
    {
        const auto frames = static_cast<std::size_t>(std::llround(rate * 0.2));
        const auto split = frames / 2;
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, 0.05, 50.0);
        compressor.move(S::limit, [split](std::size_t n) { return n < split ? 0.0 : 1.0; });
        const StereoSignal out = compressor.run(constant(0.25, frames));
        CHECK(largest_step_between(out.left, 500, frames) < 0.003);
        CHECK(largest_step_between(out.right, 500, frames) < 0.003);
    }
    SECTION("Detect switches without a click")
    {
        const auto frames = static_cast<std::size_t>(std::llround(rate * 0.4));
        const auto split = frames / 2;
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, 0.05, 50.0);
        compressor.move(S::detect, [split](std::size_t n) { return n < split ? 0.0 : 1.0; });
        StereoSignal in{.left = sine(30.0, rate, frames, 0.5),
                        .right = sine(30.0, rate, frames, 0.5)};
        const StereoSignal out = compressor.run(in);
        CHECK(largest_step(out.left) < 0.006);
        CHECK(largest_step(out.right) < 0.006);
    }
    SECTION("Auto Make-up switches without a click")
    {
        const auto frames = static_cast<std::size_t>(std::llround(rate * 0.2));
        const auto split = frames / 2;
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, 0.05, 50.0);
        compressor.move(S::makeup_auto,
                        [split](std::size_t n) { return n < split ? 0.0 : 1.0; });
        const StereoSignal out = compressor.run(constant(0.25, frames));
        CHECK(largest_step_between(out.left, 500, frames) < 0.004);
        CHECK(largest_step_between(out.right, 500, frames) < 0.004);
    }
    SECTION("Auto Release switches without a click")
    {
        const auto frames = static_cast<std::size_t>(std::llround(rate * 0.4));
        const auto quiet = frames / 2;
        const auto split = quiet + frames / 8;
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, 0.05, 100.0);
        compressor.move(S::release_auto,
                        [split](std::size_t n) { return n < split ? 0.0 : 1.0; });
        StereoSignal in = constant(0.9, frames);
        std::fill(in.left.begin() + static_cast<std::ptrdiff_t>(quiet), in.left.end(), 0.15);
        std::fill(in.right.begin() + static_cast<std::ptrdiff_t>(quiet), in.right.end(), 0.15);
        const StereoSignal out = compressor.run(in);
        CHECK(largest_step_between(out.left, quiet + 1, frames) < 0.02);
        CHECK(largest_step_between(out.right, quiet + 1, frames) < 0.02);
    }
}

TEST_CASE("A compressor publishes its input level and reduction",
          "[engine][CMP-7][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    MeasuredEffect compressor(EffectKind::compressor, rate);
    compressing_settings(compressor, 0.05, 50.0);
    const auto frames = static_cast<std::size_t>(std::llround(rate * 0.05));
    const StereoSignal in = constant(0.5, frames);
    const StereoSignal out = compressor.run(in);
    const double own_reduction = -decibels(out.left.back() / in.left.back());
    const auto reading = compressor.take_reading();
    REQUIRE(reading);
    CHECK_THAT(reading->input_db, WithinAbs(-6.020599913, 0.01));
    CHECK_THAT(reading->reduction_db, WithinAbs(own_reduction, 0.1));
    const auto again = compressor.take_reading();
    REQUIRE(again);
    CHECK(again->reduction_db == 0.0);
    CHECK(std::isinf(again->input_db));
    CHECK(again->input_db < 0.0);
}

TEST_CASE("A chain reports a look-ahead compressor's latency, on and off",
          "[engine][CMP-5][FX-7][LAT-1][TRK-3]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Track");
    const DeviceId device =
        project.add_device(track, EffectDevice::of(EffectKind::compressor));
    project.set_effect_setting(track, device, S::look_ahead,
                               static_cast<double>(LookAheadChoice::ten_ms));
    DestinationValues values;
    Chain chain;
    chain.add(*project.track(track).device<EffectDevice>(device), 48000.0, values);
    values.connect({});
    values.reserve_block(64);
    chain.reserve_block(64);
    CHECK(chain.reported_latency() == 480);
    CHECK(chain.running_latency() == 480);

    project.set_device(track, device, &EffectDevice::enabled, false);
    chain.set(project.track(track));
    CHECK(chain.reported_latency() == 480);
    CHECK(chain.running_latency() == 480);
}

TEST_CASE("A look-ahead compressor is compensated at Main and across edits",
          "[engine][CMP-5][FX-7][LAT-1][TRK-3][RT-2][TEST-6]")
{
    constexpr std::size_t frames = 9000;
    const auto clip = varied_clip(frames);
    const auto arrange = [](Song& song, bool with_compressor, bool enabled,
                            double look_ahead) -> DeviceId {
        const TrackId first = song.add_track();
        song.project.set_track_pan(first, -1.0);
        const TrackId second = song.add_track();
        song.project.set_track_pan(second, 1.0);
        DeviceId device{};
        if (with_compressor) {
            device = song.project.add_device(first,
                                             EffectDevice::of(EffectKind::compressor));
            song.project.set_effect_setting(first, device, S::ratio, 1.0);
            song.project.set_effect_setting(first, device, S::look_ahead, look_ahead);
            if (!enabled) {
                song.project.set_device(first, device, &EffectDevice::enabled, false);
            }
        }
        return device;
    };

    // The same two tracks with no compressor, in time with each other.
    Song baseline(clip);
    (void)arrange(baseline, false, true, 0.0);
    baseline.engine.update(baseline.project);
    baseline.launch_all();
    const RenderedChannels plain = baseline.renderer.render(frames);
    CHECK(plain[0][100] == plain[1][100]);

    const auto check_shifted = [&](const RenderedChannels& heard, const RenderedChannels& ref,
                                   std::size_t shift, std::size_t from, std::size_t to) {
        double largest = 0.0;
        for (std::size_t c = 0; c < 2; ++c) {
            for (std::size_t n = from; n < to; ++n) {
                const double expected =
                    n >= shift && n - shift < ref[c].size()
                        ? static_cast<double>(ref[c][n - shift])
                        : 0.0;
                largest = std::max(largest, std::abs(static_cast<double>(heard[c][n]) - expected));
            }
        }
        CHECK(largest < 1.0e-6);
    };

    // 10 ms at 48 kHz is 480 frames, and both tracks arrive together.
    Song on(clip);
    const DeviceId device = arrange(on, true, true,
                                    static_cast<double>(LookAheadChoice::ten_ms));
    on.engine.update(on.project);
    on.launch_all();
    const RenderedChannels heard = on.renderer.render(frames);
    check_shifted(heard, plain, 480, 0, frames);

    Song off(clip);
    (void)arrange(off, true, false, static_cast<double>(LookAheadChoice::ten_ms));
    off.engine.update(off.project);
    off.launch_all();
    const RenderedChannels switched_off = off.renderer.render(frames);
    check_shifted(switched_off, plain, 480, 0, frames);

    // Switching off while playing moves nothing.
    constexpr std::size_t before = 2400;
    Song switching(clip);
    const DeviceId switched = arrange(switching, true, true,
                                      static_cast<double>(LookAheadChoice::ten_ms));
    switching.engine.update(switching.project);
    switching.launch_all();
    const RenderedChannels first_part = switching.renderer.render(before);
    switching.project.set_device(switching.tracks[0], switched, &EffectDevice::enabled,
                                 false);
    switching.engine.update(switching.project);
    const RenderedChannels after = switching.renderer.render(frames - before);
    CHECK(switching.engine.compensated_latency() == 480);
    double largest_late = 0.0;
    for (std::size_t c = 0; c < 2; ++c) {
        for (std::size_t n = 0; n < before; ++n) {
            const double expected = n >= 480 ? static_cast<double>(plain[c][n - 480]) : 0.0;
            const double now = static_cast<double>(first_part[c][n]);
            largest_late = std::max(largest_late, std::abs(now - expected));
        }
        for (std::size_t n = before + 400; n < frames; ++n) {
            const double expected = static_cast<double>(plain[c][n - 480]);
            const double now =
                static_cast<double>(after[c][n - before]);
            largest_late = std::max(largest_late, std::abs(now - expected));
        }
    }
    CHECK(largest_late < 1.0e-5);
    (void)device;

    // Changing Look Ahead makes a new graph, compensated to the new latency.
    Song changing(clip);
    const DeviceId changed = arrange(changing, true, true,
                                     static_cast<double>(LookAheadChoice::ten_ms));
    changing.engine.update(changing.project);
    changing.launch_all();
    const RenderedChannels early = changing.renderer.render(before);
    CHECK(changing.engine.compensated_latency() == 480);
    changing.project.set_effect_setting(changing.tracks[0], changed, S::look_ahead,
                                        static_cast<double>(LookAheadChoice::five_ms));
    changing.engine.update_mixer(changing.project);
    CHECK(changing.engine.compensated_latency() == 240);
    const RenderedChannels late = changing.renderer.render(frames - before);
    double largest_changed = 0.0;
    for (std::size_t n = 1000; n < frames - before; ++n) {
        const std::size_t global = before + n;
        const double left = static_cast<double>(late[0][n]);
        const double right = static_cast<double>(late[1][n]);
        largest_changed = std::max(largest_changed, std::abs(left - right));
        const double expected = static_cast<double>(plain[0][global - 240]);
        largest_changed = std::max(largest_changed, std::abs(left - expected));
    }
    CHECK(largest_changed < 1.0e-4);
    (void)early;
}

TEST_CASE("A compressor's settings are in the table and the document",
          "[engine][CMP-1][CMP-2][CMP-3][CMP-4][CMP-5][FX-2][FX-4][PRJ-2][PRJ-3]")
{
    const EffectType& type = effect_type(EffectKind::compressor);
    CHECK(type.key == "compressor");
    CHECK(type.name == "Compressor");
    CHECK(type.settings.size() == CompressorSetting::count);
    CHECK(type.settings[S::ratio].curve == EffectSetting::Curve::logarithmic);
    CHECK(type.settings[S::attack].curve == EffectSetting::Curve::logarithmic);
    CHECK(type.settings[S::release].curve == EffectSetting::Curve::logarithmic);
    CHECK_FALSE(type.settings[S::look_ahead].modulated);
    for (std::size_t n = 0; n < CompressorSetting::count; ++n) {
        if (n != S::look_ahead) {
            CHECK(type.settings[n].modulated);
        }
    }
    CHECK(type.settings[S::ratio].range().value_at(0.5)
          == Catch::Approx(std::sqrt(20.0)).margin(1.0e-9));

    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Track");
    const DeviceId device =
        project.add_device(track, EffectDevice::of(EffectKind::compressor));
    const auto values_of = [&](const Project& from) {
        return from.track(track).device<EffectDevice>(device)->values;
    };
    const std::vector<double> initial = values_of(project);
    CHECK(initial
          == std::vector<double>{-20.0, 4.0, 0.0, 6.0, 10.0, 100.0, 0.0, 0.0,
                                 0.0, 0.0, 0.0, 100.0, 100.0, 0.0, 100.0, 0.0, 8000.0});

    const std::vector<double> wanted{ -30.0, 8.0, 1.0, 3.0, 0.5, 1500.0, 1.0, 1.0,
                                      4.0, 1.0, 2.0, 70.0, 40.0, 1.0, 150.0, 1.0, 6000.0 };
    for (std::size_t n = 0; n < wanted.size(); ++n) {
        project.set_effect_setting(track, device, n, wanted[n]);
    }
    CHECK(values_of(project) == wanted);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"effect\": \"compressor\""));
    CHECK_THAT(document, ContainsSubstring("\"threshold\": -30"));
    CHECK_THAT(document, ContainsSubstring("\"ratio\": 8"));
    CHECK_THAT(document, ContainsSubstring("\"limit\": true"));
    CHECK_THAT(document, ContainsSubstring("\"knee\": 3"));
    CHECK_THAT(document, ContainsSubstring("\"attack\": 0.5"));
    CHECK_THAT(document, ContainsSubstring("\"release\": 1500"));
    CHECK_THAT(document, ContainsSubstring("\"release_auto\": true"));
    CHECK_THAT(document, ContainsSubstring("\"detect\": \"rms\""));
    CHECK_THAT(document, ContainsSubstring("\"makeup\": 4"));
    CHECK_THAT(document, ContainsSubstring("\"makeup_auto\": true"));
    CHECK_THAT(document, ContainsSubstring("\"look_ahead\": \"5\""));
    CHECK_THAT(document, ContainsSubstring("\"mix\": 70"));
    CHECK_THAT(document, ContainsSubstring("\"sidechain_mix\": 40"));
    CHECK_THAT(document, ContainsSubstring("\"sidechain_low_cut\": true"));
    CHECK_THAT(document, ContainsSubstring("\"sidechain_low_cut_frequency\": 150"));
    CHECK_THAT(document, ContainsSubstring("\"sidechain_high_cut\": true"));
    CHECK_THAT(document, ContainsSubstring("\"sidechain_high_cut_frequency\": 6000"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(project_document(opened) == document);
    CHECK(opened.track(track).device<EffectDevice>(device)->values == wanted);

    CHECK_THROWS_WITH(project.set_effect_setting(track, device, S::threshold, 0.5),
                      ContainsSubstring("\"threshold\" must be from -60 to 0"));
    CHECK_THROWS_WITH(project.set_effect_setting(track, device, S::ratio, 21.0),
                      ContainsSubstring("\"ratio\" must be from 1 to 20"));
    CHECK_THROWS_WITH(project.set_effect_setting(track, device, S::look_ahead, 4.0),
                      ContainsSubstring("\"look_ahead\" must be from 0 to 3"));

    const ModulatorId lfo = project.add_lfo(track);
    CHECK_THROWS_AS(project.add_offset(lfo,
                                       EffectSettingDestination{device, S::look_ahead}, 0.5),
                    std::out_of_range);
    (void)project.add_offset(lfo, EffectSettingDestination{device, S::threshold}, 0.5);
    const std::string with_amount = project_document(project);
    const std::size_t place = with_amount.find("\"setting\": \"threshold\"");
    REQUIRE(place != std::string::npos);
    const std::string key("\"setting\": \"threshold\"");
    const std::string bad = with_amount.substr(0, place) + "\"setting\": \"look_ahead\""
                            + with_amount.substr(place + key.size());
    CHECK_THROWS_WITH(read_project_document(bad, folder.path()),
                      ContainsSubstring("cannot be modulated"));
}

TEST_CASE("A compressor holds a tone on its curve, whatever its attack and release",
          "[engine][CMP-1][CMP-2][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    // Its level falls to nothing twice a cycle, which must not let the gain back up.
    for (const auto& [attack_ms, release_ms] :
         {std::pair{10.0, 100.0}, std::pair{30.0, 100.0}, std::pair{100.0, 200.0}}) {
        INFO("attack " << attack_ms << " ms, release " << release_ms << " ms");
        MeasuredEffect compressor(EffectKind::compressor, rate);
        compressing_settings(compressor, attack_ms, release_ms);
        const auto frames = static_cast<std::size_t>(std::llround(rate));
        const std::vector<double> in = sine(1000.0, rate, frames);
        const StereoSignal out = compressor.run({.left = in, .right = in});
        const std::vector<double> tail(
            out.left.begin() + static_cast<std::ptrdiff_t>(frames / 2), out.left.end());
        CHECK_THAT(decibels(tone(tail, 1000.0, rate).amplitude), WithinAbs(-15.0, 0.3));
    }
}

TEST_CASE("A compressor goes over to another look-ahead without a gap or a click",
          "[engine][CMP-5][FX-2][FX-7][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double from = GENERATE(0.0, 1.0, 3.0);
    const double to = GENERATE(0.0, 2.0, 3.0);
    CAPTURE(rate, from, to);
    MeasuredEffect compressor(EffectKind::compressor, rate);
    neutral_settings(compressor);
    compressor.set(S::look_ahead, from);
    // Whole cycles in every one of them, so that only a gap or a click changes it.
    const auto part = static_cast<std::size_t>(std::llround(rate * 0.2));
    const std::vector<double> in = sine(1000.0, rate, 2 * part, 0.5);
    const auto half = [&](std::size_t start) {
        const auto first = in.begin() + static_cast<std::ptrdiff_t>(start);
        const std::vector<double> side(first, first + static_cast<std::ptrdiff_t>(part));
        return StereoSignal{.left = side, .right = side};
    };
    StereoSignal out = compressor.run(half(0));
    compressor.set(S::look_ahead, to);
    const StereoSignal after = compressor.run(half(part));
    out.left.insert(out.left.end(), after.left.begin(), after.left.end());
    const auto settled = static_cast<std::size_t>(std::llround(rate * 0.02));
    double largest = 0.0;
    for (std::size_t n = settled; n < in.size(); ++n) {
        largest = std::max(largest, std::abs(out.left[n] - in[n]));
    }
    // The look-ahead is a whole number of frames, and not of cycles at 44.1 kHz.
    CHECK(largest < (rate == 44100.0 ? 0.04 : 1.0e-9));
}

TEST_CASE("A compressor rests once its look-ahead is empty, and its gain still comes back",
          "[engine][FX-5][CMP-2][CMP-5][TEST-6]")
{
    const double rate = GENERATE(from_range(measured_rates));
    const double look_ahead = GENERATE(0.0, 3.0);
    const auto latency =
        static_cast<std::size_t>(std::llround(look_ahead == 0.0 ? 0.0 : 0.01 * rate));
    CAPTURE(rate, look_ahead);
    const auto quarter = static_cast<std::size_t>(std::llround(rate * 0.25));
    const auto make = [&](MeasuredEffect& compressor) {
        compressing_settings(compressor, 10.0, 1000.0);
        compressor.set(S::look_ahead, look_ahead);
        (void)compressor.run(constant(1.0, quarter));
    };
    MeasuredEffect played(EffectKind::compressor, rate);
    MeasuredEffect skipped(EffectKind::compressor, rate);
    make(played);
    make(skipped);
    CHECK(skipped.rings() == (latency != 0));
    (void)played.run(constant(0.0, latency));
    (void)skipped.run(constant(0.0, latency));
    CHECK_FALSE(skipped.rings());

    (void)played.run(constant(0.0, quarter));
    for (std::size_t left = quarter; left != 0;) {
        const std::size_t frames = std::min<std::size_t>(left, 256);
        skipped.skip(frames);
        left -= frames;
    }
    const StereoSignal wanted = played.run(constant(0.01, quarter));
    const StereoSignal heard = skipped.run(constant(0.01, quarter));
    double largest = 0.0;
    for (std::size_t n = 0; n < quarter; ++n) {
        largest = std::max(largest, std::abs(heard.left[n] - wanted.left[n]));
    }
    CHECK(largest < 1.0e-9);
    // It was still on its way: a quarter of the release is not all of it.
    CHECK(wanted.left[latency] < 0.009);
}

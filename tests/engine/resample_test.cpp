// SPDX-License-Identifier: AGPL-3.0-or-later

// Sample-rate conversion (AUD-5): the converted audio is the same sound at
// the new rate, and what the new rate cannot hold is rejected, not folded
// back (high quality).

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/resample.hpp>

#include <samplerate.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

using evenflow::engine::AudioData;
using evenflow::engine::resample;

namespace {

std::vector<float> sine(std::size_t frames, double frequency, double rate, double amplitude = 0.5)
{
    std::vector<float> samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            amplitude
            * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n) / rate));
    }
    return samples;
}

double peak(std::span<const float> samples, std::size_t from, std::size_t to)
{
    double largest = 0.0;
    for (std::size_t n = from; n < to; ++n) {
        largest = std::max(largest, static_cast<double>(std::abs(samples[n])));
    }
    return largest;
}

} // namespace

TEST_CASE("Converting to the same rate changes nothing", "[engine][AUD-5]")
{
    const AudioData source(48000, {sine(1000, 440.0, 48000.0)});
    const AudioData same = resample(source, 48000);
    CHECK(same.sample_rate() == 48000);
    REQUIRE(same.frames() == source.frames());
    CHECK(std::equal(same.channel(0).begin(), same.channel(0).end(), source.channel(0).begin()));
}

TEST_CASE("A converted tone is the same tone at the new rate", "[engine][AUD-5]")
{
    const auto [from, to] = GENERATE(std::pair<std::uint32_t, std::uint32_t>{44100, 48000},
                                     std::pair<std::uint32_t, std::uint32_t>{48000, 44100},
                                     std::pair<std::uint32_t, std::uint32_t>{22050, 96000},
                                     std::pair<std::uint32_t, std::uint32_t>{96000, 44100});
    CAPTURE(from, to);
    const double frequency = 1000.0;
    const auto frames = static_cast<std::size_t>(from) / 2; // half a second
    const AudioData source(from, {sine(frames, frequency, from)});
    const AudioData converted = resample(source, to);

    CHECK(converted.sample_rate() == to);
    CHECK(converted.channel_count() == 1);
    const auto expected_frames = static_cast<std::size_t>(std::llround(
        static_cast<double>(frames) * static_cast<double>(to) / static_cast<double>(from)));
    REQUIRE(converted.frames() == expected_frames);

    // Away from the edges the samples are those of the ideal tone, so the
    // error is far below anything audible (-80 dB of a 0.5 tone).
    double worst = 0.0;
    for (std::size_t n = 2000; n + 2000 < converted.frames(); ++n) {
        const double ideal = 0.5
                             * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n)
                                        / static_cast<double>(to));
        worst = std::max(worst, std::abs(static_cast<double>(converted.channel(0)[n]) - ideal));
    }
    CHECK(worst < 5.0e-5);
}

TEST_CASE("The conversion is that of libsamplerate's best filter", "[engine][AUD-5]")
{
    using Rates = std::pair<std::uint32_t, std::uint32_t>;
    const auto [from, to] =
        GENERATE(Rates{44100, 48000}, Rates{48000, 44100}, Rates{44100, 96000}, Rates{96000, 48000},
                 Rates{48000, 96000}, Rates{22050, 48000}, Rates{192000, 44100}, Rates{8000, 44100},
                 Rates{44099, 48000}, Rates{48000, 48000 * 3});
    CAPTURE(from, to);
    // Noise, which has every frequency there is, up to both ends.
    const std::size_t frames = 20'000;
    std::mt19937 random(5);
    std::uniform_real_distribution<float> number(-0.5F, 0.5F);
    std::vector<std::vector<float>> channels(2, std::vector<float>(frames));
    std::vector<float> interleaved;
    for (std::size_t n = 0; n < frames; ++n) {
        for (auto& channel : channels) {
            channel[n] = number(random);
            interleaved.push_back(channel[n]);
        }
    }
    const AudioData converted = resample(AudioData(from, channels), to);

    const double ratio = static_cast<double>(to) / static_cast<double>(from);
    std::vector<float> expected(2 * (converted.frames() + 16));
    SRC_DATA data{};
    data.data_in = interleaved.data();
    data.input_frames = static_cast<long>(frames);
    data.data_out = expected.data();
    data.output_frames = static_cast<long>(converted.frames() + 16);
    data.src_ratio = ratio;
    REQUIRE(src_simple(&data, SRC_SINC_BEST_QUALITY, 2) == 0);
    REQUIRE(data.output_frames_gen + 1 >= static_cast<long>(converted.frames()));

    double worst = 0.0;
    const auto both = std::min(converted.frames(), static_cast<std::size_t>(data.output_frames_gen));
    for (std::size_t n = 0; n < both; ++n) {
        for (std::size_t c = 0; c < 2; ++c) {
            worst = std::max(worst, std::abs(static_cast<double>(converted.channel(c)[n])
                                             - static_cast<double>(expected[2 * n + c])));
        }
    }
    // -120 dB; the filter itself is good for -144 dB.
    CHECK(worst < 1.0e-6);
}

TEST_CASE("Many conversions at once give what each gives alone", "[engine][AUD-5]")
{
    std::vector<std::shared_ptr<const AudioData>> sources;
    for (std::size_t n = 0; n < 40; ++n) {
        sources.push_back(std::make_shared<const AudioData>(
            n % 3 == 0 ? 96000U : 44100U,
            std::vector<std::vector<float>>{
                sine(1000 + 100 * n, 300.0 + static_cast<double>(n), 48000.0)}));
    }
    const auto converted = evenflow::engine::resample_all(sources, 48000);
    REQUIRE(converted.size() == sources.size());
    for (std::size_t n = 0; n < sources.size(); ++n) {
        const AudioData alone = resample(*sources[n], 48000);
        CHECK(converted[n]->sample_rate() == 48000);
        CHECK(std::ranges::equal(converted[n]->channel(0), alone.channel(0)));
    }
    CHECK(evenflow::engine::resample_all({}, 48000).empty());
    CHECK_THROWS_AS(evenflow::engine::resample_all(sources, 0), std::invalid_argument);
}

TEST_CASE("Tones the new rate cannot hold are rejected, not folded back", "[engine][AUD-5]")
{
    // 30 kHz at 96 kHz converted to 44.1 kHz would alias to 14.1 kHz without
    // a proper low-pass filter.
    const AudioData source(96000, {sine(48000, 30000.0, 96000.0, 0.9)});
    const AudioData converted = resample(source, 44100);
    CHECK(peak(converted.channel(0), 2000, converted.frames() - 2000) < 1.0e-3);
}

TEST_CASE("Stereo channels are converted separately and stay in step", "[engine][AUD-5]")
{
    const AudioData source(44100, {sine(22050, 500.0, 44100.0, 0.5), sine(22050, 2000.0, 44100.0, 0.25)});
    const AudioData converted = resample(source, 48000);
    REQUIRE(converted.channel_count() == 2);
    CHECK(converted.channel(0).size() == converted.channel(1).size());
    CHECK(peak(converted.channel(0), 2000, converted.frames() - 2000) == Catch::Approx(0.5).epsilon(0.01));
    CHECK(peak(converted.channel(1), 2000, converted.frames() - 2000) == Catch::Approx(0.25).epsilon(0.01));
}

TEST_CASE("Empty and very short audio converts without trouble", "[engine][AUD-5]")
{
    const AudioData empty(44100, {std::vector<float>{}});
    CHECK(resample(empty, 48000).frames() == 0);
    const AudioData one(44100, {std::vector<float>{0.5f}});
    CHECK(resample(one, 48000).sample_rate() == 48000);
}

TEST_CASE("Converting to a rate of zero is refused", "[engine][AUD-5]")
{
    const AudioData source(44100, {std::vector<float>(10, 0.0f)});
    CHECK_THROWS_AS(resample(source, 0), std::invalid_argument);
}

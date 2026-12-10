// SPDX-License-Identifier: AGPL-3.0-or-later

// Smoke test: Rubber Band builds through our CMake and stretches a buffer
// (ADR 0009).

#include <rubberband/RubberBandStretcher.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

TEST_CASE("Rubber Band stretches a short buffer to twice its length", "[third_party][ADR-0009]")
{
    constexpr std::size_t sample_rate = 48000;
    constexpr std::size_t input_frames = sample_rate / 2;
    constexpr double ratio = 2.0;

    std::vector<float> input(input_frames);
    for (std::size_t i = 0; i < input_frames; ++i) {
        input[i] = 0.5F * static_cast<float>(std::sin(
                              2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) /
                              static_cast<double>(sample_rate)));
    }

    RubberBand::RubberBandStretcher stretcher(
        sample_rate, 1, RubberBand::RubberBandStretcher::OptionProcessOffline, ratio);
    stretcher.setExpectedInputDuration(input_frames);

    const float* in_channels[1] = {input.data()};
    stretcher.study(in_channels, input_frames, true);
    stretcher.process(in_channels, input_frames, true);

    std::vector<float> output;
    std::vector<float> chunk(4096);
    float* out_channels[1] = {chunk.data()};
    while (stretcher.available() > 0) {
        const std::size_t got = stretcher.retrieve(out_channels, chunk.size());
        output.insert(output.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
    }

    const double expected = static_cast<double>(input_frames) * ratio;
    CHECK(static_cast<double>(output.size()) > expected * 0.98);
    CHECK(static_cast<double>(output.size()) < expected * 1.02);

    const float peak = *std::max_element(output.begin(), output.end());
    CHECK(peak > 0.1F);
    CHECK(peak < 1.0F);
}

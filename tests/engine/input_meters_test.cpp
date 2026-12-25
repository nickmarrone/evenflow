// SPDX-License-Identifier: AGPL-3.0-or-later

// The levels of the device's inputs (IO-8).

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/input_meters.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

using namespace evenflow::engine;

namespace {

void measure(InputMeters& meters, const std::vector<float>& samples)
{
    const float* const channel = samples.data();
    meters.measure({&channel, 1}, samples.size());
}

} // namespace

TEST_CASE("An input's meter shows its largest sample since it was last read", "[engine][IO-8]")
{
    InputMeters meters;
    CHECK(meters.take_peak(0) == 0.0);
    measure(meters, {0.25f, -0.5f, 0.125f});
    measure(meters, {0.25f});
    CHECK(meters.take_peak(0) == 0.5);
    // Another who shows it has it too.
    CHECK(meters.take_peak(0, InputMeters::Reader::settings) == 0.5);
    CHECK(meters.take_peak(0, InputMeters::Reader::settings) == 0.0);
    CHECK(meters.take_peak(0) == 0.0);
    // What is no number is silence.
    constexpr float infinity = std::numeric_limits<float>::infinity();
    measure(meters, {std::numeric_limits<float>::quiet_NaN(), infinity, -infinity, 0.25f});
    CHECK(meters.take_peak(0) == 0.25);
    CHECK_FALSE(meters.clipped(0));
    // There is no such channel.
    CHECK(meters.take_peak(InputMeters::max_channels) == 0.0);
    CHECK_FALSE(meters.clipped(InputMeters::max_channels));
    meters.clear_clip(InputMeters::max_channels);
}

TEST_CASE("An input's steady voltage is told without what moves fast in it", "[engine][CV-38]")
{
    InputMeters meters;
    std::vector<float> in(64);
    for (std::size_t n = 0; n < in.size(); ++n) {
        in[n] = n % 2 == 0 ? 0.1f : -0.5f;
    }
    const std::array<const float*, 2> channels{nullptr, in.data()};
    for (int block = 0; block < 400; ++block) {
        meters.measure(channels, in.size());
    }
    CHECK(std::abs(meters.steady(1) + 0.2) < 1e-6);
    CHECK(meters.steady(0) == 0.0);
    CHECK(meters.steady(1000) == 0.0);
}

TEST_CASE("Three samples in a row at full scale light an input's clip light until it is cleared",
          "[engine][IO-8]")
{
    InputMeters meters;
    measure(meters, {1.0f, 1.0f, 0.5f, -1.0f, -1.0f, 0.0f, 1.0f});
    CHECK_FALSE(meters.clipped(0));
    // In a row from one block to the next, whichever way they go; and with the largest
    // positive sample of 16 bits.
    measure(meters, {-1.0f});
    CHECK_FALSE(meters.clipped(0));
    measure(meters, {32767.0f / 32768.0f, 0.0f, 0.0f});
    CHECK(meters.clipped(0));
    measure(meters, {0.0f, 0.0f});
    CHECK(meters.clipped(0));
    meters.clear_clip(0);
    CHECK_FALSE(meters.clipped(0));
    // It lights again while the input stays there.
    measure(meters, std::vector<float>(16, 1.0f));
    meters.clear_clip(0);
    measure(meters, {1.0f});
    CHECK(meters.clipped(0));
}

TEST_CASE("The engine meters every input of the device, though no track takes it",
          "[engine][IO-8]")
{
    Engine engine;
    OfflineRenderer renderer(engine, {.sample_rate = 48000.0,
                                      .max_block_frames = 64,
                                      .input_channels = 2,
                                      .output_channels = 2});
    const RenderedChannels heard =
        renderer.render(RenderedChannels{std::vector<float>(200, 0.25f), std::vector<float>(200, -1.0f)});
    CHECK(heard[0] == std::vector<float>(200, 0.0f));
    CHECK(engine.input_meters().take_peak(0) == 0.25);
    CHECK_FALSE(engine.input_meters().clipped(0));
    CHECK(engine.input_meters().take_peak(1) == 1.0);
    CHECK(engine.input_meters().clipped(1));
}

// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdint>
#include <stdexcept>

using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;

TEST_CASE("An engine with nothing playing renders exact silence offline", "[engine][SIG-3]")
{
    // Block sizes at both ends of IO-3's range, and one that leaves a short
    // last block.
    const std::uint32_t max_block_frames = GENERATE(16u, 100u, 4096u);
    const AudioFormat format{.sample_rate = 48000.0,
                             .max_block_frames = max_block_frames,
                             .input_channels = 2,
                             .output_channels = 2};
    Engine engine;

    const auto rendered = evenflow::engine::render_offline(engine, format, 48000);

    REQUIRE(rendered.size() == 2);
    for (const auto& channel : rendered) {
        REQUIRE(channel.size() == 48000);
        std::size_t non_silent = 0;
        for (const float sample : channel) {
            // Exact digital silence: +0.0, not merely quiet (and not NaN,
            // which the renderer leaves where nothing was written).
            if (sample != 0.0f) {
                ++non_silent;
            }
        }
        CHECK(non_silent == 0);
    }
}

TEST_CASE("An engine can be prepared again after release", "[engine][SIG-3]")
{
    Engine engine;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 128};
    const AudioFormat quad{.sample_rate = 96000.0, .max_block_frames = 256, .output_channels = 4};

    const auto first = evenflow::engine::render_offline(engine, stereo, 1000);
    const auto second = evenflow::engine::render_offline(engine, quad, 1000);

    CHECK(first.size() == 2);
    REQUIRE(second.size() == 4);
    for (const auto& channel : second) {
        for (const float sample : channel) {
            REQUIRE(sample == 0.0f);
        }
    }
}

TEST_CASE("The engine runs its transport with every block it renders", "[engine][TR-1]")
{
    Engine engine;
    REQUIRE(engine.transport().play());

    // One second at 120 BPM: two quarter notes, whether or not anything plays.
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 333};
    (void)evenflow::engine::render_offline(engine, format, 48000);

    const auto state = engine.transport().state();
    CHECK(state.playing);
    CHECK(state.tick == 2 * evenflow::engine::ticks_per_quarter_note);
}

TEST_CASE("The engine refuses a sample rate it cannot keep time at", "[engine][TR-6]")
{
    Engine engine;
    CHECK_THROWS_AS(engine.prepare(AudioFormat{.sample_rate = 0.0}), std::invalid_argument);
    CHECK_THROWS_AS(engine.prepare(AudioFormat{.sample_rate = -48000.0}), std::invalid_argument);
    CHECK_NOTHROW(engine.prepare(AudioFormat{.sample_rate = 44100.0}));
}

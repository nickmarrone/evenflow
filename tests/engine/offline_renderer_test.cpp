// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using evenflow::engine::AudioBlock;
using evenflow::engine::AudioCallback;
using evenflow::engine::AudioFormat;

// Records how it is driven, and writes a ramp so the test can check that the
// renderer stitches the blocks together in order: output channel c, frame n
// (counted from the start of the render) holds c * 1000 + n.
class RecordingCallback final : public AudioCallback {
public:
    void prepare(const AudioFormat& format) override
    {
        events.push_back("prepare");
        prepared_format = format;
    }

    void process(const AudioBlock& block) noexcept override
    {
        events.push_back("process");
        block_frames.push_back(block.frames);
        input_count = block.inputs.size();
        for (const float* input : block.inputs) {
            for (std::uint32_t n = 0; n < block.frames; ++n) {
                inputs_silent = inputs_silent && input[n] == 0.0f;
            }
        }
        for (std::size_t c = 0; c < block.outputs.size(); ++c) {
            for (std::uint32_t n = 0; n < block.frames; ++n) {
                block.outputs[c][n] = static_cast<float>(c * 1000 + frames_done + n);
            }
        }
        frames_done += block.frames;
    }

    void release() noexcept override { events.push_back("release"); }

    std::vector<std::string> events;
    AudioFormat prepared_format{};
    std::vector<std::uint32_t> block_frames;
    std::size_t input_count = 0;
    bool inputs_silent = true;
    std::size_t frames_done = 0;
};

// Writes nothing at all.
class LazyCallback final : public AudioCallback {
public:
    void prepare(const AudioFormat&) override {}
    void process(const AudioBlock&) noexcept override {}
    void release() noexcept override {}
};

} // namespace

TEST_CASE("Offline rendering drives a callback the way a device does", "[engine][offline]")
{
    RecordingCallback callback;
    const AudioFormat format{.sample_rate = 44100.0,
                             .max_block_frames = 64,
                             .input_channels = 1,
                             .output_channels = 2};

    const auto rendered = evenflow::engine::render_offline(callback, format, 150);

    CHECK(callback.events
          == std::vector<std::string>{"prepare", "process", "process", "process", "release"});
    CHECK(callback.prepared_format.sample_rate == 44100.0);
    CHECK(callback.prepared_format.max_block_frames == 64);
    CHECK(callback.block_frames == std::vector<std::uint32_t>{64, 64, 22});
    CHECK(callback.input_count == 1);
    CHECK(callback.inputs_silent);

    REQUIRE(rendered.size() == 2);
    for (std::size_t c = 0; c < rendered.size(); ++c) {
        REQUIRE(rendered[c].size() == 150);
        for (std::size_t n = 0; n < rendered[c].size(); ++n) {
            CHECK(rendered[c][n] == static_cast<float>(c * 1000 + n));
        }
    }
}

TEST_CASE("Offline rendering of no frames still prepares and releases", "[engine][offline]")
{
    RecordingCallback callback;
    const auto rendered = evenflow::engine::render_offline(callback, AudioFormat{}, 0);

    CHECK(callback.events == std::vector<std::string>{"prepare", "release"});
    REQUIRE(rendered.size() == 2);
    CHECK(rendered[0].empty());
    CHECK(rendered[1].empty());
}

TEST_CASE("Samples a callback leaves unwritten come back as NaN", "[engine][offline]")
{
    LazyCallback callback;
    const auto rendered = evenflow::engine::render_offline(callback, AudioFormat{}, 1000);

    REQUIRE(rendered.size() == 2);
    for (const auto& channel : rendered) {
        REQUIRE(channel.size() == 1000);
        for (const float sample : channel) {
            CHECK(std::isnan(sample));
        }
    }
}

TEST_CASE("An offline renderer renders in steps, so a test can act between them",
          "[engine][offline]")
{
    RecordingCallback callback;
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 64};
    {
        evenflow::engine::OfflineRenderer renderer(callback, format);
        CHECK(callback.events == std::vector<std::string>{"prepare"});

        const auto first = renderer.render(100);
        const auto second = renderer.render(50);

        // Each step starts a new block, so whatever the test does between
        // steps reaches the callback at the first frame of the next step.
        CHECK(callback.block_frames == std::vector<std::uint32_t>{64, 36, 50});
        CHECK(renderer.frames_rendered() == 150);
        REQUIRE(first.size() == 2);
        REQUIRE(second.size() == 2);
        REQUIRE(first[1].size() == 100);
        REQUIRE(second[1].size() == 50);
        CHECK(first[1][99] == 1099.0f);
        CHECK(second[1][0] == 1100.0f);
        CHECK(callback.events.back() == "process");
    }
    // Destroying the renderer releases the callback.
    CHECK(callback.events.back() == "release");
}

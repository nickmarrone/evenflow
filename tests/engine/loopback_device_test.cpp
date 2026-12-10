// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/loopback_device.hpp>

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
using evenflow::engine::LoopbackDevice;

// Plays a unit impulse on output channel `impulse_channel` at device frame
// `impulse_at` and records every input channel, frame by frame.
class ImpulseProbe final : public AudioCallback {
public:
    explicit ImpulseProbe(std::size_t impulse_at, std::size_t impulse_channel = 0)
        : impulse_at_(impulse_at),
          impulse_channel_(impulse_channel)
    {
    }

    void prepare(const AudioFormat& format) override
    {
        events.push_back("prepare");
        captured.assign(format.input_channels, {});
        frame_ = 0;
    }

    void process(const AudioBlock& block) noexcept override
    {
        for (std::size_t c = 0; c < captured.size(); ++c) {
            captured[c].insert(captured[c].end(), block.inputs[c], block.inputs[c] + block.frames);
        }
        for (std::size_t c = 0; c < block.outputs.size(); ++c) {
            for (std::uint32_t n = 0; n < block.frames; ++n) {
                block.outputs[c][n] =
                    (c == impulse_channel_ && frame_ + n == impulse_at_) ? 1.0f : 0.0f;
            }
        }
        frame_ += block.frames;
    }

    void release() noexcept override { events.push_back("release"); }

    // Frames where input channel `c` is non-zero.
    [[nodiscard]] std::vector<std::size_t> hits(std::size_t c) const
    {
        std::vector<std::size_t> result;
        for (std::size_t n = 0; n < captured[c].size(); ++n) {
            if (captured[c][n] != 0.0f) {
                result.push_back(n);
            }
        }
        return result;
    }

    std::vector<std::string> events;
    std::vector<std::vector<float>> captured;

private:
    std::size_t impulse_at_;
    std::size_t impulse_channel_;
    std::size_t frame_ = 0;
};

// Writes nothing, and notes whether it saw NaN on input 0 in its second block.
class LazyCallback final : public AudioCallback {
public:
    void prepare(const AudioFormat&) override {}
    void process(const AudioBlock& block) noexcept override
    {
        if (calls_ == 0) {
            first_input_silent = block.inputs[0][0] == 0.0f;
        } else if (calls_ == 1) {
            second_input_nan = std::isnan(block.inputs[0][0]);
        }
        ++calls_;
    }
    void release() noexcept override {}

    bool first_input_silent = false;
    bool second_input_nan = false;

private:
    int calls_ = 0;
};

AudioFormat stereo_format(std::uint32_t block)
{
    return AudioFormat{.sample_rate = 48000.0,
                       .max_block_frames = block,
                       .input_channels = 2,
                       .output_channels = 2};
}

} // namespace

TEST_CASE("An impulse sent out comes back on the input at the expected sample",
          "[engine][TEST-2]")
{
    ImpulseProbe probe(10);
    LoopbackDevice device(probe, stereo_format(64));

    device.step(256);

    // Default latency is one block: the impulse written at frame 10 appears at 74.
    REQUIRE(device.latency_frames() == 64);
    REQUIRE(probe.hits(0) == std::vector<std::size_t>{74});
    REQUIRE(probe.captured[0][74] == 1.0f);
    REQUIRE(probe.hits(1).empty());
}

TEST_CASE("The loopback latency is exact for any block size and latency",
          "[engine][TEST-2]")
{
    const std::uint32_t blocks[] = {1, 7, 64, 512};
    const std::uint32_t extra_latencies[] = {0, 1, 100, 1000};
    for (const auto block : blocks) {
        for (const auto extra : extra_latencies) {
            const std::uint32_t latency = block + extra;
            DYNAMIC_SECTION("block " << block << ", latency " << latency)
            {
                const std::size_t sent_at = 33;
                ImpulseProbe probe(sent_at);
                LoopbackDevice device(probe, stereo_format(block), latency);
                device.step(sent_at + latency + 2000);
                REQUIRE(probe.hits(0) == std::vector<std::size_t>{sent_at + latency});
            }
        }
    }
}

TEST_CASE("Frames before the first output read as silence", "[engine][TEST-2]")
{
    ImpulseProbe probe(1000000);
    LoopbackDevice device(probe, stereo_format(32), 100);
    device.step(300);
    for (const auto& channel : probe.captured) {
        REQUIRE(channel.size() == 300);
        for (const float sample : channel) {
            REQUIRE(sample == 0.0f);
        }
    }
}

TEST_CASE("Stepping in pieces gives the same result as one long step", "[engine][TEST-2]")
{
    ImpulseProbe whole(40);
    LoopbackDevice whole_device(whole, stereo_format(16), 50);
    whole_device.step(200);

    ImpulseProbe pieces(40);
    LoopbackDevice pieces_device(pieces, stereo_format(16), 50);
    for (const std::size_t piece : std::vector<std::size_t>{1, 17, 3, 100, 79}) {
        pieces_device.step(piece);
    }

    REQUIRE(pieces_device.frames_run() == 200);
    REQUIRE(pieces.captured == whole.captured);
    REQUIRE(whole.hits(0) == std::vector<std::size_t>{90});
}

TEST_CASE("Each output channel loops back to the input channel with the same number",
          "[engine][TEST-2]")
{
    ImpulseProbe probe(5, 1);
    LoopbackDevice device(probe, stereo_format(8));
    device.step(64);
    REQUIRE(probe.hits(1) == std::vector<std::size_t>{13});
    REQUIRE(probe.hits(0).empty());
}

TEST_CASE("Unmatched channels are silent or dropped", "[engine][TEST-2]")
{
    SECTION("more inputs than outputs")
    {
        ImpulseProbe probe(2);
        LoopbackDevice device(probe, AudioFormat{.max_block_frames = 4, .input_channels = 3,
                                                 .output_channels = 1});
        device.step(32);
        REQUIRE(probe.hits(0) == std::vector<std::size_t>{6});
        REQUIRE(probe.hits(1).empty());
        REQUIRE(probe.hits(2).empty());
    }
    SECTION("more outputs than inputs")
    {
        ImpulseProbe probe(2, 1);
        LoopbackDevice device(probe, AudioFormat{.max_block_frames = 4, .input_channels = 1,
                                                 .output_channels = 2});
        device.step(32);
        REQUIRE(probe.hits(0).empty());
    }
}

TEST_CASE("A latency below one block is raised to one block", "[engine][TEST-2]")
{
    ImpulseProbe probe(0);
    LoopbackDevice device(probe, stereo_format(32), 5);
    REQUIRE(device.latency_frames() == 32);
    device.step(100);
    REQUIRE(probe.hits(0) == std::vector<std::size_t>{32});
}

TEST_CASE("Samples the callback fails to write loop back as NaN", "[engine][TEST-2]")
{
    LazyCallback lazy;
    LoopbackDevice device(lazy, stereo_format(8));
    device.step(16);
    REQUIRE(lazy.first_input_silent); // block 0 reads the silent start
    REQUIRE(lazy.second_input_nan);   // block 1 reads block 0's unwritten output
}

TEST_CASE("The device prepares and releases the callback once each", "[engine][TEST-2]")
{
    ImpulseProbe probe(0);
    {
        LoopbackDevice device(probe, stereo_format(16));
        REQUIRE_FALSE(device.started());
        REQUIRE(probe.events.empty());
        device.step(10);
        device.step(10);
        REQUIRE(device.started());
        REQUIRE(probe.events == std::vector<std::string>{"prepare"});
        device.stop();
        device.stop();
        REQUIRE(probe.events == std::vector<std::string>{"prepare", "release"});

        // A restart begins from silence.
        device.step(40);
        REQUIRE(probe.hits(0) == std::vector<std::size_t>{16});
    }
    REQUIRE(probe.events ==
            std::vector<std::string>{"prepare", "release", "prepare", "release"});
}

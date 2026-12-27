// SPDX-License-Identifier: AGPL-3.0-or-later

// How long a sound takes out of the device and back in: what is told of it (LAT-6), and
// measuring it (LAT-7) with a loopback that hides some of its latency (TEST-18).

#include "../support/device.hpp"

#include <evenflow/app/round_trip.hpp>
#include <evenflow/app/round_trip_flow.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/round_trip_test.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::AudioBlock;
using evenflow::engine::AudioCallback;
using evenflow::engine::AudioFormat;
using evenflow::engine::CvOutput;
using evenflow::engine::Engine;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::RoundTripTest;
using Catch::Approx;
using evenflow::test::set_cv_outputs;

namespace {

using Step = RoundTripFlow::Step;

// The engine on a loopback of four channels, with something in between: `change` alters
// what comes in, after `sent` has kept what went out.
class Bench final : public AudioCallback {
public:
    Bench(std::uint32_t buffer, const LoopbackDevice::Latency& latency)
        : device_(*this,
                  AudioFormat{.sample_rate = 48000.0,
                              .max_block_frames = buffer,
                              .input_channels = 4,
                              .output_channels = 4},
                  latency),
          buffer_(buffer)
    {
        device_.start();
        flow = std::make_unique<RoundTripFlow>(engine, [this](std::uint32_t) {
            return std::optional(RoundTrip{.sample_rate = 48000.0,
                                           .buffer_frames = buffer_,
                                           .output_frames = device_.output_latency_frames(),
                                           .input_frames = device_.input_latency_frames()});
        });
    }
    ~Bench() override { device_.stop(); }
    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;
    Bench(Bench&&) = delete;
    Bench& operator=(Bench&&) = delete;

    void prepare(const AudioFormat& format) override
    {
        engine.prepare(format);
        inputs_.assign(format.input_channels, std::vector<float>(format.max_block_frames));
        sent.assign(format.output_channels, {});
    }
    void release() noexcept override { engine.release(); }
    void process(const AudioBlock& block) noexcept override
    {
        std::vector<const float*> pointers;
        for (std::size_t c = 0; c < inputs_.size(); ++c) {
            for (std::uint32_t n = 0; n < block.frames; ++n) {
                inputs_[c][n] = change ? change(c, block.inputs[c][n]) : block.inputs[c][n];
            }
            pointers.push_back(inputs_[c].data());
        }
        AudioBlock changed = block;
        changed.inputs = pointers;
        engine.process(changed);
        for (std::size_t c = 0; c < sent.size(); ++c) {
            sent[c].insert(sent[c].end(), block.outputs[c], block.outputs[c] + block.frames);
        }
    }

    void step(double seconds)
    {
        device_.step(static_cast<std::size_t>(seconds * 48000.0));
        flow->poll();
    }
    // Until it is no longer listening.
    void finish()
    {
        for (int n = 0; n < 200 && flow->step() == Step::listening; ++n) {
            step(0.1);
        }
    }

    Engine engine;
    std::unique_ptr<RoundTripFlow> flow;
    std::function<float(std::size_t channel, float sample)> change;
    std::vector<std::vector<float>> sent; // on each output

private:
    LoopbackDevice device_;
    std::uint32_t buffer_;
    std::vector<std::vector<float>> inputs_;
};

} // namespace

TEST_CASE("The latency a device hides is found to the sample", "[app][engine][LAT-7][TEST-18]")
{
    const std::uint32_t buffer = GENERATE(16U, 128U, 441U, 4096U);
    CAPTURE(buffer);
    Bench bench(buffer, {.input = buffer + 24, .output = 2 * buffer + 5, .hidden = 33});
    // As a cable and an input do: fainter, the other way up, a little noise, and an offset.
    std::minstd_rand random(7);
    std::uniform_real_distribution<float> noise(-0.001F, 0.001F);
    bench.change = [&](std::size_t, float sample) { return 0.005F - 0.3F * sample + noise(random); };

    bench.flow->begin(2, 2);
    CHECK(bench.flow->step() == Step::listening);
    CHECK(bench.flow->number() == 1);
    bench.finish();
    REQUIRE(bench.flow->step() == Step::found);
    CHECK(bench.flow->measured_frames() == 3 * buffer + 62);
    CHECK(bench.flow->told().device_frames() == 3 * buffer + 29);
    CHECK(bench.flow->difference_frames() == 33);
    CHECK(bench.flow->correction_ms() == Approx(33.0 / 48.0));

    // On that output alone, at -12 dBFS, three times.
    CHECK(std::ranges::max(bench.sent[2]) == Approx(0.2512F).margin(0.0001));
    CHECK(std::ranges::min(bench.sent[2]) == Approx(-0.2512F).margin(0.0001));
    CHECK(std::ranges::count_if(bench.sent[2], [](float each) { return each != 0.0F; }) == 3 * 2047);
    for (const std::size_t other : {0U, 1U, 3U}) {
        CHECK(std::ranges::all_of(bench.sent[other], [](float each) { return each == 0.0F; }));
    }
}

TEST_CASE("Without a cable, or with noise on the input, nothing is measured", "[app][engine][LAT-7]")
{
    Bench bench(256, {.input = 256, .output = 256, .hidden = 40});
    SECTION("no cable")
    {
        bench.change = [](std::size_t, float) { return 0.0F; };
        bench.flow->begin(0, 0);
        bench.finish();
        CHECK(bench.flow->step() == Step::nothing);
    }
    SECTION("another output is joined to it")
    {
        bench.flow->begin(0, 1);
        bench.finish();
        CHECK(bench.flow->step() == Step::nothing);
    }
    SECTION("only noise")
    {
        std::minstd_rand random(3);
        std::uniform_real_distribution<float> noise(-0.5F, 0.5F);
        bench.change = [&](std::size_t, float) { return noise(random); };
        bench.flow->begin(0, 0);
        bench.finish();
        CHECK(bench.flow->step() == Step::nothing);
    }
    SECTION("a hum and no cable")
    {
        double at = 0.0;
        bench.change = [&at](std::size_t channel, float) {
            at += channel == 0 ? 1.0 : 0.0;
            return static_cast<float>(0.4 * std::sin(at * 0.00654));
        };
        bench.flow->begin(0, 0);
        bench.finish();
        CHECK(bench.flow->step() == Step::nothing);
    }
    // It can be tried again.
    bench.change = {};
    bench.flow->begin(0, 0);
    bench.finish();
    CHECK(bench.flow->step() == Step::found);
    CHECK(bench.flow->difference_frames() == 40);
}

TEST_CASE("A sound that does not come back alike each time is not used", "[app][engine][LAT-7]")
{
    Bench bench(128, {.input = 128, .output = 128, .hidden = 0});
    // From the second sound on, two samples more.
    std::vector<float> late(3, 0.0F);
    std::size_t at = 0;
    bench.change = [&](std::size_t channel, float sample) {
        if (channel != 0) {
            return sample;
        }
        late[at++ % 3] = sample;
        return bench.flow->number() > 1 ? late[at % 3] : sample;
    };
    bench.flow->begin(0, 0);
    bench.finish();
    CHECK(bench.flow->step() == Step::differs);
}

TEST_CASE("The round trip is measured only while the transport is stopped, and not on CV",
          "[app][engine][LAT-7]")
{
    Bench bench(128, {.input = 128, .output = 128, .hidden = 9});
    SECTION("it does not begin while playing")
    {
        bench.engine.transport().play();
        bench.step(0.1);
        bench.flow->begin(0, 0);
        CHECK(bench.flow->step() == Step::refused);
    }
    SECTION("playing breaks it off")
    {
        bench.flow->begin(0, 0);
        bench.step(0.01);
        bench.engine.transport().play();
        bench.step(0.1);
        CHECK(bench.flow->step() == Step::stopped);
        const auto sounding = [](float each) { return each != 0.0F; };
        const auto before = std::ranges::count_if(bench.sent[0], sounding);
        bench.step(0.1);
        CHECK(std::ranges::count_if(bench.sent[0], sounding) == before);
    }
    SECTION("cancelling ends the sound")
    {
        bench.flow->begin(0, 0);
        bench.step(0.01);
        bench.flow->cancel();
        bench.step(0.1);
        CHECK(bench.flow->step() == Step::before);
        CHECK(std::ranges::count_if(bench.sent[0], [](float each) { return each != 0.0F; }) < 1000);
        // And another may begin.
        bench.flow->begin(0, 0);
        bench.finish();
        CHECK(bench.flow->difference_frames() == 9);
    }
    SECTION("a CV output")
    {
        set_cv_outputs(bench.engine, {CvOutput("Pitch", 3)});
        CHECK_FALSE(bench.engine.begin_round_trip_test(3, 0));
        CHECK(bench.engine.begin_round_trip_test(2, 0));
    }
    SECTION("channels the device does not have")
    {
        CHECK_FALSE(bench.engine.begin_round_trip_test(4, 0));
        CHECK_FALSE(bench.engine.begin_round_trip_test(0, 4));
    }
}

TEST_CASE("The round trip is what the device tells and the correction", "[app][LAT-6]")
{
    RoundTrip trip{.sample_rate = 48000.0,
                   .buffer_frames = 128,
                   .output_frames = 280,
                   .input_frames = 200};
    CHECK(trip.total_frames() == 480);
    CHECK(trip.corrected_input_frames() == 200);
    CHECK(round_trip_text(trip) == "10.0 ms, 480 samples");

    trip.correction = LatencyCorrection{
        .device = {}, .sample_rate = 48000.0, .buffer_frames = 128, .ms = 33.0 / 48.0};
    CHECK(trip.total_frames() == 513);
    CHECK(trip.corrected_input_frames() == 233);
    CHECK(round_trip_text(trip)
          == "10.7 ms, 513 samples. The device says 10.0 ms, and the correction adds 0.7 ms");

    trip.correction->ms = -1.0;
    trip.correction->buffer_frames = 256;
    CHECK(round_trip_text(trip)
          == "9.0 ms, 432 samples. The device says 10.0 ms, and the correction takes off 1.0 ms, "
             "as at 48000 Hz and 256 frames");

    trip.correction->ms = -100.0;
    CHECK(trip.total_frames() == 0);
    CHECK(frames_text(33, 48000.0, true) == "+0.7 ms, 33 samples");
    CHECK(frames_text(-1, 48000.0, true) == "-0.0 ms, 1 sample");
}

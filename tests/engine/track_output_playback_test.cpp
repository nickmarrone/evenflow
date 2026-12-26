// SPDX-License-Identifier: AGPL-3.0-or-later

// A track's output as the engine plays it (TRK-20, TRK-21, TRK-22): Main or its
// Group, a hardware output of the device, or its Sends only. What the Project keeps
// is in track_output_test.cpp; the latency of the ways out, in
// tests/plugins/send_latency_test.cpp.

#include "level_mix.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Approx;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_outputs;
using namespace evenflow::engine;
using namespace evenflow::test;

TEST_CASE("A track on a hardware output is heard there and not on Main",
          "[engine][TRK-20][TRK-21]")
{
    Mix mix;
    const TrackId first = mix.track(one);
    const TrackId second = mix.track(two);
    const TrackId third = mix.track(three);
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(1, 1, 1)}})));

    // Two tracks share the stereo output: they are summed there.
    mix.project.set_track_output(first, AudioOutput::to_hardware("Out 3/4"));
    mix.project.set_track_output(second, AudioOutput::to_hardware("Out 3/4"));
    CHECK(near(mix.settled(), levels({{0, ways(0, 0, 1)}, {2, ways(1, 1, 0)}})));

    // A mono output gets both sides at -6 dB: one is silent here.
    mix.project.set_track_output(second, AudioOutput::to_hardware("Out 5"));
    mix.project.set_track_pan(third, 0.0);
    mix.project.set_track_output(third, AudioOutput::to_hardware("Out 6"));
    const double centre = pan_gains(0.0).left;
    CHECK(near(mix.settled(),
               levels({{2, ways(1, 0, 0)}, {4, ways(0, 0.5, 0)}, {5, ways(0, 0, centre)}})));

    // Main's volume is Main's own.
    mix.project.set_main_volume(-12.0);
    CHECK(near(mix.settled(),
               levels({{2, ways(1, 0, 0)}, {4, ways(0, 0.5, 0)}, {5, ways(0, 0, centre)}})));
}

TEST_CASE("A hardware output that is also one of Main's sums the two",
          "[engine][TRK-20][TRK-21]")
{
    Mix mix;
    set_outputs(mix.engine, MainOutputs{}, {}, {{.name = "Out 2", .left = 1, .right = {}}});
    const TrackId first = mix.track(one);
    (void)mix.track(two);
    mix.project.set_track_pan(first, 1.0);
    mix.launch_all();
    mix.project.set_track_output(first, AudioOutput::to_hardware("Out 2"));
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 0)}, {1, ways(0.5, 0, 0)}})));
}

TEST_CASE("A Group or a track in it may go to a hardware output", "[engine][TRK-20][GRP-4]")
{
    Mix mix;
    const TrackId group = mix.group();
    const TrackId inside = mix.track(one, group);
    (void)mix.track(two, group);
    (void)mix.track(three);
    mix.launch_all();

    mix.project.set_track_output(group, AudioOutput::to_hardware("Out 3/4"));
    CHECK(near(mix.settled(), levels({{0, ways(0, 0, 1)}, {2, ways(1, 1, 0)}})));
    // A track in the Group with an output of its own passes the Group by.
    mix.project.set_track_output(inside, AudioOutput::to_hardware("Out 5"));
    CHECK(near(mix.settled(),
               levels({{0, ways(0, 0, 1)}, {2, ways(0, 1, 0)}, {4, ways(0.5, 0, 0)}})));
}

TEST_CASE("A track on its Sends only is heard through its Sends alone",
          "[engine][TRK-20][SEND-1]")
{
    Mix mix;
    const TrackId sending = mix.track(one);
    const TrackId silent = mix.track(two);
    (void)mix.track(three);
    const TrackId to = mix.add_return();
    mix.project.set_send_level(sending, to, 0.0);
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(2, 1, 1)}})));

    mix.project.set_track_output(sending, AudioOutput::sends_only());
    mix.project.set_track_output(silent, AudioOutput::sends_only());
    CHECK(near(mix.settled(), levels({{0, ways(1, 0, 1)}})));
    // A Return may send onwards only, too.
    mix.project.set_track_output(to, AudioOutput::to_hardware("Out 3/4"));
    CHECK(near(mix.settled(), levels({{0, ways(0, 0, 1)}, {2, ways(1, 0, 0)}})));
}

TEST_CASE("A track whose hardware output is missing is silent until it is back",
          "[engine][TRK-22]")
{
    Mix mix;
    const TrackId gone = mix.track(one);
    (void)mix.track(two);
    mix.project.set_track_output(gone, AudioOutput::to_hardware("Out 8"));
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 0)}})));

    std::vector<HardwareOutput> more = hardware;
    more.push_back({.name = "Out 8", .left = 7, .right = {}});
    set_outputs(mix.engine, MainOutputs{}, {}, more);
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 0)}, {7, ways(0.5, 0, 0)}})));
    // CV outputs keep the hardware outputs they are set without.
    set_cv_outputs(mix.engine, {});
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 0)}, {7, ways(0.5, 0, 0)}})));
    set_outputs(mix.engine, MainOutputs{}, {}, hardware);
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 0)}})));
}

TEST_CASE("Solo follows a track to its hardware output", "[engine][TRK-20][MIX-10]")
{
    Mix mix;
    const TrackId group = mix.group();
    const TrackId soloed = mix.track(one, group);
    (void)mix.track(two, group);
    const TrackId apart = mix.track(three);
    mix.project.set_track_output(soloed, AudioOutput::to_hardware("Out 3/4"));
    mix.launch_all();

    // Its Group is not on its way.
    mix.project.set_track_solo(soloed, true);
    CHECK(near(mix.settled(), levels({{2, ways(1, 0, 0)}})));
    mix.project.set_track_solo(soloed, false);
    mix.project.set_track_solo(apart, true);
    CHECK(near(mix.settled(), levels({{0, ways(0, 0, 1)}})));
    // A soloed Group is heard with every track in it, wherever each goes.
    mix.project.set_track_solo(apart, false);
    mix.project.set_track_solo(group, true);
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 0)}, {2, ways(1, 0, 0)}})));
    // A soloed Return its Group sends to brings the Group, but not a track that
    // leaves the Group's way.
    const TrackId to = mix.add_return();
    mix.project.set_send_level(group, to, 0.0);
    mix.project.set_track_solo(to, true);
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 0)}})));
}

TEST_CASE("A track fades from one output to the next", "[engine][TRK-20]")
{
    Mix mix;
    const TrackId moving = mix.track(one);
    mix.launch_all();
    std::vector<float> before(channel_count, 0.0f);
    before[0] = one;
    const auto change = [&](const AudioOutput& output) {
        mix.project.set_track_output(moving, output);
        mix.engine.update(mix.project);
        const auto after = mix.renderer.render(settled_after);
        for (std::uint32_t c = 0; c < channel_count; ++c) {
            INFO("channel " << c);
            CHECK(largest_step(after[c], before[c]) < 0.005f);
            before[c] = after[c].back();
        }
    };
    change(AudioOutput::to_hardware("Out 3/4"));
    CHECK(before[2] == Approx(static_cast<double>(one)));
    change(AudioOutput::to_hardware("Out 5"));
    change(AudioOutput::sends_only());
    change(AudioOutput{});
    CHECK(before[0] == Approx(static_cast<double>(one)));
}

TEST_CASE("The engine refuses hardware outputs that make no sense", "[engine][TRK-20][CV-1]")
{
    Engine engine;
    const auto refused = [&](std::vector<HardwareOutput> outputs,
                             std::vector<CvOutput> cv = {}) {
        CHECK_THROWS_AS(set_outputs(engine, MainOutputs{}, std::move(cv), std::move(outputs)),
                        std::invalid_argument);
    };
    refused({{.name = "", .left = 2, .right = {}}});
    const HardwareOutput out_3{.name = "Out 3", .left = 2, .right = {}};
    refused({out_3, {.name = "Out 3", .left = 3, .right = {}}});
    refused({out_3, {.name = "Out 3/4", .left = 3, .right = 2}});
    refused({{.name = "Out 3/3", .left = 2, .right = 2}});
    refused({out_3}, {CvOutput{"Pitch", 2}});
}

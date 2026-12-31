// SPDX-License-Identifier: AGPL-3.0-or-later

// The headphones (CUE-1 to CUE-3): what is cued, before its strip, and Main, on two outputs of
// their own. That both are in time (CUE-4) is in tests/plugins/send_latency_test.cpp.

#include "level_mix.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

constexpr MainOutputs headphones{.left = 6, .right = 7};

void set_cue(Engine& engine, std::optional<MainOutputs> cue)
{
    DeviceConnections device = engine.connections();
    device.cue = cue;
    engine.connect(std::move(device));
}

} // namespace

TEST_CASE("The headphones hear what is cued, before its volume and mute", "[engine][CUE-1][CUE-2]")
{
    Mix mix;
    set_cue(mix.engine, headphones);
    const TrackId group = mix.group();
    const TrackId inside = mix.track(one, group);
    const TrackId other = mix.track(two);
    const TrackId back = mix.add_return();
    mix.project.set_send_level(other, back, 0.0);
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(1, 2, 0)}})));

    // A track is heard on both sides, as its pan comes later.
    mix.engine.set_cued(inside, true);
    CHECK(mix.engine.is_cued(inside));
    CHECK(near(mix.settled(),
               levels({{0, ways(1, 2, 0)}, {6, ways(1, 0, 0)}, {7, ways(1, 0, 0)}})));
    mix.project.set_track_volume(inside, MixerStrip::min_volume_db);
    CHECK(near(mix.settled(),
               levels({{0, ways(0, 2, 0)}, {6, ways(1, 0, 0)}, {7, ways(1, 0, 0)}})));
    mix.project.set_track_volume(inside, 0.0);
    mix.project.set_track_mute(inside, true);
    CHECK(near(mix.settled(),
               levels({{0, ways(0, 2, 0)}, {6, ways(1, 0, 0)}, {7, ways(1, 0, 0)}})));
    mix.project.set_track_mute(inside, false);

    // A Group, with what its tracks' pans make of them, and a Return.
    mix.engine.set_cued(inside, false);
    mix.engine.set_cued(group, true);
    mix.project.set_track_mute(group, true);
    CHECK(near(mix.settled(), levels({{0, ways(0, 2, 0)}, {6, ways(1, 0, 0)}})));
    mix.engine.set_cued(group, false);
    mix.engine.set_cued(back, true);
    CHECK(near(mix.settled(), levels({{0, ways(0, 2, 0)}, {6, ways(0, 1, 0)}})));

    // What is soloed leaves the headphones alone.
    mix.engine.set_cued(back, false);
    mix.engine.set_cued(other, true);
    mix.project.set_track_mute(group, false);
    mix.project.set_track_solo(inside, true);
    CHECK(near(mix.settled(),
               levels({{0, ways(1, 0, 0)}, {6, ways(0, 1, 0)}, {7, ways(0, 1, 0)}})));

    // It ends with the track, and is no part of the Project.
    mix.project.remove_track(other);
    CHECK(near(mix.settled(), levels({{0, ways(1, 0, 0)}})));
    CHECK_FALSE(mix.engine.is_cued(other));
}

TEST_CASE("Main is the same bit for bit, whatever is cued", "[engine][CUE-2]")
{
    const auto played = [](bool with_cue) {
        Mix mix;
        set_cue(mix.engine, with_cue ? std::optional(headphones) : std::nullopt);
        const TrackId first = mix.track(one);
        const TrackId second = mix.track(two, mix.group());
        mix.project.set_track_pan(first, 0.3);
        mix.project.set_track_volume(second, -5.0);
        mix.launch_all();
        auto all = mix.renderer.render(500);
        mix.engine.set_cued(first, with_cue);
        mix.engine.set_cued(second, with_cue);
        const auto more = mix.renderer.render(5'000);
        for (std::size_t channel = 0; channel < 2; ++channel) {
            all[channel].insert(all[channel].end(), more[channel].begin(), more[channel].end());
        }
        if (with_cue) {
            CHECK(more[6].back() != 0.0f);
        }
        all.resize(2);
        return all;
    };
    CHECK(played(true) == played(false));
}

TEST_CASE("The headphones go from what is cued to Main, at a volume of their own",
          "[engine][CUE-3]")
{
    Mix mix;
    set_cue(mix.engine, headphones);
    const TrackId first = mix.track(one);
    (void)mix.track(two);
    mix.engine.update(mix.project);
    mix.engine.set_cued(first, true);
    mix.launch_all();
    CueOutput& cue = mix.engine.cue_output();
    CHECK(cue.mix() == 0.0);
    CHECK(cue.volume_db() == 0.0);

    cue.set_mix(1.0);
    CHECK(near(mix.settled(), levels({{0, ways(1, 1, 0)}, {6, ways(1, 1, 0)}})));
    // Main after its volume.
    mix.project.set_main_volume(-20.0);
    CHECK(near(mix.settled(), levels({{0, ways(0.1, 0.1, 0)}, {6, ways(0.1, 0.1, 0)}})));
    mix.project.set_main_volume(0.0);
    cue.set_mix(0.25);
    CHECK(near(mix.settled(),
               levels({{0, ways(1, 1, 0)}, {6, ways(1, 0.25, 0)}, {7, ways(0.75, 0, 0)}})));
    cue.set_mix(0.0);
    cue.set_volume_db(-20.0);
    CHECK(near(mix.settled(),
               levels({{0, ways(1, 1, 0)}, {6, ways(0.1, 0, 0)}, {7, ways(0.1, 0, 0)}})));

    cue.set_mix(3.0);
    CHECK(cue.mix() == 1.0);
    cue.set_volume_db(100.0);
    CHECK(cue.volume_db() == MixerStrip::max_volume_db);
    cue.set_volume_db(std::nan(""));
    CHECK(cue.volume_db() == MixerStrip::max_volume_db);
}

TEST_CASE("Cueing makes no click", "[engine][CUE-2]")
{
    Mix mix;
    set_cue(mix.engine, headphones);
    const TrackId track = mix.track(one);
    mix.launch_all();
    std::vector<float> heard;
    const auto play = [&] {
        const auto more = mix.renderer.render(settled_after);
        heard.insert(heard.end(), more[6].begin(), more[6].end());
    };
    play();
    mix.engine.set_cued(track, true);
    play();
    mix.project.rename_track(track, "New"); // a new graph goes on with it
    mix.engine.update(mix.project);
    play();
    mix.engine.set_cued(track, false);
    play();
    CHECK(heard[2 * settled_after] == Approx(one));
    CHECK(heard.back() == 0.0f);
    double step = 0.0;
    for (std::size_t n = 1; n < heard.size(); ++n) {
        step = std::max(step, static_cast<double>(std::abs(heard[n] - heard[n - 1])));
    }
    CHECK(step < 0.002);
}

TEST_CASE("The metronome may go to the headphones instead of Main", "[engine][CUE-3][TR-7]")
{
    Mix mix;
    set_cue(mix.engine, headphones);
    mix.engine.update(mix.project);
    mix.engine.metronome().set_enabled(true);
    mix.engine.metronome().set_output(Metronome::cue_output);
    REQUIRE(mix.engine.transport().play());
    const auto clicks = [&](std::size_t channel) {
        const auto played = mix.renderer.render(24'000);
        return std::ranges::any_of(played[channel], [](float each) { return each != 0.0f; });
    };
    CHECK(clicks(6));
    CHECK_FALSE(clicks(0));
    // Not Main's, so the mix leaves it where it is.
    mix.engine.cue_output().set_mix(1.0);
    CHECK(clicks(7));
    // With no headphones it is not lost.
    set_cue(mix.engine, {});
    CHECK(clicks(0));
    CHECK_FALSE(clicks(6));
}

TEST_CASE("The cue output is not Main's, nor for CV", "[engine][CUE-1]")
{
    Mix mix;
    CHECK_THROWS_AS(set_cue(mix.engine, MainOutputs{1, 2}), std::invalid_argument);
    CHECK_THROWS_AS(set_cue(mix.engine, MainOutputs{4, 4}), std::invalid_argument);
    set_cue(mix.engine, headphones);
    CHECK_THROWS_AS(set_cv_outputs(mix.engine, {{"CV", 7}}),
                    std::invalid_argument);
    CHECK(mix.engine.connections().cue == headphones);
}

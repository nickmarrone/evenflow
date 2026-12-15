// SPDX-License-Identifier: AGPL-3.0-or-later

// Solo as the engine plays it, with Groups and Returns (MIX-10, MIX-11, MIX-13):
// which ways through the mixer stay open while something is soloed. What a Solo
// button does to the other tracks is in mixer_test.cpp.

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
// Long enough for any ramp or fade to have finished.
constexpr std::size_t settled_after = 2880; // 60 ms

// Every strip here is panned hard left, where its gain is exactly 1. So a track that
// plays the same level all along adds that level to Main's left side once for each
// way it is heard on. These three make a sum that tells how many ways for each.
constexpr float one = 1.0f / 8;
constexpr float two = 1.0f / 64;
constexpr float three = 1.0f / 512;
constexpr double ways(int of_one, int of_two, int of_three)
{
    return of_one / 8.0 + of_two / 64.0 + of_three / 512.0;
}

// A Project whose Audio Tracks each play one level, and an engine playing it.
struct Mix {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    std::map<TrackId, ClipId> clips;

    Mix() { project.set_launch_quantization(LaunchQuantization::none()); }

    TrackId track(float level, std::optional<TrackId> group = {})
    {
        const std::string name = "clip" + std::to_string(clips.size());
        const TrackId id = project.add_audio_track(name);
        const auto file = sources.write(
            name + ".wav", float_wav_file(48000, {std::vector<float>(96000, level)}));
        clips[id] = project.import_audio_clip(id, 0, file).id;
        project.set_track_group(id, group);
        project.set_track_pan(id, -1.0);
        return id;
    }
    TrackId group(std::optional<TrackId> parent = {})
    {
        const TrackId id = project.add_group("Group");
        project.set_track_group(id, parent);
        project.set_track_pan(id, -1.0);
        return id;
    }
    TrackId add_return()
    {
        const TrackId id = project.add_return("Return");
        project.set_track_pan(id, -1.0);
        return id;
    }
    void send(TrackId from, TrackId to, double level_db = 0.0)
    {
        project.set_send_level(from, to, level_db);
    }
    void launch_all()
    {
        engine.update(project);
        for (const auto& [track, clip] : clips) {
            REQUIRE(engine.launch_clip(track, clip));
        }
        (void)renderer.render(settled_after);
    }
    // What Main's left side settles at, with no other track soloed than these.
    double with_solo(std::initializer_list<TrackId> soloed)
    {
        for (const Track& track : project.tracks()) {
            project.set_track_solo(track.id, false);
        }
        for (const TrackId track : soloed) {
            project.set_track_solo(track, true, false);
        }
        return settled();
    }
    double settled()
    {
        engine.update_mixer(project);
        (void)renderer.render(settled_after);
        return static_cast<double>(renderer.render(64)[0].back());
    }
};

// The largest step between two samples in a row, the first after `before`.
float largest_step(const std::vector<float>& samples, float before)
{
    float largest = 0.0f;
    for (const float sample : samples) {
        largest = std::max(largest, std::abs(sample - before));
        before = sample;
    }
    return largest;
}

} // namespace

TEST_CASE("A soloed track is heard on every way it has to Main, and alone on it",
          "[engine][MIX-10][MIX-11]")
{
    Mix mix;
    const TrackId outer = mix.group();
    const TrackId inner = mix.group(outer);
    const TrackId soloed = mix.track(one, inner);
    const TrackId beside = mix.track(two, inner);
    const TrackId apart = mix.track(three);
    const TrackId first = mix.add_return();
    const TrackId second = mix.add_return();
    const TrackId other = mix.add_return();
    const bool pre_fader = GENERATE(false, true);
    CAPTURE(pre_fader);
    for (const TrackId track : {soloed, beside, apart}) {
        mix.send(track, first);
        mix.project.set_send_pre_fader(track, first, pre_fader);
    }
    mix.send(first, second);
    mix.send(outer, second);
    mix.send(apart, other);
    mix.launch_all();

    // Through the Groups, `first`, and `second` from both `first` and `outer`.
    CHECK(mix.with_solo({}) == ways(4, 4, 4));
    CHECK(mix.with_solo({soloed}) == ways(4, 0, 0));
    CHECK(mix.with_solo({apart}) == ways(0, 0, 4));
    CHECK(mix.with_solo({soloed, apart}) == ways(4, 0, 4));
    // Mute wins, on the track and on its way.
    mix.project.set_track_mute(first, true);
    CHECK(mix.with_solo({soloed}) == ways(2, 0, 0));
    mix.project.set_track_mute(soloed, true);
    CHECK(mix.with_solo({soloed}) == 0.0);
    mix.project.set_track_mute(soloed, false);
    mix.project.set_track_mute(first, false);
    // An edit that makes a new graph changes nothing about it.
    mix.project.add_group("Another");
    mix.engine.update(mix.project);
    CHECK(mix.with_solo({soloed}) == ways(4, 0, 0));
}

TEST_CASE("A soloed Group is heard with every track in it, and what they send",
          "[engine][MIX-10][MIX-11]")
{
    Mix mix;
    const TrackId outer = mix.group();
    const TrackId inner = mix.group(outer);
    const TrackId deep = mix.track(one, inner);
    const TrackId within = mix.track(two, outer);
    const TrackId apart = mix.track(three);
    const TrackId to = mix.add_return();
    for (const TrackId track : {deep, within, apart}) {
        mix.send(track, to);
    }
    mix.launch_all();

    CHECK(mix.with_solo({outer}) == ways(2, 2, 0));
    CHECK(mix.with_solo({inner}) == ways(2, 0, 0));
}

TEST_CASE("A soloed Return is heard with what is sent to it, and only that way",
          "[engine][MIX-10][MIX-11]")
{
    Mix mix;
    const TrackId group = mix.group();
    const TrackId grouped = mix.track(one, group);
    const TrackId sends = mix.track(two);
    const TrackId apart = mix.track(three);
    const TrackId before = mix.add_return();
    const TrackId soloed = mix.add_return();
    const TrackId after = mix.add_return();
    const bool pre_fader = GENERATE(false, true);
    CAPTURE(pre_fader);
    mix.launch_all();

    SECTION("from a track, though all send to what it sends to")
    {
        mix.send(sends, soloed);
        mix.project.set_send_pre_fader(sends, soloed, pre_fader);
        mix.send(soloed, after);
        for (const TrackId track : {grouped, sends, apart}) {
            mix.send(track, after);
        }
        mix.engine.update(mix.project);
        // By itself, and through `after`.
        CHECK(mix.with_solo({soloed}) == ways(0, 2, 0));
        CHECK(mix.with_solo({after}) == ways(1, 2, 1));
    }
    SECTION("from a Group, with what that holds")
    {
        mix.send(group, soloed);
        mix.project.set_send_pre_fader(group, soloed, pre_fader);
        mix.engine.update(mix.project);
        CHECK(mix.with_solo({soloed}) == ways(1, 0, 0));
    }
    SECTION("from another Return, with what is sent there")
    {
        mix.send(sends, before);
        mix.send(apart, after);
        mix.send(before, soloed);
        mix.project.set_send_pre_fader(before, soloed, pre_fader);
        mix.engine.update(mix.project);
        CHECK(mix.with_solo({soloed}) == ways(0, 1, 0));
    }
    SECTION("beside a soloed track, which is heard on all its ways")
    {
        mix.send(sends, soloed);
        mix.send(apart, soloed);
        mix.engine.update(mix.project);
        CHECK(mix.with_solo({soloed, apart}) == ways(0, 1, 2));
    }
    SECTION("from a Group that a soloed track is in, with that track only")
    {
        const TrackId beside = mix.track(two, group);
        mix.send(group, soloed);
        mix.engine.update(mix.project);
        REQUIRE(mix.engine.launch_clip(beside, mix.clips.at(beside)));
        CHECK(mix.with_solo({grouped, soloed}) == ways(2, 0, 0));
        CHECK(mix.with_solo({soloed}) == ways(1, 1, 0));
    }
}

TEST_CASE("Solo follows a loop of Sends all the way round", "[engine][MIX-10][SEND-6]")
{
    Mix mix;
    const TrackId sends = mix.track(one);
    const TrackId apart = mix.track(two);
    const TrackId first = mix.add_return();
    const TrackId second = mix.add_return();
    mix.send(sends, first);
    mix.send(apart, second);
    mix.send(first, second, -12.0);
    mix.send(second, first, -12.0);
    mix.launch_all();

    const double level = static_cast<double>(one);
    const double back = db_to_gain(-12.0);
    const double rounds = 1.0 / (1.0 - back * back);
    // Soloed, a track is heard by itself and from both Returns, however often round.
    CHECK(mix.with_solo({sends}) == Approx(level * (1.0 + rounds * (1.0 + back))));
    // The soloed Return is heard with what comes to it from the other one, and that
    // one, where it goes on to, with what comes from the soloed one only.
    CHECK(mix.with_solo({first}) == Approx(level * rounds * (1.0 + back)));
}

TEST_CASE("Solo follows Sends from Return to Return, in whatever order these are",
          "[engine][MIX-10][SEND-6]")
{
    Mix mix;
    const TrackId sends = mix.track(one);
    const TrackId apart = mix.track(two);
    std::vector<TrackId> way{mix.add_return(), mix.add_return(), mix.add_return(),
                             mix.add_return()};
    if (GENERATE(false, true)) {
        std::ranges::reverse(way);
    }
    mix.send(sends, way[0]);
    mix.send(way[0], way[1]);
    mix.send(way[1], way[2]);
    mix.send(way[2], way[3]);
    mix.launch_all();

    CHECK(mix.with_solo({sends}) == ways(5, 0, 0));
    CHECK(mix.with_solo({way[1]}) == ways(3, 0, 0));
    CHECK(mix.with_solo({way[3]}) == ways(1, 0, 0));
    CHECK(mix.with_solo({apart}) == ways(0, 1, 0));
}

TEST_CASE("A solo-safe Return is not silenced by another track's solo", "[engine][MIX-13]")
{
    // A Return that sends all it puts out back to itself goes on with what it got
    // after nothing more comes, as a long echo does.
    Mix mix;
    const TrackId sends = mix.track(one);
    const TrackId apart = mix.track(two);
    const TrackId echo = mix.add_return();
    const TrackId after = mix.add_return();
    mix.send(sends, echo, -40.0);
    mix.send(echo, echo);
    mix.send(echo, after);
    mix.launch_all();
    mix.project.set_track_mute(sends, true);
    const double before = mix.with_solo({}) - static_cast<double>(two);
    const double held = before / 2.0; // it is heard from `after`, too
    REQUIRE(held > 0.01);

    SECTION("with the setting")
    {
        mix.project.set_solo_safe(echo, true);
        // What it sends on to is silent, unless that is solo safe as well.
        CHECK(mix.with_solo({apart}) == Approx(static_cast<double>(two) + held));
        mix.project.set_solo_safe(after, true);
        CHECK(mix.with_solo({apart}) == Approx(static_cast<double>(two) + 2.0 * held));
        // A track that is silent sends nothing to it (SEND-5).
        mix.project.set_track_mute(sends, false);
        CHECK(mix.with_solo({apart}) == Approx(static_cast<double>(two) + 2.0 * held));
        // Its own mute still silences it.
        mix.project.set_track_mute(echo, true);
        CHECK(mix.with_solo({apart}) == Approx(static_cast<double>(two)));
    }
    SECTION("without it")
    {
        CHECK(mix.with_solo({apart}) == static_cast<double>(two));
    }
}

TEST_CASE("Changing what is soloed while it plays makes no click", "[engine][MIX-10][RT-2]")
{
    Mix mix;
    const TrackId group = mix.group();
    const TrackId grouped = mix.track(0.05f, group);
    const TrackId beside = mix.track(0.04f, group);
    const TrackId apart = mix.track(0.03f);
    const TrackId first = mix.add_return();
    const TrackId second = mix.add_return();
    for (const TrackId track : {grouped, beside, apart}) {
        mix.send(track, first);
    }
    mix.send(group, second);
    mix.send(first, second);
    mix.send(second, first, -20.0);
    mix.launch_all();
    float before = mix.renderer.render(settled_after)[0].back();

    const bool edited = GENERATE(false, true);
    CAPTURE(edited);
    const auto change = [&](const char* what, auto&& edit) {
        INFO(what);
        edit();
        if (edited) {
            mix.project.add_audio_track("Another");
            mix.engine.update(mix.project);
        } else {
            mix.engine.update_mixer(mix.project);
        }
        // In the middle of one ramp comes the next, too.
        for (const std::size_t frames : {std::size_t{100}, settled_after}) {
            const std::vector<float> after = mix.renderer.render(frames)[0];
            CHECK(largest_step(after, before) < 0.005f);
            before = after.back();
        }
        return before;
    };
    const float all = before;
    for (const TrackId soloed : {grouped, group, first, second, apart}) {
        CHECK(change("solo", [&] { mix.project.set_track_solo(soloed, true); })
              != Approx(static_cast<double>(all)));
    }
    (void)change("solo safe", [&] { mix.project.set_solo_safe(first, true); });
    (void)change("both", [&] { mix.project.set_track_solo(second, true, false); });
    (void)change("one", [&] { mix.project.set_track_solo(apart, false); });
    CHECK(change("none", [&] { mix.project.set_track_solo(second, false); })
          == Approx(static_cast<double>(all)));
}

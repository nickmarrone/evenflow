// SPDX-License-Identifier: AGPL-3.0-or-later

// An Audio Track's input as the engine plays it (TRK-23, TRK-24, TRK-25): another
// track at a tap point, and the tracks whose output it is. What the Project keeps is
// in track_input_test.cpp; the latency, and an Instrument's tap points, in
// tests/plugins/track_input_latency_test.cpp.

#include "level_mix.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

// What a track with add_half() and set_half_volume() turns a level into.
constexpr double after_effects = 0.5;
constexpr double after_strip = 0.25;
const double half_db = gain_to_db(0.5);

// An effect that halves the sound.
void add_half(Project& project, TrackId track)
{
    EffectDevice utility = EffectDevice::of(EffectKind::utility);
    utility.values[UtilitySetting::gain] = half_db;
    (void)project.add_device(track, utility);
}

// A track that takes `from` in, and puts it on an output of its own.
TrackId add_taker(Mix& mix, std::optional<TrackId> from, TapPoint tap = TapPoint::after_effects)
{
    const TrackId taker = mix.project.add_audio_track("Taker");
    mix.project.set_track_pan(taker, -1.0);
    mix.project.set_track_output(taker, AudioOutput::to_hardware("Out 3/4"));
    mix.project.set_track_input(taker, from, tap);
    return taker;
}

} // namespace

TEST_CASE("A track whose output is an Audio Track joins that track's clip",
          "[engine][TRK-20][TRK-23]")
{
    Mix mix;
    // One comes before it in the Project, and one after it.
    const TrackId before = mix.track(one);
    const TrackId into = mix.track(two);
    const TrackId after = mix.track(three);
    mix.project.set_track_output(before, AudioOutput::to_track(into));
    mix.project.set_track_output(after, AudioOutput::to_track(into));
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(1, 1, 1)}})));

    // They run through its chain and its strip, and go where it goes.
    add_half(mix.project, into);
    mix.project.set_track_output(into, AudioOutput::to_hardware("Out 3/4"));
    CHECK(near(mix.settled(), levels({{2, ways(0.5, 0.5, 0.5)}})));
    mix.project.set_track_mute(into, true);
    CHECK(near(mix.settled(), levels({})));
    // What they send on is what comes after their own strip.
    mix.project.set_track_mute(into, false);
    mix.project.set_track_volume(before, half_db);
    mix.project.set_track_mute(after, true);
    CHECK(near(mix.settled(), levels({{2, ways(0.25, 0.5, 0)}})));
}

TEST_CASE("Each tap point gives an input its signal, and changes nothing for the track",
          "[engine][TRK-23][TRK-24]")
{
    Mix mix;
    const TrackId source = mix.track(one);
    add_half(mix.project, source);
    mix.project.set_track_volume(source, half_db);
    const TrackId taker = add_taker(mix, source);
    mix.launch_all();
    const auto heard = [&](TapPoint tap) {
        mix.project.set_track_input(taker, source, tap);
        return mix.settled();
    };
    const auto expected = [](double part) {
        return levels({{0, ways(after_strip, 0, 0)}, {2, ways(part, 0, 0)}});
    };
    CHECK(near(heard(TapPoint::before_effects), expected(1.0)));
    CHECK(near(heard(TapPoint::after_effects), expected(after_effects)));
    CHECK(near(heard(TapPoint::after_strip), expected(after_strip)));

    // A mute is the strip's: what is taken before it goes on.
    mix.project.set_track_mute(source, true);
    CHECK(near(heard(TapPoint::before_effects), levels({{2, ways(1, 0, 0)}})));
    CHECK(near(heard(TapPoint::after_effects), levels({{2, ways(after_effects, 0, 0)}})));
    CHECK(near(heard(TapPoint::after_strip), levels({})));
}

TEST_CASE("A Group and a Return can be taken in at every tap point", "[engine][TRK-24]")
{
    Mix mix;
    const bool is_group = GENERATE(true, false);
    CAPTURE(is_group);
    const TrackId sum = is_group ? mix.group() : mix.add_return();
    const TrackId inside = mix.track(one, is_group ? std::optional(sum) : std::nullopt);
    if (!is_group) {
        mix.project.set_send_level(inside, sum, 0.0);
        mix.project.set_track_output(inside, AudioOutput::sends_only());
    }
    add_half(mix.project, sum);
    mix.project.set_track_volume(sum, half_db);
    const TrackId taker = add_taker(mix, sum);
    mix.launch_all();
    const auto heard = [&](TapPoint tap) {
        mix.project.set_track_input(taker, sum, tap);
        return mix.settled()[2];
    };
    CHECK(heard(TapPoint::before_effects) == Approx(ways(1, 0, 0)));
    CHECK(heard(TapPoint::after_effects) == Approx(ways(after_effects, 0, 0)));
    CHECK(heard(TapPoint::after_strip) == Approx(ways(after_strip, 0, 0)));
}

TEST_CASE("A track that has an input may be taken in itself, with all that it holds",
          "[engine][TRK-23][TRK-24]")
{
    Mix mix;
    const TrackId first = mix.track(one);
    const TrackId second = mix.track(two);
    const TrackId sent = mix.track(three);
    mix.project.set_track_output(sent, AudioOutput::to_track(second));
    mix.project.set_track_input(second, first, TapPoint::after_effects);
    (void)add_taker(mix, second, TapPoint::before_effects);
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(2, 1, 1)}, {2, ways(1, 1, 1)}})));
}

TEST_CASE("While its monitor is off, an Audio Track's input is not heard, but its clip is",
          "[engine][TRK-25]")
{
    Mix mix;
    const TrackId taken = mix.track(one);
    const TrackId taker = mix.track(two);
    const TrackId sent = mix.track(three);
    mix.project.set_track_input(taker, taken);
    mix.project.set_track_output(taken, AudioOutput::sends_only());
    mix.project.set_track_output(sent, AudioOutput::to_track(taker));
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(1, 1, 1)}})));

    float before = static_cast<float>(ways(1, 1, 1));
    for (const bool on : {false, true}) {
        mix.project.set_input_monitor(taker, on ? InputMonitor::on : InputMonitor::off);
        mix.engine.update(mix.project);
        const std::vector<float> heard = mix.renderer.render(settled_after)[0];
        CHECK(largest_step(heard, before) < 0.005f);
        before = heard.back();
        CHECK(before == Approx(on ? ways(1, 1, 1) : ways(0, 1, 0)));
    }
}

TEST_CASE("Solo follows a track into the Audio Tracks that take it in",
          "[engine][TRK-23][MIX-10]")
{
    Mix mix;
    const TapPoint tap =
        GENERATE(TapPoint::before_effects, TapPoint::after_effects, TapPoint::after_strip);
    CAPTURE(static_cast<int>(tap));
    const TrackId source = mix.track(one);
    const TrackId sent = mix.track(three);
    const TrackId taker = mix.track(two);
    mix.project.set_track_output(taker, AudioOutput::to_hardware("Out 3/4"));
    mix.project.set_track_input(taker, source, tap);
    mix.project.set_track_output(sent, AudioOutput::to_track(taker));
    const TrackId apart = mix.track(three);
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(1, 0, 1)}, {2, ways(1, 1, 1)}})));

    // It is heard on every way it has, and alone on each.
    mix.project.set_track_solo(source, true);
    CHECK(near(mix.settled(), levels({{0, ways(1, 0, 0)}, {2, ways(1, 0, 0)}})));
    mix.project.set_track_solo(sent, true);
    CHECK(near(mix.settled(), levels({{2, ways(0, 0, 1)}})));
    // With what goes into it, but only there.
    mix.project.set_track_solo(taker, true);
    CHECK(near(mix.settled(), levels({{2, ways(1, 1, 1)}})));
    mix.project.set_track_solo(apart, true);
    CHECK(near(mix.settled(), levels({{0, ways(0, 0, 1)}})));
}

TEST_CASE("A change of an input fades", "[engine][TRK-20][TRK-23][TRK-24][RT-2]")
{
    Mix mix;
    const TrackId source = mix.track(one);
    add_half(mix.project, source);
    const TrackId other = mix.track(two);
    TrackId taker = add_taker(mix, {});
    mix.launch_all();
    std::vector<float> before(channel_count, 0.0f);
    before[0] = static_cast<float>(ways(after_effects, 1, 0));
    const auto change = [&](double of_one, double of_two) {
        mix.engine.update(mix.project);
        const auto after = mix.renderer.render(settled_after);
        for (const std::uint32_t c : {0u, 2u}) {
            INFO("channel " << c);
            CHECK(largest_step(after[c], before[c]) < 0.005f);
            before[c] = after[c].back();
        }
        CHECK(before[2] == Approx(ways(of_one, of_two, 0)).margin(1e-6));
    };
    mix.project.set_track_input(taker, source, TapPoint::before_effects);
    change(1, 0);
    mix.project.set_track_input(taker, source, TapPoint::after_effects);
    change(0.5, 0);
    mix.project.set_track_input(taker, source, TapPoint::after_strip);
    change(0.5, 0);
    mix.project.set_track_input(taker, other, TapPoint::after_strip);
    change(0, 1);
    mix.project.set_track_output(source, AudioOutput::to_track(taker));
    change(0.5, 1);
    mix.project.remove_track(other);
    change(0.5, 0);
    // Its sound goes to Main again.
    mix.project.remove_track(taker);
    change(0, 0);
    CHECK(before[0] == Approx(ways(0.5, 0, 0)));
}

TEST_CASE("Two edits at once that turn an input around leave what the Project says",
          "[engine][TRK-23][TRK-27][RT-2]")
{
    Mix mix;
    const TrackId first = mix.track(one);
    const TrackId second = mix.track(two);
    mix.project.set_track_input(second, first);
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(2, 1, 0)}})));
    mix.project.set_track_input(second, {});
    mix.project.set_track_input(first, second);
    CHECK(near(mix.settled(), levels({{0, ways(1, 2, 0)}})));
}

TEST_CASE("A loop through an Audio Track's input is closed by a Send",
          "[engine][TRK-23][TRK-27][SEND-6]")
{
    Mix mix;
    const bool taken_in = GENERATE(true, false);
    CAPTURE(taken_in);
    const TrackId track = mix.track(one);
    const TrackId to = mix.add_return();
    if (taken_in) {
        mix.project.set_track_input(track, to);
        mix.project.set_track_output(to, AudioOutput::sends_only());
    } else {
        mix.project.set_track_output(to, AudioOutput::to_track(track));
    }
    // Half of what the track puts out comes back to it, over and over.
    mix.project.set_send_level(track, to, half_db);
    mix.launch_all();
    CHECK(near(mix.settled(), levels({{0, ways(2, 0, 0)}})));
}

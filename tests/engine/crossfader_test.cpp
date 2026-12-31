// SPDX-License-Identifier: AGPL-3.0-or-later

// Main's crossfader (XFD-1 to XFD-3): its curves, and what it does to the tracks on each side.

#include "level_mix.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/crossfader.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using namespace evenflow::test;

TEST_CASE("Each curve of the crossfader is right at five places", "[engine][XFD-2]")
{
    struct Place {
        double position;
        double a;
        double b;
    };
    const auto check = [](CrossfadeCurve curve, const std::vector<Place>& places) {
        for (const Place& place : places) {
            CAPTURE(place.position);
            const CrossfadeGains gains = crossfade_gains(curve, place.position);
            CHECK(gains.a == Approx(place.a).margin(1e-12));
            CHECK(gains.b == Approx(place.b).margin(1e-12));
        }
        // Exact at the ends, and beyond them.
        for (const double end : {-1.0, -3.0}) {
            CHECK(crossfade_gains(curve, end).a == 1.0);
            CHECK(crossfade_gains(curve, end).b == 0.0);
            CHECK(crossfade_gains(curve, -end).a == 0.0);
            CHECK(crossfade_gains(curve, -end).b == 1.0);
        }
    };
    check(CrossfadeCurve::even_power, {{-1.0, 1.0, 0.0},
                                       {-0.5, 0.92387953251, 0.38268343236},
                                       {0.0, 0.70710678119, 0.70710678119}, // 3 dB down
                                       {0.5, 0.38268343236, 0.92387953251},
                                       {1.0, 0.0, 1.0}});
    check(CrossfadeCurve::straight, {{-1.0, 1.0, 0.0},
                                     {-0.5, 0.75, 0.25},
                                     {0.0, 0.5, 0.5},
                                     {0.5, 0.25, 0.75},
                                     {1.0, 0.0, 1.0}});
    check(CrossfadeCurve::cut, {{-1.0, 1.0, 0.0},
                                {-0.95, 1.0, 0.5}, // half of the last 5 % of the way
                                {0.0, 1.0, 1.0},
                                {0.95, 0.5, 1.0},
                                {1.0, 0.0, 1.0}});
}

TEST_CASE("The crossfader fades each side, and leaves the rest alone", "[engine][XFD-1][XFD-3]")
{
    Mix mix;
    const TrackId first = mix.track(one);
    const TrackId second = mix.track(two);
    (void)mix.track(three);
    const TrackId back = mix.add_return();
    mix.project.set_send_level(first, back, 0.0);
    mix.launch_all();
    CHECK(mix.project.crossfader() == Crossfader{});
    CHECK(near(mix.settled(), levels({{0, ways(2, 1, 1)}})));

    mix.project.set_crossfade_side(first, CrossfadeSide::a);
    mix.project.set_crossfade_side(second, CrossfadeSide::b);
    const double middle = std::sqrt(0.5);
    // It comes before the post-fader Send, so that goes down too.
    CHECK(near(mix.settled(), levels({{0, ways(2 * middle, middle, 1)}})));
    mix.project.set_crossfader(1.0);
    CHECK(near(mix.settled(), levels({{0, ways(0, 1, 1)}})));
    mix.project.set_crossfader(-1.0);
    CHECK(near(mix.settled(), levels({{0, ways(2, 0, 1)}})));
    // A Send before the fader is heard all the same.
    mix.project.set_crossfader(1.0);
    mix.project.set_send_pre_fader(first, back, true);
    CHECK(near(mix.settled(), levels({{0, ways(1, 1, 1)}})));
    mix.project.set_send_pre_fader(first, back, false);

    // A Return, and a Group, can be on a side as well.
    mix.project.set_crossfade_side(first, CrossfadeSide::none);
    mix.project.set_crossfade_side(back, CrossfadeSide::a);
    CHECK(near(mix.settled(), levels({{0, ways(1, 1, 1)}})));
    mix.project.set_crossfade_curve(CrossfadeCurve::straight);
    mix.project.set_crossfader(0.0);
    CHECK(near(mix.settled(), levels({{0, ways(1.5, 0.5, 1)}})));

    CHECK_THROWS_AS(mix.project.set_crossfader(std::numeric_limits<double>::quiet_NaN()),
                    std::invalid_argument);
    mix.project.set_crossfader(4.0);
    CHECK(mix.project.crossfader().position == 1.0);
}

TEST_CASE("With no track on a side the crossfader changes nothing", "[engine][XFD-2]")
{
    const auto played = [](double position) {
        Mix mix;
        const TrackId first = mix.track(one);
        (void)mix.track(two, mix.group());
        mix.project.set_track_pan(first, 0.3);
        mix.project.set_track_volume(first, -5.0);
        mix.project.set_crossfader(position);
        mix.launch_all();
        return mix.renderer.render(1'000);
    };
    CHECK(played(-0.7) == played(0.0));
}

TEST_CASE("The crossfader and the sides move without a click", "[engine][XFD-1]")
{
    Mix mix;
    const TrackId track = mix.track(one);
    mix.launch_all();
    std::vector<float> heard;
    const auto play = [&] {
        const auto more = mix.renderer.render(settled_after);
        heard.insert(heard.end(), more[0].begin(), more[0].end());
    };
    play();
    mix.project.set_crossfader(1.0);
    mix.engine.update_mixer(mix.project);
    mix.project.set_crossfade_side(track, CrossfadeSide::a);
    mix.engine.update_mixer(mix.project); // takes a new graph
    play();
    CHECK(heard.back() == 0.0f);
    mix.project.set_crossfade_side(track, CrossfadeSide::b);
    mix.engine.update_mixer(mix.project);
    play();
    CHECK(heard.back() == Approx(one));
    mix.project.set_crossfader(0.0);
    mix.engine.update_mixer(mix.project);
    play();
    CHECK(heard.back() == Approx(static_cast<double>(one) * std::sqrt(0.5)));
    mix.project.set_crossfade_curve(CrossfadeCurve::straight);
    mix.engine.update_mixer(mix.project);
    play();
    CHECK(heard.back() == Approx(static_cast<double>(one) * 0.5));
    // Off it again with a new graph at once, which has nothing to follow the crossfader with.
    mix.project.set_crossfade_side(track, CrossfadeSide::none);
    mix.engine.update(mix.project);
    play();
    CHECK(heard.back() == Approx(one));
    double step = 0.0;
    for (std::size_t n = 1; n < heard.size(); ++n) {
        step = std::max(step, static_cast<double>(std::abs(heard[n] - heard[n - 1])));
    }
    CHECK(step < 0.002);
}

TEST_CASE("The crossfader is a Destination", "[engine][XFD-1][MOD-3]")
{
    Mix mix;
    const TrackId track = mix.track(one);
    mix.project.set_crossfade_side(track, CrossfadeSide::b);
    mix.project.set_automation(CrossfaderDestination{}, {{.tick = 0, .value = -1.0}});
    mix.launch_all();
    CHECK(near(mix.settled(), levels({})));
    CHECK(mix.engine.driven_base(CrossfaderDestination{}) == Approx(-1.0));
    CHECK(mix.project.track_of(CrossfaderDestination{}) == main_track);
}

TEST_CASE("The crossfader is kept in the document", "[engine][XFD-1][PRJ-2]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId first = project.add_audio_track("First");
    const TrackId second = project.add_midi_track("Second");
    const TrackId third = project.add_return("Third");
    project.set_crossfade_side(first, CrossfadeSide::a);
    project.set_crossfade_side(third, CrossfadeSide::b);
    project.set_crossfader(0.25);
    project.set_crossfade_curve(CrossfadeCurve::cut);
    const std::string text = project_document(project);
    const Project read = read_project_document(text, folder.path());
    CHECK(read.crossfader() == project.crossfader());
    CHECK(read.track(first).mixer.side == CrossfadeSide::a);
    CHECK(read.track(second).mixer.side == CrossfadeSide::none);
    CHECK(read.track(third).mixer.side == CrossfadeSide::b);
    const auto broken = [&](const std::string& from, const std::string& to) {
        std::string changed = text;
        const std::size_t at = changed.find(from);
        REQUIRE(at != std::string::npos);
        changed.replace(at, from.size(), to);
        CHECK_THROWS(read_project_document(changed, folder.path()));
    };
    broken("\"cut\"", "\"sharp\"");
    broken("\"crossfade\": \"a\"", "\"crossfade\": \"c\"");
}

TEST_CASE("Moves of the crossfader and its curve can be undone", "[engine][XFD-1][XFD-2][PRJ-30]")
{
    TempFolder folder;
    Project project{folder.path()};
    const auto before = project.snapshot();
    project.set_crossfade_curve(CrossfadeCurve::cut);
    const auto cut = project.snapshot(&before);
    CHECK_FALSE(before == cut);
    project.set_crossfader(0.5);
    CHECK_FALSE(project.snapshot(&cut) == cut);
    project.restore(cut);
    CHECK(project.crossfader() == Crossfader{.position = 0.0, .curve = CrossfadeCurve::cut});
    project.restore(before);
    CHECK(project.crossfader() == Crossfader{});
}

// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/timeline_views.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::app;

TEST_CASE("How each Project's Timeline was looked at is remembered on the computer",
          "[app][UI-125]")
{
    const evenflow::test::TempFolder settings;
    TimelineLook look;
    look.sight = {.first = 3'225'600.0, .zoom = 12.5};
    look.follow = false;
    look.in_time = true;
    look.taller = 20;
    look.own_taller = {{4, 0}, {17, 96}};
    look.step = 5;
    look.lanes = {{"track_volume 4", 30}, {"effect_setting 9 2", 0}};
    look.unfolded = {4, 17};
    look.takes = {17};
    look.takes_taller = 12;
    look.tempo = true;
    TimelineViews views;
    views.keep("/music/a song\twith a tab", look);
    views.keep("/music/another", {});
    REQUIRE(views.save(settings.path()));

    const TimelineViews read = TimelineViews::load(settings.path());
    CHECK(read.of("/music/a song\twith a tab") == look);
    CHECK(read.of("/music/another") == TimelineLook{});
    CHECK(read.of("/music/never opened") == TimelineLook{});
    CHECK(look.taller_of(17) == 96);
    CHECK(look.taller_of(5) == 20);
}

TEST_CASE("Old views of the Timeline are forgotten, and broken ones start anew", "[app][UI-125]")
{
    TimelineViews views;
    TimelineLook look;
    look.taller = 7;
    views.keep("/first", look);
    for (std::size_t n = 1; n < TimelineViews::most; ++n) {
        views.keep("/" + std::to_string(n), look);
    }
    CHECK(views.of("/first") == look);
    views.keep("/first", look); // again the last
    views.keep("/one more", look);
    CHECK(views.of("/first") == look);
    CHECK(views.of("/1") == TimelineLook{});

    const std::string head = TimelineViews().to_text();
    const auto broken =
        TimelineViews::from_text(head + "project\t/x\t-5\t6000\tfollow\tbars\t0\nnews\t1\n");
    REQUIRE(broken);
    CHECK(broken->of("/x") == TimelineLook{});
    CHECK_FALSE(TimelineViews::from_text("something else\n"));
    CHECK(TimelineViews::load("/nowhere/at all").of("/x") == TimelineLook{});
}

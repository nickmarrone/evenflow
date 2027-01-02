// SPDX-License-Identifier: AGPL-3.0-or-later

// Which part of a waveform is in sight (UI-171).

#include <evenflow/app/waveform_zoom.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using evenflow::app::WaveformZoom;

TEST_CASE("The whole waveform is in sight until it is zoomed", "[app][UI-171]")
{
    WaveformZoom zoom;
    zoom.set_size(800, 100.0);
    CHECK(zoom.shows_all());
    CHECK(zoom.x_of(0.0) == 0);
    CHECK(zoom.x_of(0.5) == 400);
    CHECK(zoom.x_of(1.25) == 800); // no place is behind the end
    CHECK(zoom.place_at(200) == 0.25);
    CHECK(zoom.place_at(900) == 1.0);
    CHECK_FALSE(zoom.scroll_by(50));
    CHECK_FALSE(zoom.zoom_by(0.5, 100));
    CHECK_FALSE(zoom.show_all());
}

TEST_CASE("Zoomed, what is under the pointer stays there", "[app][UI-171]")
{
    WaveformZoom zoom;
    zoom.set_size(800, 100.0);
    const double place = zoom.place_at(300);
    for (int n = 0; n < 5; ++n) {
        REQUIRE(zoom.zoom_by(1.7, 300));
        CHECK(zoom.place_at(300) == Approx(place));
    }
    CHECK(zoom.x_of(0.0) < 0);
    CHECK(zoom.x_of(1.0) > 800);
    while (zoom.zoom_by(1.7, 300)) {
    }
    CHECK(zoom.whole_width() == Approx(80000.0)); // as far as it goes
    while (zoom.zoom_by(0.3, 700)) {
    }
    CHECK(zoom.shows_all());
    CHECK(zoom.from() == 0.0);
    CHECK(zoom.to() == 1.0);
}

TEST_CASE("A zoomed waveform is scrolled as far as its ends", "[app][UI-171]")
{
    WaveformZoom zoom;
    zoom.set_size(800, 100.0);
    REQUIRE(zoom.zoom_by(4.0, 0));
    CHECK(zoom.to() == Approx(0.25));
    CHECK(zoom.scroll_by(800));
    CHECK(zoom.from() == Approx(0.25));
    CHECK(zoom.scroll_by(100000));
    CHECK(zoom.to() == Approx(1.0));
    CHECK(zoom.x_of(1.0) == 800);
    CHECK_FALSE(zoom.scroll_by(1));
    CHECK(zoom.scroll_by(-100000));
    CHECK(zoom.from() == 0.0);

    CHECK_FALSE(zoom.reveal(0.2));
    CHECK(zoom.reveal(0.6));
    CHECK(zoom.x_of(0.6) > 400);
    CHECK(zoom.x_of(0.6) < 800);
    CHECK(zoom.reveal(0.0));
    CHECK(zoom.from() == 0.0);
}

TEST_CASE("A waveform of another size keeps what is in sight", "[app][UI-171]")
{
    WaveformZoom zoom;
    zoom.set_size(800, 100.0);
    REQUIRE(zoom.zoom_by(4.0, 400));
    const double from = zoom.from();
    CHECK(zoom.set_size(1000, 80.0));
    CHECK(zoom.from() == from);
    CHECK(zoom.to() == Approx(from + 0.25));
    // A file too short for that is shown as far as it can be.
    CHECK(zoom.set_size(1000, 1.0));
    CHECK(zoom.shows_all());
}

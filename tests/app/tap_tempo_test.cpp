// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/tap_tempo.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using evenflow::app::TapTempo;

TEST_CASE("The tempo is that of the taps, from the second one on", "[app][MAP-16]")
{
    TapTempo taps;
    CHECK_FALSE(taps.tap(10.0));
    CHECK(taps.tap(10.5)->bpm() == Approx(120.0));
    // An unsteady hand is evened out.
    CHECK(taps.tap(11.03)->bpm() == Approx(116.5).margin(0.1));
    CHECK(taps.tap(11.5)->bpm() == Approx(120.0));
    const auto run = taps.gesture();
    CHECK(taps.tap(12.0)->bpm() == Approx(120.0));
    CHECK(taps.gesture() == run);

    // Twice as fast: another tempo, at once.
    CHECK(taps.tap(12.25)->bpm() == Approx(240.0));
    // After a pause the count begins anew, as another step.
    CHECK_FALSE(taps.tap(20.0));
    CHECK_FALSE(taps.gesture() == run);
    CHECK(taps.tap(21.0)->bpm() == Approx(60.0));
    // A clock that went back, such as that of another device.
    CHECK_FALSE(taps.tap(5.0));
    // Faster than there are tempos.
    CHECK(taps.tap(5.001)->bpm() == Approx(evenflow::engine::Tempo::max_hundredths_of_bpm / 100.0));
}

TEST_CASE("Only the last taps count, so that a tempo can be followed", "[app][MAP-16]")
{
    TapTempo taps;
    double at = 0.0;
    for (int n = 0; n < 20; ++n) {
        (void)taps.tap(at += 0.5);
    }
    std::optional<evenflow::engine::Tempo> tempo;
    for (std::size_t n = 0; n < TapTempo::most_taps; ++n) {
        tempo = taps.tap(at += 0.6);
    }
    REQUIRE(tempo);
    CHECK(tempo->bpm() == Approx(100.0).margin(0.5));
}

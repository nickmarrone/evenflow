// SPDX-License-Identifier: AGPL-3.0-or-later

// The mixer strip's arithmetic and its settings in the Project (MIX-1..4, MIX-7).

#include "wav_writer.hpp"

#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

using Catch::Approx;
using evenflow::engine::db_to_gain;
using evenflow::engine::GainRamp;
using evenflow::engine::MixerStrip;
using evenflow::engine::pan_gains;
using evenflow::engine::Project;
using evenflow::engine::silenced;
using evenflow::engine::volume_db_at;
using evenflow::engine::volume_gain_at;
using evenflow::engine::volume_travel;
using evenflow::engine::TrackId;
using evenflow::test::TempFolder;

namespace {

constexpr double inf = std::numeric_limits<double>::infinity();

double to_db(double gain)
{
    return 20.0 * std::log10(gain);
}

} // namespace

TEST_CASE("Volume runs from -inf to +6 dB and starts at 0 dB, which is exactly unity",
          "[engine][MIX-1]")
{
    CHECK(MixerStrip::min_volume_db == -inf);
    CHECK(MixerStrip::max_volume_db == 6.0);
    CHECK(MixerStrip{}.volume_db == 0.0);

    CHECK(db_to_gain(0.0) == 1.0);
    CHECK(db_to_gain(-inf) == 0.0);
    CHECK(db_to_gain(-6.0) == Approx(0.501187).epsilon(1e-5));
    CHECK(db_to_gain(6.0) == Approx(1.995262).epsilon(1e-5));
    CHECK(db_to_gain(-20.0) == Approx(0.1).epsilon(1e-12));
}

TEST_CASE("Volume's travel runs from silence to +6 dB along a cubic curve",
          "[engine][MIX-1][MOD-2]")
{
    // The ends are exact: 0 is silent, 1 is the top of the range.
    CHECK(volume_gain_at(0.0) == 0.0);
    CHECK(volume_gain_at(1.0) == Approx(db_to_gain(MixerStrip::max_volume_db)).epsilon(1e-15));
    CHECK(volume_db_at(1.0) == Approx(6.0).epsilon(1e-12));
    CHECK(volume_db_at(0.0) == -inf);
    // Halfway along is 18 dB below the top: the cube of one half.
    CHECK(volume_gain_at(0.5) == Approx(db_to_gain(6.0) / 8.0).epsilon(1e-12));
    // Beyond the ends it is clamped (MOD-1); NaN is taken as silence.
    CHECK(volume_gain_at(-0.5) == 0.0);
    CHECK(volume_gain_at(1.5) == volume_gain_at(1.0));
    CHECK(volume_gain_at(std::numeric_limits<double>::quiet_NaN()) == 0.0);

    // volume_travel() is its inverse.
    CHECK(volume_travel(-inf) == 0.0);
    CHECK(volume_travel(6.0) == Approx(1.0).epsilon(1e-12));
    CHECK(volume_travel(20.0) == volume_travel(6.0));
    for (const double db : {-60.0, -20.0, -6.0, 0.0, 3.0}) {
        CHECK(volume_gain_at(volume_travel(db)) == Approx(db_to_gain(db)).epsilon(1e-12));
    }
    // 0 dB is 6 dB below the top: a travel of 10^(-6/60), about 0.794.
    CHECK(volume_travel(0.0) == Approx(std::pow(10.0, -0.1)).epsilon(1e-12));

    // Monotonic: more travel is never quieter.
    double last = -1.0;
    for (int n = 0; n <= 1000; ++n) {
        const double gain = volume_gain_at(n / 1000.0);
        CHECK(gain > last);
        last = gain;
    }
}

TEST_CASE("Pan at the centre is 3 dB below hard left or hard right, which are unity",
          "[engine][MIX-2]")
{
    const auto centre = pan_gains(0.0);
    const auto left = pan_gains(-1.0);
    const auto right = pan_gains(1.0);

    // Relative to hard left or right, the centre is -3 dB on each side...
    CHECK(to_db(centre.left / left.left) == Approx(-3.0103).margin(1e-4));
    CHECK(to_db(centre.right / right.right) == Approx(-3.0103).margin(1e-4));
    // ...and each end is silent on the far side.
    CHECK(left.right == 0.0);
    CHECK(right.left == 0.0);
    // Hard left and right pass their side at unity; the centre is 1/sqrt(2).
    CHECK(left.left == 1.0);
    CHECK(right.right == 1.0);
    CHECK(centre.left == Approx(std::numbers::sqrt2 / 2.0).epsilon(1e-15));
    CHECK(centre.right == Approx(std::numbers::sqrt2 / 2.0).epsilon(1e-15));
}

TEST_CASE("Pan is constant power and symmetric", "[engine][MIX-2]")
{
    for (double pan = -1.0; pan <= 1.0; pan += 0.05) {
        CAPTURE(pan);
        const auto gains = pan_gains(pan);
        CHECK(gains.left * gains.left + gains.right * gains.right == Approx(1.0).epsilon(1e-12));
        const double angle = (pan + 1.0) * std::numbers::pi / 4.0;
        CHECK(gains.left == Approx(std::cos(angle)).margin(1e-15));
        CHECK(gains.right == Approx(std::sin(angle)).margin(1e-15));
        const auto mirrored = pan_gains(-pan);
        CHECK(mirrored.left == Approx(gains.right).margin(1e-12));
        CHECK(mirrored.right == Approx(gains.left).margin(1e-12));
    }
    // Moving right never raises the left or lowers the right.
    double previous_left = pan_gains(-1.0).left;
    double previous_right = pan_gains(-1.0).right;
    for (double pan = -0.95; pan <= 1.0; pan += 0.05) {
        const auto gains = pan_gains(pan);
        CHECK(gains.left <= previous_left);
        CHECK(gains.right >= previous_right);
        previous_left = gains.left;
        previous_right = gains.right;
    }
    // Out of range is the end; NaN is the centre.
    CHECK(pan_gains(5.0).left == pan_gains(1.0).left);
    CHECK(pan_gains(-5.0).right == pan_gains(-1.0).right);
    CHECK(pan_gains(std::numeric_limits<double>::quiet_NaN()).left == pan_gains(0.0).left);
}

TEST_CASE("A track is silent when muted, or when it is not soloed while another is",
          "[engine][MIX-3][MIX-4]")
{
    CHECK_FALSE(silenced(false, false, false));
    CHECK(silenced(true, false, false));
    CHECK(silenced(false, false, true));
    CHECK_FALSE(silenced(false, true, true));
    // Mute wins over solo.
    CHECK(silenced(true, true, true));
}

TEST_CASE("A gain ramp reaches each target exactly, in a straight line", "[engine][MIX-1]")
{
    GainRamp ramp;
    ramp.set_target(1.0, 10);
    // The first target is taken at once.
    CHECK(ramp.settled());
    CHECK(ramp.next() == 1.0);

    ramp.set_target(0.0, 10);
    CHECK_FALSE(ramp.settled());
    double previous = 1.0;
    for (int n = 1; n <= 10; ++n) {
        const double gain = ramp.next();
        CHECK(gain == Approx(1.0 - 0.1 * n).margin(1e-12));
        CHECK(gain < previous);
        previous = gain;
    }
    CHECK(previous == 0.0);
    CHECK(ramp.settled());
    CHECK(ramp.next() == 0.0);

    // Retargeted half way, it moves on from where it is.
    ramp.set_target(1.0, 10);
    for (int n = 0; n < 5; ++n) {
        (void)ramp.next();
    }
    const double middle = ramp.value();
    CHECK(middle == Approx(0.5).margin(1e-12));
    ramp.set_target(0.0, 5);
    CHECK(ramp.next() == Approx(middle * 0.8).margin(1e-12));

    // Skipping frames lands where producing them would.
    GainRamp skipped;
    skipped.set_target(0.0, 1);
    skipped.set_target(1.0, 10);
    GainRamp stepped = skipped;
    skipped.advance(4);
    for (int n = 0; n < 4; ++n) {
        (void)stepped.next();
    }
    CHECK(skipped.value() == Approx(stepped.value()).margin(1e-12));
    skipped.advance(100);
    CHECK(skipped.value() == 1.0);
    CHECK(skipped.settled());
}

TEST_CASE("A new track's strip is at its defaults; Main starts at 0 dB", "[engine][MIX-1][MIX-7]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");
    CHECK(project.track(track).mixer == MixerStrip{});
    CHECK(project.main_volume_db() == 0.0);
}

TEST_CASE("The Project keeps each track's volume, pan and mute; volume is limited to +6 dB",
          "[engine][MIX-1][MIX-2][MIX-3][MIX-7]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId first = project.add_audio_track("Audio 1");
    const TrackId second = project.add_audio_track("Audio 2");

    project.set_track_volume(first, -12.5);
    project.set_track_pan(first, -0.25);
    project.set_track_mute(first, true);
    CHECK(project.track(first).mixer.volume_db == -12.5);
    CHECK(project.track(first).mixer.pan == -0.25);
    CHECK(project.track(first).mixer.mute);
    CHECK(project.track(second).mixer == MixerStrip{});

    project.set_track_volume(first, 20.0);
    CHECK(project.track(first).mixer.volume_db == 6.0);
    project.set_track_volume(first, -inf);
    CHECK(project.track(first).mixer.volume_db == -inf);
    project.set_track_volume(first, -1e9);
    CHECK(project.track(first).mixer.volume_db == -1e9);
    project.set_track_pan(first, 3.0);
    CHECK(project.track(first).mixer.pan == 1.0);
    project.set_track_pan(first, -3.0);
    CHECK(project.track(first).mixer.pan == -1.0);
    project.set_track_mute(first, false);
    CHECK_FALSE(project.track(first).mixer.mute);

    project.set_main_volume(-3.0);
    CHECK(project.main_volume_db() == -3.0);
    project.set_main_volume(12.0);
    CHECK(project.main_volume_db() == 6.0);
}

TEST_CASE("Mixer settings the Project cannot take leave it unchanged", "[engine][MIX-1]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");
    project.set_track_volume(track, -3.0);
    const double nan = std::numeric_limits<double>::quiet_NaN();

    CHECK_THROWS_AS(project.set_track_volume(track, nan), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_pan(track, nan), std::invalid_argument);
    CHECK_THROWS_AS(project.set_main_volume(nan), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_volume(TrackId{999}, 0.0), std::out_of_range);
    CHECK_THROWS_AS(project.set_track_pan(TrackId{999}, 0.0), std::out_of_range);
    CHECK_THROWS_AS(project.set_track_mute(TrackId{999}, true), std::out_of_range);
    CHECK_THROWS_AS(project.set_track_solo(TrackId{999}, true), std::out_of_range);
    CHECK(project.track(track).mixer.volume_db == -3.0);
    CHECK(project.main_volume_db() == 0.0);
}

TEST_CASE("Solo is exclusive: soloing a track un-solos the others", "[engine][MIX-4]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId a = project.add_audio_track("A");
    const TrackId b = project.add_audio_track("B");
    const TrackId c = project.add_audio_track("C");

    project.set_track_solo(a, true);
    CHECK(project.track(a).mixer.solo);
    project.set_track_solo(b, true);
    CHECK_FALSE(project.track(a).mixer.solo);
    CHECK(project.track(b).mixer.solo);
    CHECK_FALSE(project.track(c).mixer.solo);

    // Un-soloing leaves the rest as they are.
    project.set_track_solo(b, false);
    CHECK_FALSE(project.track(b).mixer.solo);
    CHECK_FALSE(project.any_solo());
}

TEST_CASE("With the modifier, several tracks can be soloed", "[engine][MIX-4]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId a = project.add_audio_track("A");
    const TrackId b = project.add_audio_track("B");
    const TrackId c = project.add_audio_track("C");

    project.set_track_solo(a, true, false);
    project.set_track_solo(b, true, false);
    CHECK(project.track(a).mixer.solo);
    CHECK(project.track(b).mixer.solo);
    CHECK_FALSE(project.track(c).mixer.solo);
    CHECK(project.any_solo());

    // Without it, a solo takes over from all of them.
    project.set_track_solo(c, true);
    CHECK_FALSE(project.track(a).mixer.solo);
    CHECK_FALSE(project.track(b).mixer.solo);
    CHECK(project.track(c).mixer.solo);

    // Un-soloing one of several leaves the others.
    project.set_track_solo(a, true, false);
    project.set_track_solo(c, false, false);
    CHECK(project.track(a).mixer.solo);
    CHECK(project.any_solo());
}

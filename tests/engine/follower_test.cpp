// SPDX-License-Identifier: AGPL-3.0-or-later

// A follower's settings and how it measures (FOL-1 to FOL-6): gain, cuts, peak or
// RMS, rise and fall, and its scales; and how the document holds it.

#include "wav_writer.hpp"

#include <evenflow/engine/follower.hpp>
#include <evenflow/engine/follower_player.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>

using Catch::Approx;
using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::TempFolder;

namespace {

constexpr double rate = 48000.0;

// The output after `frames` frames of a steady level on both sides.
double after(FollowerPlayer& player, std::size_t frames, double level)
{
    double output = 0.0;
    for (std::size_t n = 0; n < frames; ++n) {
        output = player.next(level, level);
    }
    return output;
}

// The frame at which the output first gets to `share` of the way to `level`.
std::size_t frames_to(FollowerPlayer& player, double from, double level, double share)
{
    for (std::size_t n = 1; n < 10 * static_cast<std::size_t>(rate); ++n) {
        const double output = player.next(level, level);
        if ((output - from) / (level - from) >= share) {
            return n;
        }
    }
    return 0;
}

// The highest output over `frames` frames of a sine, on the left only, after a
// second of it to settle.
double sine_peak(FollowerPlayer& player, double frequency, double amplitude,
                 std::size_t frames = 4800)
{
    double highest = 0.0;
    const auto settle = static_cast<std::size_t>(rate);
    for (std::size_t n = 0; n < settle + frames; ++n) {
        const double sound =
            amplitude * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n) / rate);
        const double output = player.next(sound, 0.0);
        if (n >= settle) {
            highest = std::max(highest, output);
        }
    }
    return highest;
}

} // namespace

TEST_CASE("A follower listens to its own track before its effects by default",
          "[engine][FOL-1][FOL-2][FOL-3][FOL-4][FOL-5][FOL-6]")
{
    Project project("follower-test", 1);
    const TrackId drums = project.add_audio_track("Drums");
    const Modulator& own = project.modulator(project.add_follower());
    CHECK(own.name == "Project Follower 1");
    REQUIRE(own.follower() != nullptr);
    CHECK(own.lfo() == nullptr);
    CHECK(own.unipolar());
    const Follower& settings = *own.follower();
    CHECK_FALSE(settings.source.has_value());
    CHECK(settings.tap == TapPoint::before_effects);
    CHECK(settings.gain_db == 0.0);
    CHECK_FALSE(settings.low_cut);
    CHECK_FALSE(settings.high_cut);
    CHECK(settings.detect == FollowerDetect::peak);
    CHECK(settings.rise_s == 0.005);
    CHECK(settings.fall_s == 0.150);
    CHECK(settings.scale == FollowerScale::linear);
    CHECK(settings.floor_db == -48.0);
    CHECK(settings.ceiling_db == 0.0);
    CHECK_FALSE(settings.delay_synced);
    CHECK(settings.delay_s == 0.0);
    const Modulator& on_track = project.modulator(project.add_follower(drums));
    CHECK(on_track.name == "Follower 1");
}

TEST_CASE("A follower's settings are checked", "[engine][FOL-2][FOL-4][FOL-5][FOL-6]")
{
    const Follower follower;
    CHECK_NOTHROW(check_settings(follower));
    const auto refused = [&](auto change) {
        Follower broken = follower;
        change(broken);
        CHECK_THROWS_AS(check_settings(broken), std::invalid_argument);
    };
    refused([](Follower& f) { f.gain_db = 49.0; });
    refused([](Follower& f) { f.gain_db = -25.0; });
    refused([](Follower& f) { f.low_cut_hz = 10.0; });
    refused([](Follower& f) { f.high_cut_hz = 21000.0; });
    refused([](Follower& f) { f.rise_s = 5.5; });
    refused([](Follower& f) { f.fall_s = -0.1; });
    refused([](Follower& f) { f.floor_db = -100.0; });
    refused([](Follower& f) { f.ceiling_db = 1.0; });
    refused([](Follower& f) { f.delay_s = 2.5; });
    refused([](Follower& f) { f.delay_note = LfoCycle{.bars = 2}; });
}

TEST_CASE("A follower takes the time it is set to to get 90 % of the way",
          "[engine][FOL-4]")
{
    Follower follower;
    follower.rise_s = 0.010;
    follower.fall_s = 0.200;
    FollowerPlayer player(follower, rate);
    const std::size_t rise = frames_to(player, 0.0, 0.5, 0.9);
    CHECK(static_cast<double>(rise) == Approx(0.010 * rate).margin(2.0));
    CHECK(after(player, 48000, 0.5) == Approx(0.5).margin(1e-6));
    const std::size_t fall = frames_to(player, 0.5, 0.0, 0.9);
    CHECK(static_cast<double>(fall) == Approx(0.200 * rate).margin(2.0));

    // At 0 s it is there at once.
    follower.rise_s = 0.0;
    follower.fall_s = 0.0;
    FollowerPlayer at_once(follower, rate);
    CHECK(at_once.next(0.25, 0.0) == Approx(0.25));
    CHECK(at_once.next(0.0, 0.0) == 0.0);
}

TEST_CASE("A follower measures the louder side's peak, or its RMS", "[engine][FOL-3]")
{
    Follower follower;
    follower.rise_s = 0.0;
    follower.fall_s = 0.0;
    FollowerPlayer peak(follower, rate);
    CHECK(peak.next(0.25, -0.5) == Approx(0.5));
    CHECK(peak.next(0.75, 0.5) == Approx(0.75));

    follower.detect = FollowerDetect::rms;
    follower.fall_s = 0.5; // to smooth what is left of the sine
    FollowerPlayer rms(follower, rate);
    // A sine's RMS is its peak over the square root of 2.
    CHECK(sine_peak(rms, 1000.0, 0.8) == Approx(0.8 / std::numbers::sqrt2).epsilon(0.02));
    FollowerPlayer rms_steady(follower, rate);
    CHECK(after(rms_steady, 48000, 0.5) == Approx(0.5).epsilon(1e-6));
}

TEST_CASE("A follower's gain comes before it measures", "[engine][FOL-2]")
{
    Follower follower;
    follower.rise_s = 0.0;
    follower.fall_s = 0.0;
    follower.gain_db = 20.0 * std::log10(2.0);
    FollowerPlayer player(follower, rate);
    CHECK(player.next(0.25, 0.25) == Approx(0.5));
    // Louder stays at 1 (FOL-5).
    CHECK(player.next(0.75, 0.0) == 1.0);
}

TEST_CASE("A follower's cuts leave out what it is not to hear", "[engine][FOL-2]")
{
    Follower follower;
    follower.fall_s = 0.5;
    const auto heard = [&](double frequency) {
        FollowerPlayer player(follower, rate);
        return sine_peak(player, frequency, 1.0);
    };
    CHECK(heard(50.0) == Approx(1.0).margin(0.05));
    CHECK(heard(5000.0) == Approx(1.0).margin(0.05));
    follower.low_cut = true;
    follower.low_cut_hz = 1000.0;
    // Two octaves and more below: under -24 dB, at 12 dB an octave.
    CHECK(heard(50.0) < 0.02);
    CHECK(heard(5000.0) == Approx(1.0).margin(0.1));
    follower.low_cut = false;
    follower.high_cut = true;
    follower.high_cut_hz = 500.0;
    CHECK(heard(5000.0) < 0.02);
    CHECK(heard(50.0) == Approx(1.0).margin(0.1));
}

TEST_CASE("A follower's output is linear, or its range of decibels", "[engine][FOL-5]")
{
    Follower follower;
    CHECK(follower_scaled(follower, 0.5) == 0.5);
    CHECK(follower_scaled(follower, 2.0) == 1.0);
    CHECK(follower_scaled(follower, 0.0) == 0.0);
    follower.scale = FollowerScale::decibels;
    CHECK(follower_scaled(follower, 1.0) == Approx(1.0));
    CHECK(follower_scaled(follower, 0.5) == Approx((48.0 + 20.0 * std::log10(0.5)) / 48.0));
    CHECK(follower_scaled(follower, std::pow(10.0, -60.0 / 20.0)) == 0.0);
    CHECK(follower_scaled(follower, 0.0) == 0.0);
    CHECK(follower_scaled(follower, 4.0) == 1.0);
    follower.floor_db = -20.0;
    follower.ceiling_db = -10.0;
    CHECK(follower_scaled(follower, std::pow(10.0, -15.0 / 20.0)) == Approx(0.5));
    // Where the two cross, it is a switch at the ceiling.
    follower.floor_db = -10.0;
    follower.ceiling_db = -20.0;
    CHECK(follower_scaled(follower, std::pow(10.0, -15.0 / 20.0)) == 1.0);
    CHECK(follower_scaled(follower, std::pow(10.0, -25.0 / 20.0)) == 0.0);
}

TEST_CASE("A follower is saved and opened, with the track it listens to",
          "[engine][FOL-1][FOL-2][FOL-6][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId drums = project.add_audio_track("Drums");
    const TrackId bass = project.add_audio_track("Bass");
    Modulator changed = project.modulator(project.add_follower(bass));
    Follower settings;
    settings.source = drums;
    settings.tap = TapPoint::after_strip;
    settings.gain_db = 12.0;
    settings.low_cut = true;
    settings.low_cut_hz = 80.0;
    settings.detect = FollowerDetect::rms;
    settings.rise_s = 0.02;
    settings.scale = FollowerScale::decibels;
    settings.floor_db = -60.0;
    settings.delay_synced = true;
    settings.delay_note = LfoCycle{.bars = 0, .note = 8};
    changed.kind = settings;
    project.set_modulator(changed);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("kind": "follower")"));
    CHECK_THAT(document, ContainsSubstring(R"("tap": "after_strip")"));
    CHECK_THAT(document, ContainsSubstring(R"("detect": "rms")"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulator(changed.id) == changed);
    CHECK(project_document(opened) == document);

    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string text = document;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        CHECK_THROWS_AS(read_project_document(text, folder.path()), ProjectFileError);
    };
    refused(R"("detect": "rms")", R"("detect": "loudness")");
    refused(R"("gain_db": 12)", R"("gain_db": 60)");
    refused(R"("delay_note": "1/8")", R"("delay_note": "2 bars")");
    // A track that is not there.
    refused(R"("source": )" + std::to_string(static_cast<std::uint64_t>(drums)),
            R"("source": 999999)");

    // Without the track it listened to, it listens to its own again.
    project.remove_track(drums);
    CHECK_FALSE(project.modulator(changed.id).follower()->source.has_value());
}

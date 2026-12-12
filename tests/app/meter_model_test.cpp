// SPDX-License-Identifier: AGPL-3.0-or-later

// What the meters show: the display ballistics of MeterModel, and the mixer
// model's meters fed by a running engine (MIX-5, MIX-7, SIG-2).

#include "../engine/unity_level.hpp"
#include "../engine/wav_writer.hpp"

#include <evenflow/app/meter_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <vector>

using Catch::Approx;
using evenflow::app::MeterModel;
using evenflow::app::MixerModel;
using evenflow::app::ProjectEditor;
using evenflow::engine::AudioFormat;
using evenflow::engine::db_to_gain;
using evenflow::engine::Engine;
using evenflow::engine::LevelReading;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr double inf = std::numeric_limits<double>::infinity();
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

LevelReading level(double peak, double rms)
{
    return {.peak_left = peak, .peak_right = peak, .rms_left = rms, .rms_right = rms};
}

} // namespace

TEST_CASE("A meter starts silent", "[app][MIX-5]")
{
    const MeterModel meter;
    const auto view = meter.view();
    CHECK(view.left.peak_db == -inf);
    CHECK(view.left.hold_db == -inf);
    CHECK(view.left.rms_db == -inf);
    CHECK_FALSE(view.clipped);
}

TEST_CASE("The bar rises to a new peak at once and falls at a steady rate", "[app][MIX-5]")
{
    MeterModel meter;
    meter.update(level(db_to_gain(-6.0), 0.1), 0.033);
    CHECK(meter.view().left.peak_db == Approx(-6.0));
    CHECK(meter.view().left.rms_db == Approx(-20.0));

    // No new peak: the bar falls, fall_db_per_second each second.
    meter.update(level(0.0, 0.0), 0.5);
    CHECK(meter.view().left.peak_db == Approx(-6.0 - 0.5 * MeterModel::fall_db_per_second));
    // A lower peak than the bar leaves it falling.
    meter.update(level(db_to_gain(-60.0), 0.0), 0.1);
    CHECK(meter.view().left.peak_db == Approx(-6.0 - 0.6 * MeterModel::fall_db_per_second));
    // A higher one takes it up again.
    meter.update(level(db_to_gain(-3.0), 0.0), 0.033);
    CHECK(meter.view().left.peak_db == Approx(-3.0));
    // It reaches silence in the end.
    meter.update(level(0.0, 0.0), 60.0);
    CHECK(meter.view().left.peak_db == -inf);
    CHECK(meter.view().left.rms_db == -inf);
}

TEST_CASE("The peak marker holds, then falls", "[app][MIX-5]")
{
    MeterModel meter;
    meter.update(level(db_to_gain(-6.0), 0.0), 0.033);
    // The bar is already falling while the marker holds.
    meter.update(level(0.0, 0.0), MeterModel::hold_seconds * 0.9);
    CHECK(meter.view().left.hold_db == Approx(-6.0));
    CHECK(meter.view().left.peak_db < -6.0);
    // After the hold time it falls, never below the bar.
    meter.update(level(0.0, 0.0), MeterModel::hold_seconds * 0.2 + 0.5);
    CHECK(meter.view().left.hold_db < -6.0);
    CHECK(meter.view().left.hold_db >= meter.view().left.peak_db);
    // A new peak sets it again.
    meter.update(level(db_to_gain(-2.0), 0.0), 0.033);
    CHECK(meter.view().left.hold_db == Approx(-2.0));
}

TEST_CASE("Channels are independent", "[app][MIX-5]")
{
    MeterModel meter;
    meter.update({.peak_left = 1.0, .peak_right = 0.5, .rms_left = 0.5, .rms_right = 0.25}, 0.033);
    CHECK(meter.view().left.peak_db == Approx(0.0));
    CHECK(meter.view().right.peak_db == Approx(-6.0206).margin(1e-3));
    CHECK(meter.view().right.rms_db == Approx(-12.0412).margin(1e-3));
}

TEST_CASE("A level above 0 dBFS shows as clipping until it is cleared", "[app][MIX-5][SIG-2]")
{
    MeterModel meter;
    // Exactly 0 dBFS is not above it.
    meter.update(level(1.0, 0.5), 0.033);
    CHECK_FALSE(meter.view().clipped);

    meter.update(level(db_to_gain(0.5), 0.5), 0.033);
    CHECK(meter.view().clipped);
    CHECK(meter.view().left.peak_db == Approx(0.5));
    // It stays, however long the signal is quiet, until cleared.
    meter.update(level(0.0, 0.0), 120.0);
    CHECK(meter.view().clipped);
    meter.reset_clip();
    CHECK_FALSE(meter.view().clipped);
    // On the right channel alone, too.
    meter.update({.peak_left = 0.1, .peak_right = 2.0}, 0.033);
    CHECK(meter.view().clipped);
}

TEST_CASE("The scale runs from the floor to above 0 dB", "[app][MIX-5][SIG-2]")
{
    CHECK(MeterModel::fraction(-inf) == 0.0);
    CHECK(MeterModel::fraction(MeterModel::floor_db) == 0.0);
    CHECK(MeterModel::fraction(MeterModel::floor_db - 30.0) == 0.0);
    CHECK(MeterModel::fraction(MeterModel::ceiling_db) == 1.0);
    CHECK(MeterModel::fraction(MeterModel::ceiling_db + 10.0) == 1.0);
    // 0 dB is below the top: levels above it have room on the scale.
    CHECK(MeterModel::ceiling_db > 0.0);
    CHECK(MeterModel::fraction(0.0) < 1.0);
    CHECK(MeterModel::fraction(0.0) > MeterModel::fraction(-6.0));
    CHECK(MeterModel::fraction(6.0) > MeterModel::fraction(0.0));
}

TEST_CASE("The mixer model's meters read the engine", "[app][MIX-5][MIX-7][SIG-2]")
{
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 2};
    project.set_launch_quantization(evenflow::engine::LaunchQuantization::none());
    const auto loud = evenflow::test::add_unity_track(project, "Loud");
    const auto quiet = evenflow::test::add_unity_track(project, "Quiet");
    const auto loud_file =
        sources.write("loud.wav", float_wav_file(48000, {std::vector<float>(96000, 2.0f)}));
    const auto quiet_file =
        sources.write("quiet.wav", float_wav_file(48000, {std::vector<float>(96000, 0.25f)}));
    const auto loud_clip = project.import_audio_clip(loud, 0, loud_file).id;
    (void)project.import_audio_clip(quiet, 0, quiet_file);

    Engine engine;
    engine.update(project);
    ProjectEditor editor(project, engine);
    MixerModel mixer(editor, engine);
    OfflineRenderer renderer(engine, stereo);

    // Before anything plays, nothing shows.
    mixer.poll_meters(0.033);
    CHECK(mixer.track_meter(0).left.peak_db == -inf);
    CHECK_FALSE(mixer.track_meter(0).clipped);

    REQUIRE(engine.launch_clip(loud, loud_clip));
    (void)renderer.render(20000);
    mixer.poll_meters(0.033);

    // +6 dBFS (2.0 is 6.02 dB) reads as +6 dB, and clips, on the loud track and
    // on Main; the quiet track, which never plays, does not.
    CHECK(mixer.track_meter(0).left.peak_db == Approx(6.0206).margin(0.001));
    CHECK(mixer.track_meter(0).clipped);
    CHECK(mixer.track_meter(0).left.rms_db == Approx(6.0206).margin(0.001));
    CHECK(mixer.main_meter().left.peak_db == Approx(6.0206).margin(0.001));
    CHECK(mixer.main_meter().right.peak_db == Approx(6.0206).margin(0.001));
    CHECK(mixer.main_meter().clipped);
    CHECK(mixer.track_meter(1).left.peak_db == -inf);
    CHECK_FALSE(mixer.track_meter(1).clipped);

    // The clip indicator is cleared per meter.
    mixer.reset_clip(0);
    CHECK_FALSE(mixer.track_meter(0).clipped);
    CHECK(mixer.main_meter().clipped);
    mixer.reset_main_clip();
    CHECK_FALSE(mixer.main_meter().clipped);

    // Out of range: no such meter.
    CHECK_THROWS_AS((void)mixer.track_meter(2), std::out_of_range);
}

TEST_CASE("The mixer model's meters follow the tracks as they are added", "[app][MIX-5]")
{
    TempFolder folder;
    Project project{folder.path(), 1};
    (void)project.add_audio_track("One");
    Engine engine;
    engine.update(project);
    ProjectEditor editor(project, engine);
    MixerModel mixer(editor, engine);
    mixer.poll_meters(0.033);
    CHECK_THROWS_AS((void)mixer.track_meter(1), std::out_of_range);
    (void)project.add_audio_track("Two");
    mixer.poll_meters(0.033);
    CHECK(mixer.track_meter(1).left.peak_db == -inf);
}

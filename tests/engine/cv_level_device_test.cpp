// SPDX-License-Identifier: AGPL-3.0-or-later

// The CV level device: the device a track holds that sends a voltage to one CV
// output (CV-20, CV-21), in the Project, and its output through the loopback
// device (CV-4, CV-5, CV-7).

#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

using evenflow::engine::DeviceId;
using evenflow::engine::Project;
using evenflow::engine::TrackId;

namespace {

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double inf = std::numeric_limits<double>::infinity();

} // namespace

TEST_CASE("A CV level device sits on any track and names one CV output", "[engine][CV-20]")
{
    Project project("cv-level-device-test", 2);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");

    CHECK(project.track(audio).cv_level_devices.empty());

    const DeviceId first = project.add_cv_level_device(audio);
    const DeviceId second = project.add_cv_level_device(midi, "Mod 1", 2.5);
    CHECK(first != second);
    REQUIRE(project.track(audio).cv_level_devices.size() == 1);
    REQUIRE(project.track(midi).cv_level_devices.size() == 1);

    // A new device has no output yet, and sends 0 V.
    CHECK(project.track(audio).cv_level_devices[0].output == std::nullopt);
    CHECK(project.track(audio).cv_level_devices[0].level_volts == 0.0);
    CHECK(project.track(midi).cv_level_devices[0].output == "Mod 1");
    CHECK(project.track(midi).cv_level_devices[0].level_volts == 2.5);

    project.set_cv_level_output(audio, first, "Pitch");
    project.set_cv_level(audio, first, -3.25);
    CHECK(project.track(audio).cv_level_devices[0].output == "Pitch");
    CHECK(project.track(audio).cv_level_devices[0].level_volts == -3.25);
    project.set_cv_level_output(audio, first, std::nullopt);
    CHECK(project.track(audio).cv_level_devices[0].output == std::nullopt);

    // A track can hold several, each for its own output.
    const DeviceId third = project.add_cv_level_device(audio, "Gate");
    CHECK(project.track(audio).cv_level_devices.size() == 2);
    project.remove_cv_level_device(audio, first);
    REQUIRE(project.track(audio).cv_level_devices.size() == 1);
    CHECK(project.track(audio).cv_level_devices[0].id == third);
}

TEST_CASE("The CV level device refuses what it cannot hold", "[engine][CV-20]")
{
    Project project("cv-level-device-test", 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_cv_level_device(track, "A", 1.0);

    CHECK_THROWS_AS(project.set_cv_level(track, device, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(project.set_cv_level(track, device, inf), std::invalid_argument);
    CHECK_THROWS_AS(project.add_cv_level_device(track, "A", not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(project.set_cv_level_output(track, device, ""), std::invalid_argument);
    CHECK_THROWS_AS(project.set_cv_level(track, DeviceId{999}, 1.0), std::out_of_range);
    CHECK_THROWS_AS(project.set_cv_level(TrackId{999}, device, 1.0), std::out_of_range);
    CHECK_THROWS_AS(project.remove_cv_level_device(track, DeviceId{999}), std::out_of_range);
    CHECK_THROWS_AS(project.add_cv_level_device(TrackId{999}), std::out_of_range);
    // Nothing changed.
    CHECK(project.track(track).cv_level_devices.size() == 1);
    CHECK(project.track(track).cv_level_devices[0].level_volts == 1.0);
    CHECK(project.track(track).cv_level_devices[0].output == "A");
}

TEST_CASE("A duplicated track gets its own copy of its CV level devices", "[engine][CV-20]")
{
    Project project("cv-level-device-test", 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_cv_level_device(track, "A", 1.5);

    const TrackId copy = project.duplicate_track(track);
    REQUIRE(project.track(copy).cv_level_devices.size() == 1);
    const auto& copied = project.track(copy).cv_level_devices[0];
    CHECK(copied.id != device);
    CHECK(copied.output == "A");
    CHECK(copied.level_volts == 1.5);

    // They are separate devices from then on.
    project.set_cv_level(copy, copied.id, 4.0);
    CHECK(project.track(track).cv_level_devices[0].level_volts == 1.5);

    // Removing a track takes its devices.
    project.remove_track(copy);
    CHECK(project.track(track).cv_level_devices.size() == 1);
}

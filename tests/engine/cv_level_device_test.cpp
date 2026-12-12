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

using evenflow::engine::CvLevelDevice;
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

    CHECK(project.track(audio).devices_of<CvLevelDevice>().empty());

    const DeviceId first = project.add_device(audio, CvLevelDevice{});
    const DeviceId second =
        project.add_device(midi, CvLevelDevice{.output = "Mod 1", .level_volts = 2.5});
    CHECK(first != second);
    REQUIRE(project.track(audio).devices_of<CvLevelDevice>().size() == 1);
    REQUIRE(project.track(midi).devices_of<CvLevelDevice>().size() == 1);

    // A new device has no output yet, and sends 0 V.
    CHECK(project.track(audio).devices_of<CvLevelDevice>()[0]->output == std::nullopt);
    CHECK(project.track(audio).devices_of<CvLevelDevice>()[0]->level_volts == 0.0);
    CHECK(project.track(midi).devices_of<CvLevelDevice>()[0]->output == "Mod 1");
    CHECK(project.track(midi).devices_of<CvLevelDevice>()[0]->level_volts == 2.5);

    project.set_device(audio, first, &CvLevelDevice::output, "Pitch");
    project.set_device(audio, first, &CvLevelDevice::level_volts, -3.25);
    CHECK(project.track(audio).devices_of<CvLevelDevice>()[0]->output == "Pitch");
    CHECK(project.track(audio).devices_of<CvLevelDevice>()[0]->level_volts == -3.25);
    project.set_device(audio, first, &CvLevelDevice::output, std::nullopt);
    CHECK(project.track(audio).devices_of<CvLevelDevice>()[0]->output == std::nullopt);

    // A track can hold several, each for its own output.
    const DeviceId third = project.add_device(audio, CvLevelDevice{.output = "Gate"});
    CHECK(project.track(audio).devices_of<CvLevelDevice>().size() == 2);
    project.remove_device(audio, first);
    REQUIRE(project.track(audio).devices_of<CvLevelDevice>().size() == 1);
    CHECK(project.track(audio).devices_of<CvLevelDevice>()[0]->id == third);
}

TEST_CASE("The CV level device refuses what it cannot hold", "[engine][CV-20]")
{
    Project project("cv-level-device-test", 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_device(track,
                                               CvLevelDevice{.output = "A", .level_volts = 1.0});

    CHECK_THROWS_AS(project.set_device(track, device, &CvLevelDevice::level_volts, not_a_number),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_device(track, device, &CvLevelDevice::level_volts, inf),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(track, CvLevelDevice{.level_volts = not_a_number}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_device(track, device, &CvLevelDevice::output, ""),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_device(track, DeviceId{999}, &CvLevelDevice::level_volts, 1.0),
                    std::out_of_range);
    CHECK_THROWS_AS(project.set_device(TrackId{999}, device, &CvLevelDevice::level_volts, 1.0),
                    std::out_of_range);
    CHECK_THROWS_AS(project.remove_device(track, DeviceId{999}), std::out_of_range);
    CHECK_THROWS_AS(project.add_device(TrackId{999}, CvLevelDevice{}), std::out_of_range);
    // Nothing changed.
    CHECK(project.track(track).devices_of<CvLevelDevice>().size() == 1);
    CHECK(project.track(track).devices_of<CvLevelDevice>()[0]->level_volts == 1.0);
    CHECK(project.track(track).devices_of<CvLevelDevice>()[0]->output == "A");
}

TEST_CASE("A duplicated track gets its own copy of its CV level devices", "[engine][CV-20]")
{
    Project project("cv-level-device-test", 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_device(track,
                                               CvLevelDevice{.output = "A", .level_volts = 1.5});

    const TrackId copy = project.duplicate_track(track);
    REQUIRE(project.track(copy).devices_of<CvLevelDevice>().size() == 1);
    const auto& copied = *project.track(copy).devices_of<CvLevelDevice>()[0];
    CHECK(copied.id != device);
    CHECK(copied.output == "A");
    CHECK(copied.level_volts == 1.5);

    // They are separate devices from then on.
    project.set_device(copy, copied.id, &CvLevelDevice::level_volts, 4.0);
    CHECK(project.track(track).devices_of<CvLevelDevice>()[0]->level_volts == 1.5);

    // Removing a track takes its devices.
    project.remove_track(copy);
    CHECK(project.track(track).devices_of<CvLevelDevice>().size() == 1);
}

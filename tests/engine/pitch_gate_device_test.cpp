// SPDX-License-Identifier: AGPL-3.0-or-later

// The pitch and gate device: the Instrument a MIDI Track may hold in place of a
// plugin, in the Project (CV-10..CV-14), and its undo snapshots (PRJ-30). Its
// voltages through the loopback device are in pitch_gate_output_test.cpp.

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

using namespace evenflow::engine;

namespace {

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

PluginInfo synth()
{
    PluginInfo info;
    info.format = PluginFormat::clap;
    info.file = "/plugins/synth.clap";
    info.id = "org.test.synth";
    info.name = "Synth";
    info.features = {"instrument"};
    return info;
}

} // namespace

TEST_CASE("A MIDI Track takes a pitch and gate device with the defaults and no outputs",
          "[engine][CV-10][CV-11][CV-12][CV-13][CV-14]")
{
    Project project("pitch-gate-device-test", 1);
    const TrackId midi = project.add_midi_track("Notes");
    CHECK_FALSE(project.track(midi).pitch_gate.has_value());

    const DeviceId id = project.set_pitch_gate_device(midi);
    REQUIRE(project.track(midi).pitch_gate.has_value());
    const PitchGateDevice& device = *project.track(midi).pitch_gate;
    CHECK(device.id == id);
    // One voice, with nothing assigned: an unassigned output is not sent.
    REQUIRE(device.voices.size() == 1);
    CHECK_FALSE(device.voices[0].pitch.has_value());
    CHECK_FALSE(device.voices[0].gate.has_value());
    CHECK_FALSE(device.voices[0].velocity.has_value());
    CHECK(device.reference_note == 60);
    CHECK(device.transpose == 0);
    CHECK(device.fine_tune_cents == 0.0);
    CHECK(device.bend_range == 2.0);
    CHECK(device.gate_volts == 5.0);
    CHECK(device.retrigger_ms == 2.0);
    CHECK(device.velocity_max_volts == 5.0);
}

TEST_CASE("The pitch and gate device's outputs and settings are set and kept",
          "[engine][CV-10][CV-11][CV-12][CV-13][CV-14]")
{
    Project project("pitch-gate-device-test", 1);
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.set_pitch_gate_device(midi);

    project.set_pitch_gate_output(midi, 0, PitchGateOutput::pitch, "Pitch");
    project.set_pitch_gate_output(midi, 0, PitchGateOutput::gate, "Gate");
    project.set_pitch_gate_output(midi, 0, PitchGateOutput::velocity, "Vel");
    project.set_pitch_gate_reference_note(midi, 48);
    project.set_pitch_gate_transpose(midi, -48);
    project.set_pitch_gate_fine_tune(midi, 100.0);
    project.set_pitch_gate_bend_range(midi, 12.0);
    project.set_pitch_gate_gate_volts(midi, 10.0);
    project.set_pitch_gate_retrigger(midi, 0.0);
    project.set_pitch_gate_velocity_max(midi, 10.0);
    const PitchGateDevice& device = *project.track(midi).pitch_gate;
    CHECK(device.voices[0].pitch == "Pitch");
    CHECK(device.voices[0].gate == "Gate");
    CHECK(device.voices[0].velocity == "Vel");
    CHECK(device.reference_note == 48);
    CHECK(device.transpose == -48);
    CHECK(device.fine_tune_cents == 100.0);
    CHECK(device.bend_range == 12.0);
    CHECK(device.gate_volts == 10.0);
    CHECK(device.retrigger_ms == 0.0);
    CHECK(device.velocity_max_volts == 10.0);

    // An output is unassigned again by giving it none.
    project.set_pitch_gate_output(midi, 0, PitchGateOutput::velocity, std::nullopt);
    CHECK_FALSE(project.track(midi).pitch_gate->voices[0].velocity.has_value());

    // The limits are in range at both ends.
    project.set_pitch_gate_reference_note(midi, 0);
    project.set_pitch_gate_reference_note(midi, 127);
    project.set_pitch_gate_transpose(midi, 48);
    project.set_pitch_gate_fine_tune(midi, -100.0);
    project.set_pitch_gate_bend_range(midi, 0.0);
    project.set_pitch_gate_gate_volts(midi, 1.0);
    project.set_pitch_gate_velocity_max(midi, 0.1);
}

TEST_CASE("The pitch and gate device refuses what it cannot hold", "[engine][CV-10][CV-11]")
{
    Project project("pitch-gate-device-test", 1);
    const TrackId midi = project.add_midi_track("Notes");
    const TrackId audio = project.add_audio_track("Audio");
    (void)project.set_pitch_gate_device(midi);
    project.set_pitch_gate_output(midi, 0, PitchGateOutput::pitch, "Pitch");
    const PitchGateDevice before = *project.track(midi).pitch_gate;

    CHECK_THROWS_AS(project.set_pitch_gate_output(midi, 0, PitchGateOutput::gate, ""),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_reference_note(midi, -1), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_reference_note(midi, 128), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_transpose(midi, 49), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_transpose(midi, -49), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_fine_tune(midi, 100.5), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_fine_tune(midi, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_bend_range(midi, -1.0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_bend_range(midi, 49.0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_gate_volts(midi, 0.9), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_gate_volts(midi, 10.1), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_gate_volts(midi, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_retrigger(midi, -0.5), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_retrigger(midi, 101.0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_velocity_max(midi, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_velocity_max(midi, 10.5), std::invalid_argument);
    // Nothing changed.
    CHECK(*project.track(midi).pitch_gate == before);

    // Only a MIDI Track has an Instrument position; a track without the
    // device, a missing track or a missing voice is not found.
    CHECK_THROWS_AS(project.set_pitch_gate_device(audio), std::invalid_argument);
    CHECK_THROWS_AS(project.set_pitch_gate_device(TrackId{999}), std::out_of_range);
    CHECK_THROWS_AS(project.set_pitch_gate_transpose(audio, 1), std::out_of_range);
    CHECK_THROWS_AS(project.set_pitch_gate_transpose(TrackId{999}, 1), std::out_of_range);
    CHECK_THROWS_AS(project.set_pitch_gate_output(midi, 1, PitchGateOutput::pitch, "A"),
                    std::out_of_range);
    CHECK_NOTHROW(project.remove_pitch_gate_device(audio));
    CHECK_THROWS_AS(project.remove_pitch_gate_device(TrackId{999}), std::out_of_range);
}

TEST_CASE("A MIDI Track holds a plugin Instrument or the pitch and gate device, never both",
          "[engine][CV-10][PLG-4]")
{
    Project project("pitch-gate-device-test", 1);
    const TrackId midi = project.add_midi_track("Notes");

    (void)project.set_instrument(midi, synth());
    REQUIRE(project.track(midi).instrument.has_value());
    // The device takes the plugin's place...
    (void)project.set_pitch_gate_device(midi);
    CHECK(project.track(midi).pitch_gate.has_value());
    CHECK_FALSE(project.track(midi).instrument.has_value());

    // ...and a plugin takes the device's.
    const DeviceId plugin = project.set_instrument(midi, synth());
    CHECK_FALSE(project.track(midi).pitch_gate.has_value());
    REQUIRE(project.track(midi).instrument.has_value());
    CHECK(project.track(midi).instrument->id == plugin);

    // An Instrument that is refused leaves what was there.
    (void)project.set_pitch_gate_device(midi);
    PluginInfo effect = synth();
    effect.features = {"audio-effect"};
    CHECK_THROWS_AS(project.set_instrument(midi, effect), std::invalid_argument);
    CHECK(project.track(midi).pitch_gate.has_value());

    // Removing the plugin does not touch the device, and removing the device
    // leaves the Instrument position empty.
    project.remove_instrument(midi);
    CHECK(project.track(midi).pitch_gate.has_value());
    project.remove_pitch_gate_device(midi);
    CHECK_FALSE(project.track(midi).pitch_gate.has_value());
    CHECK_FALSE(project.track(midi).instrument.has_value());
}

TEST_CASE("A duplicated track gets its own pitch and gate device", "[engine][CV-10]")
{
    Project project("pitch-gate-device-test", 1);
    const TrackId midi = project.add_midi_track("Notes");
    const DeviceId device = project.set_pitch_gate_device(midi);
    project.set_pitch_gate_output(midi, 0, PitchGateOutput::pitch, "Pitch");
    project.set_pitch_gate_transpose(midi, 7);

    const TrackId copy = project.duplicate_track(midi);
    REQUIRE(project.track(copy).pitch_gate.has_value());
    const PitchGateDevice& copied = *project.track(copy).pitch_gate;
    CHECK(copied.id != device);
    CHECK(copied.voices[0].pitch == "Pitch");
    CHECK(copied.transpose == 7);

    project.set_pitch_gate_transpose(copy, -7);
    CHECK(project.track(midi).pitch_gate->transpose == 7);
}

TEST_CASE("Restoring a snapshot puts the pitch and gate device back", "[engine][CV-10][PRJ-30]")
{
    Project project("pitch-gate-device-test", 1);
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.set_pitch_gate_device(midi);
    project.set_pitch_gate_output(midi, 0, PitchGateOutput::gate, "Gate");
    const ProjectSnapshot before = project.snapshot();
    const PitchGateDevice device = *project.track(midi).pitch_gate;

    project.set_pitch_gate_output(midi, 0, PitchGateOutput::gate, "Elsewhere");
    project.set_pitch_gate_bend_range(midi, 7.0);
    const ProjectSnapshot edited = project.snapshot(&before);
    CHECK_FALSE(edited == before);
    project.remove_pitch_gate_device(midi);
    CHECK_FALSE(project.track(midi).pitch_gate.has_value());

    project.restore(before);
    CHECK(project.track(midi).pitch_gate == device);
    project.restore(edited);
    CHECK(project.track(midi).pitch_gate->voices[0].gate == "Elsewhere");
    CHECK(project.track(midi).pitch_gate->bend_range == 7.0);
}

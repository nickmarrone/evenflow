// SPDX-License-Identifier: AGPL-3.0-or-later

// The expression of single notes as voltages (MPE-7): what the pitch and gate device does with
// it, and each note's own as CV. Through the loopback device (TEST-2).

#include "../support/device.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/note_curves.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_inputs;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using Kind = NoteExpressionKind;

namespace {

constexpr std::uint32_t block = 64;
constexpr double span = 10.0;
constexpr double cent = 1.0 / 1200.0; // in volts

struct Rig {
    TempFolder folder;
    Project project{folder.path(), 2};
    TrackId track = project.add_midi_track("Keys");
    TrackId audio = project.add_audio_track("Audio");
    DeviceId level = project.add_device(audio, CvLevelDevice{.output = "Level"});
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, {.sample_rate = 48'000.0,
                                .max_block_frames = block,
                                .input_channels = 10, // what the Tap hears
                                .output_channels = 10,
                                .midi_input_ports = 1}};

    Rig()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_input(track, MidiInputSource{.monitor = InputMonitor::on});
        set_midi_inputs(engine, {{.name = "Keys", .mpe = true}});
        std::vector<CvOutput> outputs;
        for (const char* name : {"P1", "P2", "P3", "P4", "Pressure", "Slide", "Level"}) {
            outputs.push_back({name, static_cast<std::uint32_t>(2 + outputs.size()), span});
        }
        set_cv_outputs(engine, std::move(outputs));
    }
    ~Rig() { device.stop(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    [[nodiscard]] double volts(std::size_t output, std::size_t frame) const
    {
        return span * static_cast<double>(tap.output(2 + output, frame));
    }
};
constexpr std::size_t pressure_out = 4;
constexpr std::size_t slide_out = 5;
constexpr std::size_t level_out = 6;

} // namespace

TEST_CASE("Each of four voices of the modular has its own bend, within a cent",
          "[engine][cv][MPE-7][MPE-1][TEST-28]")
{
    Rig rig;
    (void)rig.project.add_device(
        rig.track,
        PitchGateDevice{.voices = {{.pitch = "P1"}, {.pitch = "P2"}, {.pitch = "P3"}, {.pitch = "P4"}}});
    rig.engine.update(rig.project);
    const std::vector<double> bends{1.0, -2.0, 7.0, 0.0}; // in semitones, of 48
    for (std::uint8_t n = 0; n < 4; ++n) {
        const auto channel = static_cast<std::uint8_t>(n + 1);
        rig.device.send_midi(0, 100U + n, MidiMessage::note_on(channel, static_cast<std::uint8_t>(60 + 3 * n), 100));
    }
    for (std::uint8_t n = 0; n < 4; ++n) {
        rig.device.send_midi(
            0, 2000, MidiMessage::pitch_bend(static_cast<std::uint8_t>(n + 1),
                                             MidiMessage::no_bend
                                                 + static_cast<int>(std::lround(
                                                     bends[n] / 48.0 * 8192.0))));
    }
    rig.device.step(4000);
    for (std::size_t n = 0; n < 4; ++n) {
        CAPTURE(n);
        const double note = 3.0 * static_cast<double>(n) / 12.0;
        CHECK(std::abs(rig.volts(n, 1500) - note) < cent);
        CHECK(std::abs(rig.volts(n, 3000) - (note + bends[n] / 12.0)) < cent);
    }
}

TEST_CASE("A voice sends its note's Pressure and Slide to outputs of their own",
          "[engine][cv][MPE-7]")
{
    Rig rig;
    (void)rig.project.add_device(
        rig.track, PitchGateDevice{.voices = {{.pressure = "Pressure", .slide = "Slide"}},
                                   .velocity_max_volts = 8.0});
    rig.engine.update(rig.project);
    rig.device.send_midi(0, 100, MidiMessage::note_on(1, 60, 100));
    rig.device.send_midi(0, 1000, MidiMessage::channel_pressure(1, 127));
    rig.device.send_midi(0, 1500, MidiMessage::control_change(1, 74, 0));
    // Another note of the one voice has its own, and then it goes back to the first.
    rig.device.send_midi(0, 2000, MidiMessage::note_on(2, 64, 100));
    rig.device.send_midi(0, 3000, MidiMessage::note_off(2, 64));
    rig.device.step(4000);
    CHECK(rig.volts(pressure_out, 900) == Approx(0.0).margin(1e-5));
    CHECK(rig.volts(slide_out, 900) == Approx(4.0).margin(1e-5));
    CHECK(rig.volts(pressure_out, 1400) == Approx(8.0).margin(0.01));
    CHECK(rig.volts(slide_out, 1900) == Approx(0.0).margin(0.01));
    CHECK(rig.volts(pressure_out, 2500) == Approx(0.0).margin(1e-5));
    CHECK(rig.volts(slide_out, 2500) == Approx(4.0).margin(1e-5));
    CHECK(rig.volts(pressure_out, 3500) == Approx(8.0).margin(0.01));
}

TEST_CASE("What each note has of its own is CV", "[engine][cv][MPE-7][VOX-2]")
{
    Rig rig;
    const auto shown = [&rig](NoteValue value, double strength, std::size_t frame) {
        (void)rig.project.add_offset(NoteValueSource{.track = rig.track, .value = value},
                                     CvLevelDestination{rig.level}, strength);
        const ClipId clip = rig.project.create_midi_clip(rig.track, 0).id;
        rig.project.add_midi_note(
            clip, {.pitch = 60,
                   .length = ticks_per_quarter_note / 2, // 12 000 frames
                   .release = 127,
                   .curves = NoteCurves()
                                 .with(Kind::bend, {{.tick = 0, .value = 12.0}})
                                 .with(Kind::pressure, {{.tick = 0, .value = 0.5}})
                                 .with(Kind::slide, {{.tick = 0, .value = 1.0}})});
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.launch_clip(rig.track, clip));
        rig.device.step(20'000);
        return rig.volts(level_out, frame);
    };
    // A quarter of the way the level can go, which is 20 V: 5 V for all of it.
    SECTION("Bend, an octave a volt")
    {
        CHECK(shown(NoteValue::bend, 0.25, 6'000) == Approx(1.0).margin(0.01));
    }
    SECTION("Pressure") { CHECK(shown(NoteValue::pressure, 0.25, 6'000) == Approx(2.5).margin(0.01)); }
    SECTION("Slide") { CHECK(shown(NoteValue::slide, 0.25, 6'000) == Approx(5.0).margin(0.01)); }
    SECTION("nothing of its release while it is held")
    {
        CHECK(shown(NoteValue::release, 0.25, 6'000) == Approx(0.0).margin(0.01));
    }
}

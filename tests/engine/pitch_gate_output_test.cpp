// SPDX-License-Identifier: AGPL-3.0-or-later

// The pitch and gate device's voltages through the engine, observed through the
// loopback device (TEST-2): every sample of a test clip's pitch, gate and
// velocity, through the span and calibration of the CV outputs it is assigned
// to (CV-10..CV-14, CV-16, CV-2..CV-5, CV-7).
//
// At 120 BPM and 48 kHz a frame is 3.36 ticks, so a multiple of 25 frames is
// a whole number of ticks: the clips below put their notes on such frames, and
// every voltage is compared with the sample that is due on exactly that frame.

#include "device_helpers.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::CvLevelDevice;
using evenflow::engine::CvOutput;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::InputMonitor;
using evenflow::engine::MidiInputSource;
using evenflow::engine::MidiMessage;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::PitchGateDevice;
using evenflow::engine::PitchGateVoiceOutputs;
using evenflow::engine::PitchTable;
using evenflow::engine::Problem;
using evenflow::engine::ProblemKind;
using evenflow::engine::Project;
using evenflow::engine::Tick;
using evenflow::engine::TrackId;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

namespace {

constexpr std::uint32_t block_frames = 64;
// Main on outputs 0 and 1, then the CV outputs "Pitch", "Gate" and "Vel" on
// 2, 3 and 4.
constexpr std::size_t pitch_channel = 2;
constexpr std::size_t gate_channel = 3;
constexpr std::size_t velocity_channel = 4;
const AudioFormat format{.sample_rate = 48000.0,
                         .max_block_frames = block_frames,
                         .input_channels = 5,
                         .output_channels = 5,
                         .midi_output_ports = 1,
                         .midi_input_ports = 1};

// The tick that falls on `frame` at 120 BPM and 48 kHz, for a multiple of 25
// frames.
constexpr Tick tick_at(std::int64_t frame)
{
    return frame * 336 / 100;
}

// A volts value as the sample a 10 V span gives for it.
constexpr float sample(double volts)
{
    return static_cast<float>(volts / 10.0);
}

// A Project with a MIDI Track holding the pitch and gate device, sending its
// pitch to "Pitch", its gate to "Gate" and its velocity to "Vel" (each 10 V
// span), with an engine and the loopback device around it.
struct Rig {
    Rig() : project(folder.path(), 2), track(project.add_midi_track("Bass"))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        (void)project.add_device(track, PitchGateDevice{});
        set_pitch_gate_output(project, track, &PitchGateVoiceOutputs::pitch, "Pitch");
        set_pitch_gate_output(project, track, &PitchGateVoiceOutputs::gate, "Gate");
        set_pitch_gate_output(project, track, &PitchGateVoiceOutputs::velocity, "Vel");
        set_cv_outputs(engine, {{"Pitch", 2, 10.0}, {"Gate", 3, 10.0}, {"Vel", 4, 10.0}});
        set_midi_outputs(engine, {{"Synth"}});
    }
    ~Rig() { device.stop(); }

    // A clip in Scene 0 with these notes, which the engine plays once handed
    // the Project.
    void clip(const std::vector<MidiNote>& notes)
    {
        clip_ = project.create_midi_clip(track, 0).id;
        for (const MidiNote& note : notes) {
            project.add_midi_note(project.clip_at(track, 0), note);
        }
    }
    void update() { engine.update(project); }
    void launch()
    {
        update();
        REQUIRE(engine.launch_clip(track, clip_));
    }
    // Runs until `frames` frames of output have come back through the loopback.
    void run(std::size_t frames) { device.step(frames + block_frames); }

    // How many of the frames [from, to) of output `c` differ from `value`.
    [[nodiscard]] std::size_t count_not(std::size_t c, std::size_t from, std::size_t to,
                                        float value) const
    {
        std::size_t count = 0;
        for (std::size_t n = from; n < to; ++n) {
            if (tap.output(c, n) != value) {
                ++count;
            }
        }
        return count;
    }
    [[nodiscard]] bool all(std::size_t c, std::size_t from, std::size_t to, float value) const
    {
        return count_not(c, from, to, value) == 0;
    }

    TempFolder folder;
    Project project;
    TrackId track;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, format};
    ClipId clip_{};
};

MidiNote note(std::uint8_t pitch, std::int64_t from_frame, std::int64_t to_frame,
              std::uint8_t velocity = 100)
{
    return MidiNote{.pitch = pitch,
                    .start = tick_at(from_frame),
                    .length = tick_at(to_frame) - tick_at(from_frame),
                    .velocity = velocity};
}

} // namespace

TEST_CASE("Pitch is 1 V per octave from the reference note, on every sample",
          "[engine][CV-11][CV-5][CV-2]")
{
    Rig rig;
    // The reference note is 0 V, an octave up +1 V, an octave down -1 V, and a
    // semitone 1/12 V. Each note is followed by a rest in which the pitch holds.
    rig.clip({note(60, 0, 500), note(72, 1000, 1500), note(48, 2000, 2500), note(84, 3000, 3500),
              note(61, 4000, 4500), note(127, 5000, 5500), note(0, 6000, 6500)});
    rig.launch();
    rig.run(7000);

    const auto check = [&](std::size_t from, std::size_t to, double volts) {
        INFO("frames " << from << " to " << to << ", " << volts << " V");
        CHECK(rig.all(pitch_channel, from, to, sample(volts)));
    };
    check(0, 1000, 0.0);
    check(1000, 2000, 1.0);
    check(2000, 3000, -1.0);
    check(3000, 4000, 2.0);
    check(4000, 5000, 1.0 / 12.0);
    check(5000, 6000, 67.0 / 12.0);
    check(6000, 7000, -5.0);
    // 0.1 is not 1/12: the value is the sample, not an approximation of it.
    CHECK(rig.tap.output(pitch_channel, 1000) == 0.1f);
}

TEST_CASE("The reference note, transpose and fine tune offset the pitch",
          "[engine][CV-11]")
{
    struct Case {
        std::uint8_t reference;
        int transpose;
        double fine_tune;
        double semitones; // MIDI note 60 sounds this far above 0 V
    };
    const auto c = GENERATE(Case{60, 0, 0.0, 0.0}, Case{48, 0, 0.0, 12.0},
                            Case{72, 0, 0.0, -12.0}, Case{60, 12, 0.0, 12.0},
                            Case{60, -48, 0.0, -48.0}, Case{60, 48, 0.0, 48.0},
                            Case{60, 0, 100.0, 1.0}, Case{60, 0, -50.0, -0.5},
                            Case{60, 0, 12.5, 0.125}, Case{36, -12, 25.0, 12.25},
                            Case{0, 0, 0.0, 60.0}, Case{127, 0, 0.0, -67.0});
    CAPTURE(int{c.reference}, c.transpose, c.fine_tune);
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::reference_note, c.reference);
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::transpose, c.transpose);
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::fine_tune_cents, c.fine_tune);
    rig.clip({note(60, 100, 600)});
    rig.launch();
    rig.run(1000);
    // Until the first note the pitch is the reference note's, offset like any;
    // then the note, which holds after it ends.
    CHECK(rig.all(pitch_channel, 0, 100,
                  sample((static_cast<double>(c.transpose) + c.fine_tune / 100.0) / 12.0)));
    CHECK(rig.all(pitch_channel, 100, 1000, sample(c.semitones / 12.0)));
}

TEST_CASE("Pitch bend moves the pitch by up to its range", "[engine][CV-12]")
{
    struct Case {
        double range;
        double bend;
        double volts;
    };
    const auto c = GENERATE(Case{2.0, 1.0, 2.0 / 12.0}, Case{2.0, -1.0, -2.0 / 12.0},
                            Case{2.0, 0.5, 1.0 / 12.0}, Case{12.0, 1.0, 1.0},
                            Case{12.0, -1.0, -1.0}, Case{48.0, 0.25, 1.0},
                            Case{0.0, 1.0, 0.0}, Case{2.0, 0.0, 0.0},
                            // Beyond the range is held to it.
                            Case{12.0, 3.0, 1.0});
    CAPTURE(c.range, c.bend);
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::bend_range, c.range);
    rig.clip({note(60, 0, 3000)});
    rig.launch();
    rig.run(1024);
    REQUIRE(rig.all(pitch_channel, 0, 1024, sample(0.0)));

    // The bend takes effect from the first frame of the next block, with no
    // smoothing (CV-5).
    REQUIRE(rig.engine.set_pitch_bend(rig.track, c.bend));
    rig.device.step(1024);
    if (c.bend == 0.0 || c.range == 0.0) {
        CHECK(rig.all(pitch_channel, 1024, 2048, sample(0.0)));
    } else {
        std::size_t at = 1024;
        while (at < 2048 && rig.tap.output(pitch_channel, at) == sample(0.0)) {
            ++at;
        }
        CHECK(at % block_frames == 0);
        CHECK(at <= 1024 + 2 * block_frames);
        CHECK(rig.all(pitch_channel, at, 2048, sample(c.volts)));
    }

    // It holds after the note ends, as the pitch does, and goes with the next.
    rig.device.step(2048);
    CHECK(rig.all(pitch_channel, 3200, 4000, sample(c.volts)));
    CHECK_FALSE(rig.engine.set_pitch_bend(rig.track, std::nan("")));
}

TEST_CASE("The gate is high at its level while a note is held", "[engine][CV-13]")
{
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::gate_volts, 8.0);
    rig.clip({note(60, 100, 600), note(64, 1000, 1500)});
    rig.launch();
    rig.run(2000);
    CHECK(rig.all(gate_channel, 0, 100, 0.0f));
    CHECK(rig.all(gate_channel, 100, 600, sample(8.0)));
    CHECK(rig.all(gate_channel, 600, 1000, 0.0f));
    CHECK(rig.all(gate_channel, 1000, 1500, sample(8.0)));
    CHECK(rig.all(gate_channel, 1500, 2000, 0.0f));
}

TEST_CASE("The gate level is 1 to 10 V, through the span", "[engine][CV-13][CV-2]")
{
    const double volts = GENERATE(1.0, 5.0, 10.0);
    CAPTURE(volts);
    Rig rig;
    set_cv_outputs(rig.engine, {{"Pitch", 2, 10.0}, {"Gate", 3, 5.0}, {"Vel", 4, 10.0}});
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::gate_volts, volts);
    rig.clip({note(60, 0, 500)});
    rig.launch();
    rig.run(1000);
    // A 5 V span: a gate of 10 V is beyond it and clips (CV-4).
    CHECK(rig.all(gate_channel, 0, 500, static_cast<float>(std::min(volts, 5.0) / 5.0)));
    CHECK(rig.engine.cv_clipping(3) == (volts > 5.0));
}

TEST_CASE("A clipped output goes on showing it for a while, through an edit", "[engine][CV-4][RT-2]")
{
    Rig rig;
    set_cv_outputs(rig.engine, {{"Pitch", 2, 10.0}, {"Gate", 3, 5.0}, {"Vel", 4, 10.0}});
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::gate_volts, 10.0);
    rig.clip({note(60, 0, 500)});
    rig.launch();
    rig.run(1000);
    REQUIRE(rig.engine.cv_clipping(3));

    // An edit replaces the render graph a moment after the last clipped
    // sample: the output still shows that it clipped.
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::retrigger_ms, 3.0);
    rig.update();
    rig.run(1000);
    CHECK(rig.engine.cv_clipping(3));
    // And stops showing it after a quarter of a second without clipping.
    rig.run(12000);
    CHECK_FALSE(rig.engine.cv_clipping(3));
}

TEST_CASE("A note pressed while another is held retriggers: the gate drops for the gap",
          "[engine][CV-13][CV-16]")
{
    // The retrigger gap in frames, from milliseconds at 48 kHz.
    struct Case {
        double ms;
        std::size_t frames;
    };
    const auto c = GENERATE(Case{2.0, 96}, Case{5.0, 240}, Case{0.0, 0});
    CAPTURE(c.ms);
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::retrigger_ms, c.ms);
    rig.clip({note(60, 0, 3000), note(64, 1000, 2000)});
    rig.launch();
    rig.run(4000);

    // Low for exactly the gap from the new note's frame, then high again; with
    // a gap of 0 it never drops.
    CHECK(rig.all(gate_channel, 0, 1000, sample(5.0)));
    CHECK(rig.all(gate_channel, 1000, 1000 + c.frames, 0.0f));
    CHECK(rig.all(gate_channel, 1000 + c.frames, 3000, sample(5.0)));
    CHECK(rig.all(gate_channel, 3000, 4000, 0.0f));
    // The pitch moves on the new note's own frame, whatever the gap.
    CHECK(rig.all(pitch_channel, 0, 1000, sample(0.0)));
    CHECK(rig.all(pitch_channel, 1000, 2000, sample(4.0 / 12.0)));
}

TEST_CASE("Releasing a note returns to the one still held, with no gap in the gate",
          "[engine][CV-16][CV-13]")
{
    Rig rig;
    // 60 is held throughout; 64 is pressed over it and released, and so is 67
    // over both.
    rig.clip({note(60, 0, 4000), note(64, 1000, 3000), note(67, 1500, 2000)});
    rig.launch();
    rig.run(5000);

    // Last-note priority: the pitch follows the latest note held.
    CHECK(rig.all(pitch_channel, 0, 1000, sample(0.0)));
    CHECK(rig.all(pitch_channel, 1000, 1500, sample(4.0 / 12.0)));
    CHECK(rig.all(pitch_channel, 1500, 2000, sample(7.0 / 12.0)));
    CHECK(rig.all(pitch_channel, 2000, 3000, sample(4.0 / 12.0)));
    CHECK(rig.all(pitch_channel, 3000, 4000, sample(0.0)));
    // The pitch holds after the last note ends.
    CHECK(rig.all(pitch_channel, 4000, 5000, sample(0.0)));

    // Each note pressed over a held one drops the gate for the gap (96 frames
    // at the default 2 ms); each return keeps it high.
    CHECK(rig.all(gate_channel, 0, 1000, sample(5.0)));
    CHECK(rig.all(gate_channel, 1000, 1096, 0.0f));
    CHECK(rig.all(gate_channel, 1096, 1500, sample(5.0)));
    CHECK(rig.all(gate_channel, 1500, 1596, 0.0f));
    CHECK(rig.all(gate_channel, 1596, 4000, sample(5.0)));
    CHECK(rig.all(gate_channel, 4000, 5000, 0.0f));
}

TEST_CASE("A note released inside the gap returns without touching it", "[engine][CV-16]")
{
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::retrigger_ms, 5.0); // 240 frames
    rig.clip({note(60, 0, 2000), note(64, 1000, 1100)});
    rig.launch();
    rig.run(3000);
    // The second note is over 100 frames in, in the middle of its gap: the
    // pitch is back at once and the gap runs its course.
    CHECK(rig.all(pitch_channel, 1000, 1100, sample(4.0 / 12.0)));
    CHECK(rig.all(pitch_channel, 1100, 2000, sample(0.0)));
    CHECK(rig.all(gate_channel, 1000, 1240, 0.0f));
    CHECK(rig.all(gate_channel, 1240, 2000, sample(5.0)));
}

TEST_CASE("Notes that follow one another directly retrigger", "[engine][CV-13]")
{
    struct Case {
        double ms;
        std::size_t frames;
    };
    const auto c = GENERATE(Case{2.0, 96}, Case{0.0, 0});
    CAPTURE(c.ms);
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::retrigger_ms, c.ms);
    // The first ends on the frame the second starts: the voice moves straight
    // from one to the other, and the envelope it drives must start again.
    rig.clip({note(60, 0, 1000), note(64, 1000, 2000), note(67, 2500, 3000)});
    rig.launch();
    rig.run(4000);
    CHECK(rig.all(gate_channel, 0, 1000, sample(5.0)));
    CHECK(rig.all(gate_channel, 1000, 1000 + c.frames, 0.0f));
    CHECK(rig.all(gate_channel, 1000 + c.frames, 2000, sample(5.0)));
    // A rest between two notes needs no gap of its own.
    CHECK(rig.all(gate_channel, 2000, 2500, 0.0f));
    CHECK(rig.all(gate_channel, 2500, 3000, sample(5.0)));
    CHECK(rig.all(gate_channel, 3000, 4000, 0.0f));
    CHECK(rig.all(pitch_channel, 1000, 2500, sample(4.0 / 12.0)));
    CHECK(rig.all(pitch_channel, 2500, 4000, sample(7.0 / 12.0)));
}

TEST_CASE("A note repeated straight after itself retriggers and keeps sounding", "[engine][CV-13]")
{
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::retrigger_ms, 2.0); // 96 frames
    // The second starts on the frame the first ends, on the same pitch: its
    // end and its start meet, and the second must still sound to its end.
    rig.clip({note(62, 0, 1000), note(62, 1000, 2000)});
    rig.launch();
    rig.run(3000);
    CHECK(rig.all(gate_channel, 0, 1000, sample(5.0)));
    CHECK(rig.all(gate_channel, 1000, 1096, 0.0f));
    CHECK(rig.all(gate_channel, 1096, 2000, sample(5.0)));
    CHECK(rig.all(gate_channel, 2000, 3000, 0.0f));
    CHECK(rig.all(pitch_channel, 0, 3000, sample(2.0 / 12.0)));
}

TEST_CASE("Velocity maps 1 to 127 onto 0 V up to its maximum, and holds", "[engine][CV-14]")
{
    const double maximum = GENERATE(5.0, 8.0, 10.0);
    CAPTURE(maximum);
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::velocity_max_volts, maximum);
    rig.clip({note(60, 0, 500, 1), note(60, 1000, 1500, 64), note(60, 2000, 2500, 127),
              note(60, 3000, 3500, 32)});
    rig.launch();
    rig.run(4000);
    CHECK(rig.all(velocity_channel, 0, 1000, sample(0.0)));
    CHECK(rig.all(velocity_channel, 1000, 2000, sample(maximum * 63.0 / 126.0)));
    CHECK(rig.all(velocity_channel, 2000, 3000, sample(maximum)));
    CHECK(rig.all(velocity_channel, 3000, 4000, sample(maximum * 31.0 / 126.0)));
    CHECK_FALSE(rig.engine.cv_clipping(4));
}

TEST_CASE("An output that is not assigned, or names no CV output, is not sent",
          "[engine][CV-10]")
{
    Rig rig;
    set_pitch_gate_output(rig.project, rig.track, &PitchGateVoiceOutputs::velocity, std::nullopt);
    set_pitch_gate_output(rig.project, rig.track, &PitchGateVoiceOutputs::gate, "Not marked");
    rig.clip({note(72, 0, 1000, 127)});
    rig.launch();
    rig.run(1500);
    // The pitch is sent; the others leave their channels at 0 V.
    CHECK(rig.all(pitch_channel, 0, 1500, sample(1.0)));
    CHECK(rig.all(gate_channel, 0, 1500, 0.0f));
    CHECK(rig.all(velocity_channel, 0, 1500, 0.0f));
    CHECK_FALSE(rig.engine.cv_clipping(3));
}

TEST_CASE("The device plays the track's notes: they are not sent to its MIDI output",
          "[engine][CV-10][TRK-12]")
{
    Rig rig;
    rig.project.set_track_midi_output(rig.track, MidiOutputTarget{.port = "Synth", .channel = 1});
    rig.clip({note(60, 0, 500)});
    rig.launch();
    rig.run(1000);
    CHECK(rig.all(gate_channel, 0, 500, sample(5.0)));
    CHECK(rig.device.midi_events(0).empty());
}

TEST_CASE("The voltages go through the output's calibration and span", "[engine][CV-3][CV-4][CV-10]")
{
    Rig rig;
    // "Pitch" really gives 0.2 V + 0.9 times what it is asked for; "Gate" is
    // an output of 1 V span.
    set_cv_outputs(rig.engine,
        {{"Pitch", 2, 10.0, {0.2, 0.9}, std::nullopt}, {"Gate", 3, 1.0}, {"Vel", 4, 10.0}});
    rig.clip({note(72, 0, 1000, 127), note(48, 2000, 3000, 1)});
    rig.launch();
    rig.run(3500);

    const auto pitch = [](double volts) {
        return static_cast<float>((volts - 0.2) / 0.9 / 10.0);
    };
    CHECK(rig.all(pitch_channel, 0, 2000, pitch(1.0)));
    CHECK(rig.all(pitch_channel, 2000, 3500, pitch(-1.0)));
    // A 5 V gate on a 1 V span is clamped, and the output shows it clips.
    CHECK(rig.all(gate_channel, 0, 1000, 1.0f));
    CHECK(rig.all(gate_channel, 1000, 2000, 0.0f));
    CHECK(rig.engine.cv_clipping(3));
    CHECK_FALSE(rig.engine.cv_clipping(2));
    std::vector<Problem> problems;
    while (const auto problem = rig.engine.pop_problem()) {
        problems.push_back(*problem);
    }
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::cv_clipping);
    CHECK(problems[0].subject == 3);

    // A test level held for calibration is raw, whatever the device sends.
    rig.engine.hold_cv_test_level("Pitch", 5.0);
    rig.device.step(1024);
    CHECK(rig.all(pitch_channel, 3500 + 128, 4500, sample(5.0)));
}

// Scenario 10 without the hardware, following docs/hardware/ultralite-mk3.md:
// the calibration, then Transpose with nothing played.
TEST_CASE("A pitch output calibrated with a meter is within 5 mV across its range",
          "[engine][CV-3][CV-11][TEST-4][acceptance][scenario-10]")
{
    const double span = GENERATE(1.0, 5.0);
    // What the interface gives for a sample: off by an offset and a gain.
    const double offset = GENERATE(-0.012, 0.012);
    const double gain = GENERATE(0.97, 1.04);
    CAPTURE(span, offset, gain);
    Rig rig;
    const auto set_output = [&](evenflow::engine::CvCalibration calibration) {
        set_cv_outputs(rig.engine, {{"Pitch", 2, span, calibration}});
    };
    // Read to the millivolt, once the output has settled.
    const auto meter = [&] {
        rig.device.step(4 * block_frames);
        const auto sent = static_cast<double>(rig.tap.heard[pitch_channel].back());
        return std::round((offset + gain * span * sent) * 1000.0) / 1000.0;
    };
    set_output({});
    rig.update();

    const auto levels = evenflow::engine::default_cv_test_levels(span);
    rig.engine.hold_cv_test_level("Pitch", levels.low_volts);
    const double low = meter();
    rig.engine.hold_cv_test_level("Pitch", levels.high_volts);
    const double high = meter();
    rig.engine.hold_cv_test_level("Pitch", std::nullopt);
    const auto calibration = evenflow::engine::derive_cv_calibration(
        {.held_volts = levels.low_volts, .read_volts = low},
        {.held_volts = levels.high_volts, .read_volts = high});
    REQUIRE(calibration);
    set_output(*calibration);

    const int most = span < 5.0 ? 11 : 48;
    for (int transpose = -most; transpose <= most; ++transpose) {
        set_pitch_gate(rig.project, rig.track, &PitchGateDevice::transpose, transpose);
        rig.update();
        INFO("transpose " << transpose);
        CHECK(std::abs(meter() - transpose / 12.0) <= 0.005);
    }
}

TEST_CASE("The device's voltage adds to the CV level devices sending to the same output",
          "[engine][CV-20][CV-10]")
{
    Rig rig;
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 1.5});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Gate", .level_volts = 2.0});
    rig.clip({note(72, 100, 600)});
    rig.launch();
    rig.run(1000);
    CHECK(rig.all(pitch_channel, 0, 100, sample(0.0 + 1.5)));
    CHECK(rig.all(pitch_channel, 100, 1000, sample(1.0 + 1.5)));
    CHECK(rig.all(gate_channel, 0, 100, sample(2.0)));
    CHECK(rig.all(gate_channel, 100, 600, sample(7.0)));
    CHECK(rig.all(gate_channel, 600, 1000, sample(2.0)));
}

TEST_CASE("A stopped transport drops the gate at once and the pitch holds",
          "[engine][CV-7][CV-13]")
{
    Rig rig;
    rig.clip({note(72, 0, 5000)});
    rig.launch();
    rig.run(1024);
    REQUIRE(rig.all(gate_channel, 0, 1024, sample(5.0)));

    REQUIRE(rig.engine.transport().stop());
    rig.device.step(1024);
    // The gate is 0 V from the first frame of the block after the stop, and
    // stays; the pitch holds the note's value.
    std::size_t at = 1024;
    while (at < 2048 && rig.tap.output(gate_channel, at) != 0.0f) {
        ++at;
    }
    CHECK(at <= 1024 + 2 * block_frames);
    CHECK(rig.all(gate_channel, at, 2048, 0.0f));
    CHECK(rig.all(pitch_channel, 0, 2048, sample(1.0)));
}

TEST_CASE("After the engine stops, every CV output of the device reads 0 V", "[engine][CV-7]")
{
    Rig rig;
    rig.clip({note(72, 0, 5000, 127)});
    rig.launch();
    rig.run(1024);
    REQUIRE(rig.all(gate_channel, 0, 1024, sample(5.0)));
    REQUIRE(rig.all(pitch_channel, 0, 1024, sample(1.0)));

    rig.engine.release();
    rig.device.step(512);
    // The blocks played after the release carry nothing, the pitch included.
    for (const std::size_t channel : {pitch_channel, gate_channel, velocity_channel}) {
        CHECK(rig.all(channel, 1088, 1088 + 256, 0.0f));
    }
}

TEST_CASE("An engine started again after it stopped keeps the gate down until a note",
          "[engine][CV-7][CV-13]")
{
    Rig rig;
    rig.clip({note(72, 0, 48000)});
    rig.launch();
    rig.run(1024);
    REQUIRE(rig.all(gate_channel, 0, 1024, sample(5.0)));

    // The engine stops while the device runs on, which ends the note held;
    // then the device stops and starts again (as when the audio settings
    // change). Nothing is held now, so the gate stays down.
    rig.engine.release();
    rig.device.step(512);
    rig.device.stop();
    rig.device.start();
    rig.run(512);
    CHECK(rig.all(gate_channel, 0, 512, 0.0f));
}

TEST_CASE("A note played live sounds for its preview time, through the device",
          "[engine][CV-10][MID-28]")
{
    Rig rig;
    rig.update();
    REQUIRE(rig.engine.preview_note(rig.track, 72, 127));
    rig.run(14000);
    // It starts on the first frame of a block and ends 0.25 s (12 000 frames)
    // later; the pitch and velocity hold.
    CHECK(rig.all(gate_channel, 0, 12000, sample(5.0)));
    CHECK(rig.all(gate_channel, 12000, 14000, 0.0f));
    CHECK(rig.all(pitch_channel, 0, 14000, sample(1.0)));
    CHECK(rig.all(velocity_channel, 0, 14000, sample(5.0)));
}

TEST_CASE("A graph swap keeps the held notes, the gate and the bend", "[engine][CV-16][RT-2]")
{
    Rig rig;
    // 60 is held, 67 is pressed over it before the swap and released after it.
    rig.clip({note(60, 0, 4000), note(67, 1000, 2500)});
    rig.launch();
    rig.run(960); // 16 blocks
    REQUIRE(rig.engine.set_pitch_bend(rig.track, 1.0));
    rig.device.step(512); // the bend from frame 1024

    // An edit that changes the gate's level compiles a new graph, which the
    // audio thread takes at the next block (frame 1536).
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::gate_volts, 8.0);
    rig.update();
    rig.device.step(3072);

    CHECK(rig.all(gate_channel, 0, 1000, sample(5.0)));
    CHECK(rig.all(gate_channel, 1000, 1096, 0.0f));
    CHECK(rig.all(gate_channel, 1096, 1536, sample(5.0)));
    // The gate does not drop across the swap, nor when 67 is released after
    // it: that returns to the 60 held before, which the new graph knows of.
    CHECK(rig.all(gate_channel, 1536, 4000, sample(8.0)));
    CHECK(rig.all(gate_channel, 4000, 4500, 0.0f));
    CHECK(rig.all(pitch_channel, 0, 1000, sample(0.0)));
    CHECK(rig.all(pitch_channel, 1000, 1024, sample(7.0 / 12.0)));
    // The bend goes on through the swap, 2 semitones up.
    CHECK(rig.all(pitch_channel, 1024, 2500, sample(9.0 / 12.0)));
    CHECK(rig.all(pitch_channel, 2500, 4500, sample(2.0 / 12.0)));
}

TEST_CASE("A graph swap in the middle of a retrigger gap does not cut it short", "[engine][CV-13][RT-2]")
{
    Rig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::retrigger_ms, 20.0); // 960 frames
    rig.clip({note(60, 0, 3000), note(64, 1000, 3000)});
    rig.launch();
    rig.run(1216); // 20 blocks: 280 frames into the gap
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::gate_volts, 8.0);
    rig.update();
    rig.device.step(2000);
    CHECK(rig.all(gate_channel, 1000, 1960, 0.0f));
    CHECK(rig.all(gate_channel, 1960, 3000, sample(8.0)));
    CHECK(rig.all(gate_channel, 3000, 3200, 0.0f));
}

// ---- Controllers live (CV-34, MID-42) --------------------------------------------

namespace {

// The rig, with its track hearing the port "Keys". A message is played a block later, and
// `frame` is that on which it is.
struct LiveRig : Rig {
    LiveRig()
    {
        set_midi_inputs(engine, {{.name = "Keys"}});
        project.set_track_midi_input(track, MidiInputSource{.monitor = InputMonitor::on});
    }
    void at(std::uint64_t frame, const MidiMessage& message)
    {
        device.send_midi(0, frame - block_frames, message);
    }
};

} // namespace

TEST_CASE("The wheel bends the pitch by the set range, on its frame", "[engine][CV-34][CV-12]")
{
    LiveRig rig;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::bend_range, 12.0);
    rig.update();
    rig.at(200, MidiMessage::note_on(0, 60, 100));
    rig.at(333, MidiMessage::pitch_bend(0, 16'383));
    rig.at(340, MidiMessage::pitch_bend(0, 0));
    rig.at(500, MidiMessage::pitch_bend(0, 4'096));
    rig.at(700, MidiMessage::pitch_bend(0, MidiMessage::no_bend));
    rig.run(900);
    CHECK(rig.all(pitch_channel, 200, 333, sample(0.0)));
    CHECK(rig.all(pitch_channel, 333, 340, sample(1.0)));
    CHECK(rig.all(pitch_channel, 340, 500, sample(-1.0)));
    CHECK(rig.all(pitch_channel, 500, 700, sample(-0.5)));
    CHECK(rig.all(pitch_channel, 700, 900, sample(0.0)));
}

TEST_CASE("Acceptance scenario 58: a clip bends the pitch, and has the bend from its first note",
          "[engine][CV-34][MID-44][acceptance][scenario-58]")
{
    Rig rig;
    rig.clip({note(60, 0, 1'000), note(64, 1'000, 4'000)});
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::bend_range, 12.0);
    rig.project.set_controller_curve(rig.clip_, {},
                                     {{.tick = 0, .value = 0.0, .hold = true},
                                      {.tick = tick_at(500), .value = 8'191.0, .hold = true},
                                      {.tick = tick_at(2'000), .value = -4'096.0, .hold = true}});
    const bool middle = GENERATE(false, true);
    CAPTURE(middle);
    const std::size_t from = middle ? 1'000 : 0;
    if (middle) {
        rig.project.set_midi_clip_region(rig.clip_, tick_at(1'000), std::nullopt);
    }
    rig.device.start();
    rig.launch();
    rig.run(3'000);
    if (!middle) {
        CHECK(rig.all(pitch_channel, 0, 500, sample(0.0)));
        CHECK(rig.all(pitch_channel, 500, 1'000, sample(1.0)));
    }
    CHECK(rig.all(pitch_channel, 1'000 - from, 2'000 - from, sample(4.0 / 12.0 + 1.0)));
    CHECK(rig.all(pitch_channel, 2'000 - from, 2'900 - from, sample(4.0 / 12.0 - 0.5)));
}

namespace {

// An oscillator that is off by an offset, a scale and a bow: the octaves above its lowest C
// that it plays at a voltage.
double octaves_at(double volts)
{
    return 0.03 + 0.985 * volts - 0.006 * volts * volts;
}

void use_table(Rig& rig, const std::string& table)
{
    std::vector<PitchGateVoiceOutputs> voices =
        rig.project.track(rig.track).pitch_gate()->voices;
    voices[0].pitch_table = table;
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::voices, voices);
}

// The table that puts it right, at every third semitone of `octaves` either way.
PitchTable table_for_it(const std::string& name, int octaves)
{
    PitchTable table{.name = name, .points = {}};
    for (int step = -4 * octaves; step <= 4 * octaves; ++step) {
        const double wanted = step / 4.0;
        double volts = wanted;
        for (int turn = 0; turn < 50; ++turn) {
            volts += wanted - octaves_at(volts);
        }
        table.points.push_back({wanted, volts - wanted});
    }
    return table;
}

} // namespace

TEST_CASE("A pitch table goes straight between its notes, and holds beyond them", "[engine][TUN-8]")
{
    const PitchTable table{.name = "Osc", .points = {{-1.0, 0.1}, {0.0, 0.0}, {2.0, -0.4}}};
    CHECK(is_valid(table));
    CHECK(table.added_at(-1.0) == 0.1);
    CHECK(std::abs(table.added_at(-0.25) - 0.025) < 1e-12);
    CHECK(table.added_at(0.0) == 0.0);
    CHECK(std::abs(table.added_at(0.5) + 0.1) < 1e-12);
    CHECK(table.added_at(2.0) == -0.4);
    CHECK(table.added_at(5.0) == -0.4);
    CHECK(table.added_at(-5.0) == 0.1);

    CHECK_FALSE(is_valid(PitchTable{.name = "", .points = table.points}));
    CHECK_FALSE(is_valid(PitchTable{.name = "One", .points = {{0.0, 0.0}}}));
    CHECK_FALSE(is_valid(PitchTable{.name = "Twice", .points = {{0.0, 0.0}, {0.0, 0.1}}}));
}

TEST_CASE("A glide through a pitch table is in tune with the oscillator all the way",
          "[engine][TUN-8][CV-35]")
{
    // What was asked for, without the table, and what is sent with it.
    const bool calibrated = GENERATE(false, true);
    CAPTURE(calibrated);
    const evenflow::engine::CvCalibration calibration =
        calibrated ? evenflow::engine::CvCalibration{0.2, 0.9} : evenflow::engine::CvCalibration{};
    constexpr std::size_t frames = 24'000;
    const auto played = [&](bool tabled) {
        Rig rig;
        CvOutput output{"Pitch", 2, 10.0, calibration};
        output.pitch_tables = {table_for_it("Other", 1), table_for_it("Osc", 3)};
        set_cv_outputs(rig.engine, {output});
        rig.clip({note(60, 0, frames)});
        set_pitch_gate(rig.project, rig.track, &PitchGateDevice::bend_range, 24.0);
        set_pitch_gate(rig.project, rig.track, &PitchGateDevice::transpose, 5);
        if (tabled) {
            use_table(rig, "Osc");
        }
        rig.project.set_controller_curve(
            rig.clip_, {},
            {{.tick = 0, .value = -8'000.0}, {.tick = tick_at(frames), .value = 8'000.0}});
        rig.launch();
        rig.run(frames);
        std::vector<double> volts;
        for (std::size_t n = 0; n < frames; ++n) {
            volts.push_back(calibration.offset_volts
                            + calibration.gain * 10.0
                                  * static_cast<double>(rig.tap.output(pitch_channel, n)));
        }
        return volts;
    };
    const std::vector<double> asked = played(false);
    const std::vector<double> sent = played(true);
    REQUIRE(asked.back() - asked.front() > 3.0);
    double most_cents = 0.0;
    double most_without = 0.0;
    for (std::size_t n = 0; n < frames; ++n) {
        most_cents = std::max(most_cents, 1'200.0 * std::abs(octaves_at(sent[n]) - asked[n]));
        most_without = std::max(most_without, 1'200.0 * std::abs(octaves_at(asked[n]) - asked[n]));
    }
    CHECK(most_without > 30.0);
    CHECK(most_cents < 1.0);
}

TEST_CASE("Without its pitch table a voice plays at 1 V per octave", "[engine][TUN-10]")
{
    Rig rig;
    CvOutput output{"Pitch", 2, 10.0};
    output.pitch_tables = {{.name = "Osc", .points = {{0.0, 0.5}, {1.0, 0.5}}}};
    set_cv_outputs(rig.engine, {output});
    const std::string table = GENERATE("Osc", "Elsewhere");
    CAPTURE(table);
    use_table(rig, table);
    rig.clip({note(72, 0, 1'000)});
    rig.launch();
    rig.run(1'000);
    CHECK(rig.all(pitch_channel, 0, 1'000, sample(table == "Osc" ? 1.5 : 1.0)));

    output.pitch_tables = {{.name = "One", .points = {{0.0, 0.0}}}};
    CHECK_THROWS_AS(set_cv_outputs(rig.engine, {output}), std::invalid_argument);
}

TEST_CASE("The pedal holds a gate until both the key and the pedal are up", "[engine][MID-42]")
{
    LiveRig rig;
    rig.update();
    const auto pedal = [&](std::uint64_t frame, std::uint8_t value) {
        rig.at(frame, MidiMessage::control_change(0, 64, value));
    };
    // The key first, then the pedal.
    rig.at(200, MidiMessage::note_on(0, 60, 100));
    pedal(250, 127);
    rig.at(300, MidiMessage::note_off(0, 60));
    pedal(500, 63);
    // The pedal first, then the key.
    rig.at(600, MidiMessage::note_on(0, 62, 100));
    pedal(620, 64);
    pedal(650, 0);
    rig.at(777, MidiMessage::note_off(0, 62));
    rig.run(1000);
    CHECK(rig.all(gate_channel, 200, 500, sample(5.0)));
    CHECK(rig.all(gate_channel, 500, 600, 0.0f));
    CHECK(rig.all(gate_channel, 600, 777, sample(5.0)));
    CHECK(rig.all(gate_channel, 777, 1000, 0.0f));
}

TEST_CASE("Under the pedal one voice stays on the last note, and goes back to a key held",
          "[engine][MID-42][CV-16]")
{
    LiveRig rig;
    rig.update();
    rig.at(200, MidiMessage::note_on(0, 60, 100));
    rig.at(210, MidiMessage::control_change(0, 64, 127));
    rig.at(300, MidiMessage::note_on(0, 72, 100));
    rig.at(400, MidiMessage::note_off(0, 72));
    rig.at(600, MidiMessage::control_change(0, 64, 0));
    // An edit takes the pedal along (RT-2).
    rig.device.step(450);
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::bend_range, 7.0);
    rig.update();
    rig.run(550);
    CHECK(rig.all(pitch_channel, 300, 600, sample(1.0)));
    CHECK(rig.all(pitch_channel, 600, 900, sample(0.0)));
    CHECK(rig.all(gate_channel, 700, 900, sample(5.0)));
}

// SPDX-License-Identifier: AGPL-3.0-or-later
//
// How the pitch and gate device's voices share a Track's notes (CV-10, CV-15,
// CV-16), read from the voltages they send: each test plays a sequence of notes
// through a loopback device and lists the notes every voice's gate rose on.

#include "device_helpers.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::CvOutput;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiNote;
using evenflow::engine::PitchGateDevice;
using evenflow::engine::PitchGateVoiceOutputs;
using evenflow::engine::Project;
using evenflow::engine::Tick;
using evenflow::engine::TrackId;
using evenflow::engine::VoiceAllocation;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;

namespace {

constexpr std::uint32_t block_frames = 64;
// Notes are placed on steps of this many frames, which fall on whole ticks at
// 120 BPM and 48 kHz.
constexpr std::int64_t step_frames = 500;
constexpr Tick step_ticks = step_frames * 336 / 100;

MidiNote note(int pitch, std::int64_t from_step, std::int64_t to_step, std::uint8_t velocity = 100)
{
    return MidiNote{.pitch = static_cast<std::uint8_t>(pitch),
                    .start = from_step * step_ticks,
                    .length = (to_step - from_step) * step_ticks,
                    .velocity = velocity};
}

// The notes one voice played: the step each began on, and its pitch.
using Played = std::vector<std::pair<std::int64_t, int>>;

// A MIDI Track whose pitch and gate device has `voices` voices. Voice v (from
// 0) sends its pitch, gate and velocity to outputs of its own, 10 V span, after
// Main on 0 and 1.
struct Rig {
    Rig(std::size_t voices, VoiceAllocation allocation)
        : project(folder.path(), 2),
          track(project.add_midi_track("Chords")),
          device(tap, AudioFormat{.sample_rate = 48000.0,
                                  .max_block_frames = block_frames,
                                  .input_channels = static_cast<std::uint32_t>(2 + 3 * voices),
                                  .output_channels = static_cast<std::uint32_t>(2 + 3 * voices)})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        PitchGateDevice pitch_gate{.voices = {}, .allocation = allocation};
        std::vector<CvOutput> outputs;
        for (std::size_t v = 0; v < voices; ++v) {
            const std::string number = std::to_string(v + 1);
            pitch_gate.voices.push_back(PitchGateVoiceOutputs{.pitch = "Pitch " + number,
                                                              .gate = "Gate " + number,
                                                              .velocity = "Velocity " + number});
            const auto channel = static_cast<std::uint32_t>(2 + 3 * v);
            outputs.push_back({"Pitch " + number, channel, 10.0});
            outputs.push_back({"Gate " + number, channel + 1, 10.0});
            outputs.push_back({"Velocity " + number, channel + 2, 10.0});
        }
        (void)project.add_device(track, pitch_gate);
        set_cv_outputs(engine, outputs);
    }
    ~Rig() { device.stop(); }

    // Launches a clip of these notes and runs `steps` steps of it.
    void play(const std::vector<MidiNote>& notes, std::size_t steps)
    {
        const ClipId clip = project.create_midi_clip(track, 0).id;
        for (const MidiNote& one : notes) {
            project.add_midi_note(project.clip_at(track, 0), one);
        }
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
        run(steps);
        device.step(block_frames);
    }
    // Runs on for `steps` steps.
    void run(std::size_t steps) { device.step(steps * step_frames); }

    [[nodiscard]] bool gate(std::size_t voice, std::size_t frame) const
    {
        return tap.output(3 + 3 * voice, frame) > 0.0f;
    }
    [[nodiscard]] int pitch(std::size_t voice, std::size_t frame) const
    {
        return 60 + static_cast<int>(std::lround(tap.output(2 + 3 * voice, frame) * 120.0f));
    }
    // The notes `voice` played: one for each time its gate rose, with the pitch
    // it rose on. A step here is the one the gate rose in, so a rise after a
    // retrigger gap counts for the step the gap began on.
    [[nodiscard]] Played played(std::size_t voice, std::size_t steps) const
    {
        Played notes;
        bool high = false;
        for (std::size_t frame = 0; frame < steps * step_frames; ++frame) {
            const bool now = gate(voice, frame);
            if (now && !high) {
                notes.emplace_back(frame / step_frames, pitch(voice, frame));
            }
            high = now;
        }
        return notes;
    }

    TempFolder folder;
    Project project;
    TrackId track;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device;
};

constexpr auto rotate = VoiceAllocation::rotate;
constexpr auto reuse = VoiceAllocation::reuse;
constexpr auto lowest = VoiceAllocation::lowest;

// Two chords with a note between them, a rest after each: {60, 64, 67}, {62},
// {67, 60, 64}. No two begin on the same step, so the order is plain.
const std::vector<MidiNote> chords{
    note(60, 0, 4), note(64, 1, 4), note(67, 2, 4),    // first chord
    note(62, 5, 6),                                    // a note alone
    note(67, 7, 11), note(60, 8, 11), note(64, 9, 11), // the first chord again
};
constexpr std::size_t chord_steps = 12;

} // namespace

TEST_CASE("Rotate gives each new note the next free voice in turn", "[engine][CV-10][CV-15]")
{
    Rig rig(4, rotate);
    rig.play(chords, chord_steps);
    CHECK(rig.played(0, chord_steps) == Played{{0, 60}, {7, 67}});
    CHECK(rig.played(1, chord_steps) == Played{{1, 64}, {8, 60}});
    CHECK(rig.played(2, chord_steps) == Played{{2, 67}, {9, 64}});
    CHECK(rig.played(3, chord_steps) == Played{{5, 62}});
}

TEST_CASE("Rotate passes over a voice that is still held", "[engine][CV-15]")
{
    Rig rig(3, rotate);
    // Voice 1 is held throughout: the others take turns.
    rig.play({note(60, 0, 9), note(62, 1, 2), note(64, 3, 4), note(65, 5, 6), note(67, 7, 8)}, 10);
    CHECK(rig.played(0, 10) == Played{{0, 60}});
    CHECK(rig.played(1, 10) == Played{{1, 62}, {5, 65}});
    CHECK(rig.played(2, 10) == Played{{3, 64}, {7, 67}});
}

TEST_CASE("Reuse gives a note the voice that last played its pitch", "[engine][CV-15]")
{
    Rig rig(4, reuse);
    rig.play(chords, chord_steps);
    // New pitches take the voices in turn; the chord coming back in another
    // order finds its own voices.
    CHECK(rig.played(0, chord_steps) == Played{{0, 60}, {8, 60}});
    CHECK(rig.played(1, chord_steps) == Played{{1, 64}, {9, 64}});
    CHECK(rig.played(2, chord_steps) == Played{{2, 67}, {7, 67}});
    CHECK(rig.played(3, chord_steps) == Played{{5, 62}});
}

TEST_CASE("Reuse takes the next free voice when that voice is held", "[engine][CV-15]")
{
    Rig rig(2, reuse);
    // 60 on voice 1, 62 on voice 2, then 64 on voice 1, where 60 was. 60 comes
    // back while 64 is held there, and goes to the other.
    rig.play({note(60, 0, 1), note(62, 2, 3), note(64, 4, 8), note(60, 6, 7)}, 9);
    CHECK(rig.played(0, 9) == Played{{0, 60}, {4, 64}});
    CHECK(rig.played(1, 9) == Played{{2, 62}, {6, 60}});
}

TEST_CASE("Lowest gives each new note the lowest-numbered free voice", "[engine][CV-15]")
{
    Rig rig(4, lowest);
    rig.play(chords, chord_steps);
    CHECK(rig.played(0, chord_steps) == Played{{0, 60}, {5, 62}, {7, 67}});
    CHECK(rig.played(1, chord_steps) == Played{{1, 64}, {8, 60}});
    CHECK(rig.played(2, chord_steps) == Played{{2, 67}, {9, 64}});
    CHECK(rig.played(3, chord_steps).empty());
}

TEST_CASE("A note with every voice busy steals the one held longest", "[engine][CV-16][CV-13]")
{
    const VoiceAllocation allocation = GENERATE(rotate, reuse, lowest);
    Rig rig(3, allocation);
    // 60 has been held longest, then 64. Both are stolen, and neither comes
    // back when the notes that took their voices end.
    rig.play({note(60, 0, 9), note(64, 1, 9), note(67, 2, 9), note(72, 3, 5), note(74, 4, 6)}, 10);
    CHECK(rig.played(0, 10) == Played{{0, 60}, {3, 72}});
    CHECK(rig.played(1, 10) == Played{{1, 64}, {4, 74}});
    CHECK(rig.played(2, 10) == Played{{2, 67}});
    // The stolen voice moved straight from note to note: its gate drops for the
    // gap, 2 ms.
    CHECK(rig.gate(0, 1499));
    CHECK_FALSE(rig.gate(0, 1500));
    CHECK_FALSE(rig.gate(0, 1595));
    CHECK(rig.gate(0, 1596));
    // It falls with the note that took it, not with the one that was stolen.
    CHECK(rig.gate(0, 2499));
    CHECK_FALSE(rig.gate(0, 2500));
    CHECK_FALSE(rig.gate(1, 3000));
    CHECK(rig.gate(2, 4499));
}

TEST_CASE("The voice held longest is the one whose note began first", "[engine][CV-16]")
{
    Rig rig(2, rotate);
    // Voice 1 plays 60 and then 64; voice 2 has held 62 since before 64 began.
    rig.play({note(60, 0, 2), note(62, 1, 8), note(64, 3, 8), note(67, 5, 8)}, 9);
    CHECK(rig.played(0, 9) == Played{{0, 60}, {3, 64}});
    CHECK(rig.played(1, 9) == Played{{1, 62}, {5, 67}});
}

TEST_CASE("Sixteen voices hold sixteen notes, and a seventeenth steals", "[engine][CV-10][CV-16]")
{
    REQUIRE(PitchGateDevice::max_voices == 16);
    Rig rig(16, lowest);
    std::vector<MidiNote> notes;
    for (int n = 0; n < 17; ++n) {
        notes.push_back(note(48 + n, n, 20));
    }
    rig.play(notes, 18);
    for (std::size_t v = 0; v < 16; ++v) {
        INFO("voice " << v + 1);
        CHECK(rig.gate(v, 15 * step_frames));
        CHECK(rig.pitch(v, 15 * step_frames) == 48 + static_cast<int>(v));
    }
    CHECK(rig.played(0, 18) == Played{{0, 48}, {16, 64}});
}

TEST_CASE("Each voice sends its own note's velocity", "[engine][CV-10][CV-14]")
{
    Rig rig(2, rotate);
    rig.play({note(60, 0, 4, 127), note(64, 1, 4, 1), note(67, 5, 6, 64)}, 7);
    CHECK(rig.tap.output(4, 600) == 0.5f);
    CHECK(rig.tap.output(7, 600) == 0.0f);
    CHECK(rig.tap.output(4, 2600) == 0.25f);
    CHECK(rig.tap.output(7, 2600) == 0.0f);
}

TEST_CASE("Pitch bend moves every voice", "[engine][CV-12]")
{
    Rig rig(2, rotate);
    rig.play({note(60, 0, 8), note(72, 1, 8)}, 2);
    REQUIRE(rig.engine.set_pitch_bend(rig.track, 1.0));
    rig.run(2);
    CHECK(rig.pitch(0, 1900) == 62);
    CHECK(rig.pitch(1, 1900) == 74);
}

TEST_CASE("A stopped transport drops every voice's gate", "[engine][CV-13]")
{
    Rig rig(3, rotate);
    rig.play({note(60, 0, 8), note(64, 0, 8), note(67, 0, 8)}, 2);
    REQUIRE(rig.engine.transport().stop());
    rig.run(2);
    for (std::size_t v = 0; v < 3; ++v) {
        INFO("voice " << v + 1);
        CHECK(rig.gate(v, 900));
        CHECK_FALSE(rig.gate(v, 1900));
    }
}

TEST_CASE("An edit keeps the voices' notes, their turn and the bend", "[engine][CV-15][RT-2]")
{
    Rig rig(3, rotate);
    rig.play({note(60, 0, 8), note(64, 1, 8), note(67, 3, 8), note(72, 5, 8)}, 2);
    REQUIRE(rig.engine.set_pitch_bend(rig.track, 1.0));
    rig.run(1);
    rig.project.rename_track(rig.track, "Other");
    rig.engine.update(rig.project);
    rig.run(5);
    // Nothing retriggers; the turn and the ages go on (72 steals the first).
    CHECK(rig.played(0, 7) == Played{{0, 60}, {5, 74}});
    CHECK(rig.played(1, 7) == Played{{1, 64}});
    CHECK(rig.played(2, 7) == Played{{3, 69}});
}

TEST_CASE("Voices added and taken away while notes are held", "[engine][CV-10][RT-2]")
{
    Rig rig(3, rotate);
    const auto voices = [&](std::size_t count) {
        rig.project.change_device<PitchGateDevice>(
            rig.track, pitch_gate_id(rig.project, rig.track), [&](PitchGateDevice& device) {
                device.voices.resize(count);
                for (std::size_t v = 0; v < count; ++v) {
                    const std::string number = std::to_string(v + 1);
                    device.voices[v] = {.pitch = "Pitch " + number, .gate = "Gate " + number};
                }
            });
        rig.engine.update(rig.project);
    };
    voices(1);
    // One voice holds 60 and 64 and plays the last.
    rig.play({note(60, 0, 12), note(64, 1, 4), note(67, 3, 12), note(69, 6, 12)}, 2);
    REQUIRE(rig.engine.set_pitch_bend(rig.track, 1.0));
    voices(3);
    rig.run(3);
    // 67 goes to a voice of its own, bent like the first. 64 ends and the first
    // voice goes back to 60, as it would have.
    CHECK(rig.pitch(0, 1400) == 66);
    CHECK(rig.pitch(1, 1900) == 69);
    CHECK(rig.gate(1, 1900));
    CHECK(rig.pitch(0, 2200) == 62);
    CHECK(rig.gate(0, 2200));
    // With one voice again the others' gates are gone, and it has last-note
    // priority.
    voices(1);
    rig.run(3);
    CHECK_FALSE(rig.gate(1, 2900));
    CHECK(rig.pitch(0, 3400) == 71);
}

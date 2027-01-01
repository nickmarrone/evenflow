// SPDX-License-Identifier: AGPL-3.0-or-later

// What a tuning does to the notes that are played: as voltages (SCL-4), by pitch bend at a MIDI
// output (SCL-6), and when it is changed while they sound (SCL-7). What plugins get of it is in
// tests/plugins/per_note_modulation_test.cpp.

#include "../support/device.hpp"
#include "device_helpers.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/tuning.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::Tap;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t block = 64;
constexpr std::size_t pitch_channel = 2;
constexpr Tick quarter = ticks_per_quarter_note;

// Quarter tones: each key is half a semitone above the one before.
std::string quarter_tones()
{
    std::string text = "Quarter tones\n24\n";
    for (int step = 1; step < 24; ++step) {
        text += std::to_string(step * 50) + ".\n";
    }
    return text + "2/1\n";
}
ChosenTuning tuned(std::optional<std::string> mapping = {})
{
    TuningSettings settings{.scale = TuningSettings::File{"Quarter", quarter_tones()}};
    if (mapping) {
        settings.mapping = TuningSettings::File{"Some keys", *mapping};
    }
    return ChosenTuning(settings);
}
// The keys from 60 to 62, as without a mapping.
constexpr const char* three_keys = "0\n60\n62\n60\n60\n261.6255653006\n0\n";

// A MIDI Track with a clip of four notes, a quarter each, that sends to a port or has a pitch
// and gate device.
struct Rig {
    explicit Rig(bool to_port)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        if (to_port) {
            project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 3});
        } else {
            (void)project.add_device(track, PitchGateDevice{});
            set_pitch_gate_output(project, track, &PitchGateVoiceOutputs::pitch, "Pitch");
        }
        set_cv_outputs(engine, {{"Pitch", 2, 10.0}});
        set_midi_outputs(engine, {{"Synth"}});
    }
    ~Rig() { device.stop(); }

    void play(const std::vector<MidiNote>& notes)
    {
        const ClipId clip = project.create_midi_clip(track, 0).id;
        for (const MidiNote& note : notes) {
            project.add_midi_note(project.clip_at(track, 0), note);
        }
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
    }
    [[nodiscard]] double volts(std::size_t frame) const
    {
        return 10.0 * static_cast<double>(tap.output(pitch_channel, frame));
    }

    TempFolder folder;
    Project project{folder.path(), 2};
    TrackId track = project.add_midi_track("Keys");
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, {.sample_rate = 48'000.0,
                                .max_block_frames = block,
                                .input_channels = 0,
                                .output_channels = 4,
                                .midi_output_ports = 1}};
};

MidiNote note(int pitch, Tick start, Tick length)
{
    return {.pitch = static_cast<std::uint8_t>(pitch), .start = start, .length = length,
            .velocity = 100};
}

constexpr std::size_t beat = 24'000; // frames

} // namespace

TEST_CASE("A tuning puts out its voltages, and the transpose and the fine tuning go on top",
          "[engine][cv][SCL-4]")
{
    Rig rig(false);
    rig.project.set_tuning(tuned());
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::transpose, 12);
    set_pitch_gate(rig.project, rig.track, &PitchGateDevice::fine_tune_cents, 10.0);
    rig.play({note(60, 0, quarter), note(61, quarter, quarter), note(84, 2 * quarter, quarter)});
    rig.device.step(3 * beat);
    const double on_top = 1.0 + 0.1 / 12.0;
    // A tenth of a cent is 83 uV.
    constexpr double tenth_cent = 1.0 / 12'000.0;
    CHECK(rig.volts(beat / 2) == Approx(on_top).margin(tenth_cent));
    CHECK(rig.volts(beat + beat / 2) == Approx(on_top + 0.5 / 12.0).margin(tenth_cent));
    CHECK(rig.volts(2 * beat + beat / 2) == Approx(on_top + 1.0).margin(tenth_cent));
}

TEST_CASE("A MIDI Track can have a tuning of its own, and a key left out is silent",
          "[engine][cv][SCL-2][SCL-3]")
{
    Rig rig(false);
    rig.project.set_tuning(ChosenTuning(TuningSettings{.reference_hz = 430.0}));
    rig.project.set_track_tuning(rig.track, tuned(three_keys));
    // 70 is not in it: what was there before goes on.
    rig.play({note(62, 0, quarter), note(70, quarter, quarter), note(61, 2 * quarter, quarter)});
    rig.device.step(3 * beat);
    CHECK(rig.volts(beat / 2) == Approx(1.0 / 12.0).margin(1e-5));
    CHECK(rig.volts(beat + beat / 2) == Approx(1.0 / 12.0).margin(1e-5));
    CHECK(rig.volts(2 * beat + beat / 2) == Approx(0.5 / 12.0).margin(1e-5));

    const TrackId audio = rig.project.add_audio_track("Audio");
    CHECK_THROWS_AS(rig.project.set_track_tuning(audio, tuned()), std::invalid_argument);
    CHECK_THROWS_AS(rig.project.set_track_bend_range(audio, 2.0), std::invalid_argument);
}

TEST_CASE("A change of tuning reaches the notes that start after it", "[engine][cv][SCL-7]")
{
    Rig rig(false);
    rig.play({note(61, 0, quarter), note(61, quarter, quarter)});
    rig.device.step(beat / 2);
    rig.project.set_tuning(tuned());
    rig.engine.update(rig.project);
    rig.device.step(3 * beat / 2);
    CHECK(rig.volts(beat / 4) == Approx(1.0 / 12.0).margin(1e-5));
    CHECK(rig.volts(beat - 100) == Approx(1.0 / 12.0).margin(1e-5));
    CHECK(rig.volts(beat + beat / 2) == Approx(0.5 / 12.0).margin(1e-5));
}

TEST_CASE("By pitch bend each note goes on a channel of its own with the nearest key",
          "[engine][SCL-6]")
{
    Rig rig(true);
    rig.project.set_tuning(tuned());
    SECTION("without it the notes go as they are")
    {
        rig.play({note(61, 0, quarter)});
        rig.device.step(2 * beat);
        const auto events = rig.device.midi_events(0);
        REQUIRE(events.size() == 2);
        CHECK(events[0].message == MidiMessage::note_on(2, 61, 100));
    }
    SECTION("two notes at once")
    {
        rig.project.set_track_bend_range(rig.track, 2.0);
        rig.play({note(61, 0, quarter), note(64, 0, 2 * quarter), note(63, quarter, quarter)});
        rig.device.step(3 * beat);
        std::vector<MidiMessage> sent;
        for (const auto& event : rig.device.midi_events(0)) {
            sent.push_back(event.message);
        }
        // 61 is at 60.5, which is 61 and a quarter of the range down; 64 at 62; 63 at 61.5.
        REQUIRE(sent.size() == 9);
        CHECK(sent[0].is_pitch_bend());
        CHECK(sent[0].channel() == 1);
        CHECK(sent[0].bend() == Approx(-0.25).margin(2e-4));
        CHECK(sent[1] == MidiMessage::note_on(1, 61, 100));
        CHECK(sent[2] == MidiMessage::pitch_bend(2, MidiMessage::no_bend));
        CHECK(sent[3] == MidiMessage::note_on(2, 62, 100));
        // The next takes a channel that has been silent for longer than the one just left.
        CHECK(sent[4].is_note_off());
        CHECK(sent[4].channel() == 1);
        CHECK(sent[4].data1 == 61);
        CHECK(sent[5].channel() == 3);
        CHECK(sent[5].bend() == Approx(-0.25).margin(2e-4));
        CHECK(sent[6] == MidiMessage::note_on(3, 62, 100));
        CHECK(sent[7].is_note_off());
        CHECK(sent[8].is_note_off());
    }
    SECTION("the sixteenth at once ends the first")
    {
        rig.project.set_track_bend_range(rig.track, 2.0);
        std::vector<MidiNote> chord;
        for (int n = 0; n < 16; ++n) {
            chord.push_back(note(60 + n, n * quarter / 32, quarter));
        }
        rig.play(chord);
        rig.device.step(beat);
        std::size_t starts = 0;
        std::optional<std::size_t> first_end;
        for (const auto& event : rig.device.midi_events(0)) {
            starts += event.message.is_note_on() ? 1U : 0U;
            if (event.message.is_note_off() && !first_end) {
                first_end = starts;
                CHECK(event.message.channel() == 1);
                CHECK(event.message.data1 == 60);
            }
        }
        CHECK(first_end == std::size_t{15});
        rig.device.step(2 * beat);
        std::size_t ends = 0;
        for (const auto& event : rig.device.midi_events(0)) {
            ends += event.message.is_note_off() ? 1U : 0U;
        }
        CHECK(ends == 16); // no end is sent twice
    }
    SECTION("turned off, the channels go back to the middle")
    {
        rig.project.set_track_bend_range(rig.track, 2.0);
        rig.play({note(61, 0, quarter / 2), note(61, quarter, quarter / 2)});
        rig.device.step(3 * beat / 4);
        rig.project.set_track_bend_range(rig.track, std::nullopt);
        rig.engine.update(rig.project);
        rig.device.step(beat);
        const auto events = rig.device.midi_events(0);
        REQUIRE(events.size() == 6);
        CHECK(events[3].message == MidiMessage::pitch_bend(1, MidiMessage::no_bend));
        CHECK(events[4].message == MidiMessage::note_on(2, 61, 100));
        CHECK(events[5].message.is_note_off());
    }
}

TEST_CASE("The files of a tuning are kept in the Project", "[engine][SCL-3]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    CHECK(project_document(project).find("tuning") == std::string::npos);
    const ProjectSnapshot before = project.snapshot();
    project.set_tuning(ChosenTuning(TuningSettings{.reference_hz = 432.0}));
    project.set_track_tuning(keys, tuned(three_keys));
    project.set_track_bend_range(keys, 48.0);
    CHECK_FALSE(project.snapshot() == before);

    const std::string document = project_document(project);
    const Project read = read_project_document(document, folder.path());
    CHECK(read.tuning().settings().reference_hz == 432.0);
    CHECK(read.track(keys).tuning == project.track(keys).tuning);
    CHECK(read.track(keys).bend_range == 48.0);
    REQUIRE(read.tuning_of(read.track(keys)).tuning());
    CHECK_FALSE(read.tuning_of(read.track(keys)).tuning()->plays(70));
    CHECK(project_document(read) == document);

    project.restore(before);
    CHECK(project.tuning() == ChosenTuning());
    CHECK_FALSE(project.track(keys).tuning);
    CHECK_THROWS_AS(ChosenTuning(TuningSettings{.reference_hz = 399.0}), std::invalid_argument);
    CHECK_THROWS_AS(ChosenTuning(TuningSettings{.scale = TuningSettings::File{"Bad", "x\n"}}),
                    TuningError);
}

// SPDX-License-Identifier: AGPL-3.0-or-later

// MPE going out of a MIDI output and coming in from a MIDI file (MPE-9). What comes out is read
// by MpeInput, as another Evenflow would.

#include "../support/device.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_file.hpp>
#include <evenflow/engine/mpe_input.hpp>
#include <evenflow/engine/note_curves.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <stdexcept>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::set_midi_outputs;
using evenflow::test::TempFolder;
using Kind = NoteExpressionKind;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr std::size_t beat = 24'000; // frames

// What a receiver knows of each key after all that was sent.
struct Heard {
    MpeInput input;
    std::map<int, std::array<double, 3>> keys;
    std::size_t starts = 0;
    std::size_t ends = 0;

    void take(const MidiMessage& message)
    {
        input.take(
            message,
            [this](const MidiMessage& each) {
                starts += each.is_note_on() ? 1U : 0U;
                ends += each.is_note_off() ? 1U : 0U;
                if (each.is_note_on()) {
                    keys[each.data1] = {0.0, 0.0, 0.5};
                }
            },
            [this](const NoteExpression& now, std::uint8_t) {
                keys[now.pitch][static_cast<std::size_t>(now.kind)] = now.value;
            });
    }
};

struct Rig {
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId track = project.add_midi_track("Keys");
    Engine engine;
    LoopbackDevice device{engine, {.sample_rate = 48'000.0,
                                   .max_block_frames = 64,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1}};

    Rig()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        set_midi_outputs(engine, {{"Synth"}});
    }
    ~Rig() { device.stop(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void send_to(std::optional<MpeOutput> mpe)
    {
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .mpe = mpe});
    }
    void play(const std::vector<MidiNote>& notes)
    {
        const ClipId clip = project.create_midi_clip(track, 0).id;
        for (const MidiNote& note : notes) {
            project.add_midi_note(clip, note);
        }
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
    }
};

NoteCurves curves(double bend, double pressure, double slide)
{
    return NoteCurves()
        .with(Kind::bend, {{.tick = 0, .value = bend}})
        .with(Kind::pressure, {{.tick = 0, .value = pressure}})
        .with(Kind::slide, {{.tick = 0, .value = slide}});
}

// A file with one track of these events, each a quarter of a beat (24 ticks) after the last.
std::vector<std::uint8_t> midi_file(std::initializer_list<std::array<std::uint8_t, 3>> events)
{
    std::vector<std::uint8_t> body;
    for (const auto& event : events) {
        body.push_back(24);
        body.push_back(event[0]);
        body.push_back(event[1]);
        if ((event[0] & 0xF0U) != 0xD0U) {
            body.push_back(event[2]);
        }
    }
    body.insert(body.end(), {0, 0xFF, 0x2F, 0});
    std::vector<std::uint8_t> file{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
                                   'M', 'T', 'r', 'k', 0, 0, 0, static_cast<std::uint8_t>(body.size())};
    for (const std::uint8_t byte : body) { // GCC 14 warns of an insert() here
        file.push_back(byte);
    }
    return file;
}

} // namespace

TEST_CASE("A track goes out as MPE, with the zone and the range that are set", "[engine][MPE-9]")
{
    Rig rig;
    MpeOutput zone;
    SECTION("the lower zone") {}
    SECTION("the upper zone, with fewer channels and another range")
    {
        zone = {.upper = true, .channels = 4, .range = 24};
    }
    rig.send_to(zone);
    rig.play({{.pitch = 60, .length = quarter, .curves = curves(1.0, 0.25, 1.0)},
              {.pitch = 64, .length = quarter, .curves = curves(-2.0, 1.0, 0.0)}});
    rig.device.step(beat / 2);

    Heard heard; // not told that it is MPE: the track says so
    for (const auto& event : rig.device.midi_events(0)) {
        heard.take(event.message);
    }
    const MpeInput::Zone& there = zone.upper ? heard.input.upper() : heard.input.lower();
    CHECK(there.channels == zone.channels);
    CHECK(there.note_range == zone.range);
    CHECK((zone.upper ? heard.input.lower() : heard.input.upper()).channels == 0);
    REQUIRE(heard.keys.size() == 2);
    CHECK(heard.keys[60][0] == Approx(1.0).margin(0.01)); // a cent
    CHECK(heard.keys[60][1] == Approx(0.25).margin(0.01));
    CHECK(heard.keys[60][2] == Approx(1.0).margin(0.01));
    CHECK(heard.keys[64][0] == Approx(-2.0).margin(0.01));
    CHECK(heard.keys[64][1] == Approx(1.0).margin(0.01));
    CHECK(heard.keys[64][2] == Approx(0.0).margin(0.01));

    rig.device.step(beat);
    heard = Heard();
    for (const auto& event : rig.device.midi_events(0)) {
        heard.take(event.message);
    }
    CHECK(heard.starts == 2);
    CHECK(heard.ends == 2);
}

TEST_CASE("Switched off again, the zone is taken back and no note hangs", "[engine][MPE-9]")
{
    Rig rig;
    rig.send_to(MpeOutput{.channels = 2});
    rig.play({{.pitch = 60, .length = 4 * quarter},
              {.pitch = 64, .start = quarter / 8, .length = 4 * quarter},
              {.pitch = 67, .start = quarter / 4, .length = 4 * quarter}});
    rig.device.step(beat / 2);
    rig.send_to(std::nullopt);
    rig.engine.update(rig.project);
    rig.device.step(beat / 2);

    Heard heard;
    for (const auto& event : rig.device.midi_events(0)) {
        heard.take(event.message);
    }
    CHECK(heard.input.lower().channels == 0);
    CHECK(heard.starts == 3);
    CHECK(heard.ends == 3); // the third took the channel of the first
}

TEST_CASE("The MPE of an output is kept with the Project", "[engine][MPE-9][PRJ-1]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    const MidiOutputTarget to{.port = "Synth",
                              .mpe = MpeOutput{.upper = true, .channels = 7, .range = 12}};
    project.set_track_midi_output(keys, to);
    const Project read = read_project_document(project_document(project), folder.path());
    CHECK(read.track(keys).midi_output == to);

    CHECK_THROWS_AS(project.set_track_midi_output(
                        keys, MidiOutputTarget{.port = "Synth", .mpe = MpeOutput{.channels = 0}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_midi_output(
                        keys, MidiOutputTarget{.port = "Synth", .mpe = MpeOutput{.range = 97}}),
                    std::invalid_argument);
}

TEST_CASE("A MIDI file is read as MPE if the user says so", "[engine][MPE-9][MID-2]")
{
    // Two notes on channels of their own, each with a bend and a pressure.
    const auto file = midi_file({{0x91, 60, 100},
                                 {0x92, 64, 90},
                                 {0xE1, 0, 96},
                                 {0xD2, 127, 0},
                                 {0x81, 60, 127},
                                 {0x92, 64, 0}});
    const auto plain = parse_midi_file(file);
    REQUIRE(plain.size() == 1);
    REQUIRE(plain[0].notes.size() == 2);
    CHECK(plain[0].notes[0].curves.none());
    CHECK(plain[0].controllers.size() == 2);

    const auto read = parse_midi_file(file, MidiFileNotes::mpe);
    REQUIRE(read.size() == 1);
    REQUIRE(read[0].notes.size() == 2);
    CHECK(read[0].controllers.empty());
    const MidiNote& low = read[0].notes[0];
    CHECK(low.pitch == 60);
    CHECK(low.start == quarter / 4);
    CHECK(low.length == quarter);
    CHECK(low.release == 127);
    CHECK(low.curves.value_at(Kind::bend, quarter * 3 / 4) == Approx(24.0).margin(0.01));
    CHECK(low.curves.points(Kind::pressure).empty());
    const MidiNote& high = read[0].notes[1];
    CHECK(high.curves.value_at(Kind::pressure, quarter * 3 / 4) == Approx(1.0));
    CHECK(high.curves.points(Kind::bend).empty());

    // One with all its notes on a channel is not MPE, whatever is said.
    const auto one = parse_midi_file(midi_file({{0x90, 60, 100}, {0xE0, 0, 96}, {0x80, 60, 64}}),
                                     MidiFileNotes::mpe);
    REQUIRE(one.size() == 1);
    CHECK(one[0].notes.at(0).curves.none());
    CHECK(one[0].controllers.size() == 1);
}

TEST_CASE("A key's own pressure in a MIDI file is its note's", "[engine][MPE-2][MID-2]")
{
    const auto read = parse_midi_file(
        midi_file({{0x90, 60, 100}, {0xA0, 60, 127}, {0x80, 60, 64}}));
    REQUIRE(read.size() == 1);
    CHECK(read[0].notes.at(0).curves.value_at(Kind::pressure, quarter / 3) == Approx(1.0));
}

TEST_CASE("The expression of notes is thinned and cleared", "[engine][MPE-4]")
{
    AutomationPoints many;
    for (Tick n = 0; n <= 100; ++n) {
        many.push_back({.tick = n * 100, .value = static_cast<double>(n) / 100.0
                                                  + (n % 2 == 0 ? 0.001 : -0.001) * (n % 100 ? 1 : 0)});
    }
    const std::vector<MidiNote> notes{
        {.pitch = 60, .length = 10'000, .curves = NoteCurves().with(Kind::pressure, many)},
        {.pitch = 64, .length = 10'000, .curves = NoteCurves().with(Kind::pressure, many)}};
    const std::array<std::size_t, 1> first{0};
    const ChangedNotes thin = thin_expression(notes, first, 0.01);
    CHECK(thin.notes[0].curves.points(Kind::pressure).size() < 5);
    CHECK(thin.notes[0].curves.value_at(Kind::pressure, 5'000) == Approx(0.5).margin(0.02));
    CHECK(thin.notes[1] == notes[1]);
    CHECK(clear_expression(notes, first).notes[0].curves.none());
    CHECK(clear_expression(notes, first).notes[1] == notes[1]);
}

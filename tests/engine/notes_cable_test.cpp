// SPDX-License-Identifier: AGPL-3.0-or-later

// Cables that carry notes (TOOL-49), what they go to (TOOL-51), and the module Notes to CV
// (TOOL-54). The loopback device records what each track sends (TEST-2).

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/quantizer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t block_frames = 64;
constexpr std::uint64_t delay = block_frames; // of notes that come in (SYNC-6)

struct Ev {
    std::uint64_t frame = 0;
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0; // 0 as it ends

    friend bool operator==(const Ev&, const Ev&) = default;
};
std::ostream& operator<<(std::ostream& out, const Ev& ev)
{
    return out << "{frame " << ev.frame << " pitch " << int{ev.pitch} << " vel "
               << int{ev.velocity} << "}";
}

// MIDI Tracks "A", "B" and "C", each sending to a port of its own. "A" plays what comes in.
struct Rig {
    Rig()
        : device(engine, AudioFormat{.sample_rate = 48'000.0,
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 2,
                                     .midi_output_ports = 3,
                                     .midi_input_ports = 1})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_output(a, MidiOutputTarget{.port = "Out A", .channel = 1});
        project.set_track_midi_output(b, MidiOutputTarget{.port = "Out B", .channel = 1});
        project.set_track_midi_output(c, MidiOutputTarget{.port = "Out C", .channel = 1});
        for (const TrackId track : {b, c}) {
            project.set_track_midi_input(track, MidiInputSource{.monitor = InputMonitor::off});
        }
        project.set_track_midi_input(a,
                                     MidiInputSource{.port = "Keys", .monitor = InputMonitor::on});
        engine.set_midi_outputs({{"Out A"}, {"Out B"}, {"Out C"}});
        engine.set_midi_inputs({{.name = "Keys"}});
    }
    ~Rig() { device.stop(); }

    AmountId patch(const ModulationSource& from, const NotesInput& to, NotesJack jack)
    {
        return project.add_offset(from, NotesJackDestination{.to = to, .jack = jack}, 1.0);
    }
    // The pitch, the gate and the velocity of a Notes to CV into the jacks.
    void patch_outputs(ModulatorId from, const NotesInput& to)
    {
        patch(ModuleOutput{from, NotesToCv::pitch}, to, NotesJack::pitch);
        patch(ModuleOutput{from, NotesToCv::gate}, to, NotesJack::gate);
        patch(ModuleOutput{from, NotesToCv::velocity}, to, NotesJack::velocity);
    }
    void press(std::uint64_t frame, std::uint8_t pitch, std::uint8_t velocity = 100)
    {
        device.send_midi(0, frame, MidiMessage::note_on(0, pitch, velocity));
    }
    void release(std::uint64_t frame, std::uint8_t pitch)
    {
        device.send_midi(0, frame, MidiMessage::note_off(0, pitch));
    }
    void run(std::size_t frames, std::size_t step = block_frames)
    {
        for (std::size_t ran = 0; ran < frames; ran += step) {
            device.step(step);
        }
    }
    [[nodiscard]] std::vector<Ev> heard(std::uint32_t output) const
    {
        std::vector<Ev> events;
        for (const auto& event : device.midi_events(output)) {
            const MidiMessage& m = event.message;
            REQUIRE((m.is_note_on() || m.is_note_off()));
            events.push_back(
                Ev{event.frame, m.data1, m.is_note_on() ? m.data2 : std::uint8_t{0}});
        }
        return events;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId a = project.add_midi_track("A");
    TrackId b = project.add_midi_track("B");
    TrackId c = project.add_midi_track("C");
    Engine engine;
    LoopbackDevice device;
};


// C, E and G.
Quantizer triad()
{
    Quantizer quantizer{.chosen = {}};
    quantizer.chosen[0] = quantizer.chosen[4] = quantizer.chosen[7] = true;
    return quantizer;
}

std::vector<NotesCable> cables_to(const Project& project, const NotesInput& to)
{
    std::vector<NotesCable> all = project.notes_cables();
    std::erase_if(all, [&to](const NotesCable& cable) { return cable.to != to; });
    return all;
}

} // namespace

TEST_CASE("Notes to CV and back again are the same notes on the same samples",
          "[engine][TOOL-54][TOOL-51][TOOL-49]")
{
    Rig rig;
    const ModulatorId module = rig.project.add_notes_to_cv(rig.project.add_audio_track("Audio"));
    CHECK(rig.project.notes_cables().empty()); // nothing there has notes
    rig.project.add_notes_cable(rig.a, module);
    rig.patch_outputs(module, rig.b);
    rig.engine.update(rig.project);
    rig.press(3, 60);
    rig.release(64, 60);
    rig.press(127, 72, 1);
    rig.release(500, 72);
    rig.press(500, 35, 127);
    rig.release(630, 35);
    rig.run(960, GENERATE(as<std::size_t>{}, 64, 48, 7));
    CHECK(rig.heard(1)
          == std::vector<Ev>{{3 + delay, 60, 100},  {64 + delay, 60, 0},
                             {127 + delay, 72, 1},  {500 + delay, 72, 0},
                             {500 + delay, 35, 127}, {630 + delay, 35, 0}});
}

TEST_CASE("Of a chord the module puts out the note it is set to", "[engine][TOOL-54][TOOL-49]")
{
    Rig rig;
    const ModulatorId module = rig.project.add_notes_to_cv();
    rig.project.add_notes_cable(rig.a, module);
    Modulator highest = rig.project.modulator(module);
    highest.notes_to_cv()->which = NoteChoice::highest;
    rig.project.set_modulator(highest);
    rig.patch_outputs(module, rig.b);
    rig.engine.update(rig.project);
    rig.press(0, 60);
    rig.press(100, 64);
    rig.press(150, 62);
    rig.release(200, 64);
    rig.release(300, 62);
    rig.release(300, 60);
    rig.run(640);
    CHECK(rig.heard(1)
          == std::vector<Ev>{{delay, 60, 100},
                             {100 + delay, 60, 0}, {100 + delay, 64, 100},
                             {200 + delay, 64, 0}, {200 + delay, 62, 100},
                             {300 + delay, 62, 0}});
}

TEST_CASE("A module hears the notes that CV made, of two tracks at once",
          "[engine][TOOL-49][TOOL-51][TOOL-52]")
{
    Rig rig;
    // A's notes as CV into B, and B's by a notes cable into the module, beside those of A.
    const ModulatorId first = rig.project.add_notes_to_cv(rig.a);
    REQUIRE(cables_to(rig.project, first).size() == 1); // its own track's, from the start
    rig.patch_outputs(first, rig.b);
    const ModulatorId second = rig.project.add_notes_to_cv();
    rig.project.add_notes_cable(rig.b, second);
    rig.project.add_notes_cable(rig.a, second);
    rig.patch_outputs(second, rig.c);
    rig.engine.update(rig.project);
    rig.press(10, 60);
    rig.release(200, 60);
    rig.run(640);
    CHECK(rig.heard(1) == std::vector<Ev>{{10 + delay, 60, 100}, {200 + delay, 60, 0}});
    // Both hold the same note, which ends with the last of them.
    const std::vector<Ev> heard = rig.heard(2);
    REQUIRE(heard.size() >= 2);
    CHECK(heard.front() == Ev{10 + delay, 60, 100});
    CHECK(heard.back() == Ev{200 + delay, 60, 0});
}

TEST_CASE("No note hangs when a cable is taken out, or all sound is stopped",
          "[engine][TOOL-49][MID-11][RT-2]")
{
    Rig rig;
    const ModulatorId module = rig.project.add_notes_to_cv();
    const NotesCableId cable = rig.project.add_notes_cable(rig.a, module);
    rig.patch_outputs(module, rig.b);
    rig.engine.update(rig.project);
    rig.press(10, 60);
    rig.run(256);
    REQUIRE(rig.heard(1).size() == 1);
    SECTION("the cable")
    {
        rig.project.remove_notes_cable(cable);
        rig.engine.update(rig.project);
    }
    SECTION("all sound")
    {
        rig.engine.stop_all_sound();
    }
    rig.run(48'000);
    std::vector<Ev> heard;
    for (const auto& event : rig.device.midi_events(1)) {
        if (event.message.is_note_on() || event.message.is_note_off()) {
            heard.push_back({event.frame, event.message.data1,
                             event.message.is_note_on() ? event.message.data2 : std::uint8_t{0}});
        }
    }
    REQUIRE(heard.size() == 2);
    CHECK(heard.back().velocity == 0);
}

TEST_CASE("A chord goes through a Quantizer as a chord, on the same samples",
          "[engine][TOOL-12][TOOL-49]")
{
    Rig rig;
    const ModulatorId first = rig.project.add_tool(triad());
    // On from one to the other, which leaves it as it is, and to a track by notes and by CV.
    const ModulatorId second = rig.project.add_tool(Quantizer{});
    rig.project.add_notes_cable(rig.a, first);
    rig.project.add_notes_cable(first, second);
    rig.project.add_notes_cable(second, rig.b);
    rig.patch(ModuleOutput{second, Quantizer::pitch}, rig.c, NotesJack::pitch);
    rig.patch(ModuleOutput{second, Quantizer::gate_out}, rig.c, NotesJack::gate);
    rig.engine.update(rig.project);
    rig.press(3, 61, 90);
    rig.press(3, 65, 80);
    rig.press(3, 68, 70);
    rig.release(200, 65);
    rig.release(300, 61);
    rig.press(400, 60); // beside the 68, and then on the same step as this
    rig.press(420, 59);
    rig.release(500, 60);
    rig.release(530, 59);
    rig.release(531, 68);
    rig.run(960, GENERATE(as<std::size_t>{}, 64, 48, 7));
    CHECK(rig.heard(1)
          == std::vector<Ev>{{3 + delay, 60, 90}, {3 + delay, 64, 80}, {3 + delay, 67, 70},
                             {200 + delay, 64, 0}, {300 + delay, 60, 0},
                             {400 + delay, 60, 100}, {530 + delay, 60, 0},
                             {531 + delay, 67, 0}});
    // The CV is of the most recent.
    const std::vector<Ev> cv = rig.heard(2);
    REQUIRE(cv.size() >= 2);
    CHECK(cv.back() == Ev{531 + delay, 67, 0});
    CHECK(std::ranges::count(cv, Ev{400 + delay, 60, 100}) == 1);
}

TEST_CASE("The Quantizer makes a note of each new step, held until the next",
          "[engine][TOOL-12][TOOL-51]")
{
    Rig rig;
    const ModulatorId quantizer = rig.project.add_tool(triad());
    rig.project.add_notes_cable(quantizer, rig.b);
    const ModulatorId lfo = rig.project.add_lfo();
    Modulator slow = rig.project.modulator(lfo);
    slow.kind = Lfo{.waveform = LfoWaveform::triangle, .rate_hz = 1.0};
    rig.project.set_modulator(slow);
    const AmountId amount = rig.project.add_offset(
        ModuleOutput(lfo, 0), ModulatorSettingDestination{quantizer, Quantizer::signal}, 0.2);
    rig.engine.update(rig.project);
    rig.run(48'000);
    const std::vector<Ev> notes = rig.heard(1);
    REQUIRE(notes.size() > 10);
    for (std::size_t n = 0; n < notes.size(); ++n) {
        CAPTURE(n, notes[n]);
        if (n % 2 == 0) {
            CHECK(notes[n].velocity == 100);
            CHECK((notes[n].pitch % 12 == 0 || notes[n].pitch % 12 == 4
                   || notes[n].pitch % 12 == 7));
        } else {
            CHECK(notes[n] == Ev{notes[n].frame, notes[n - 1].pitch, 0});
            CHECK((n + 1 == notes.size() || notes[n + 1].frame == notes[n].frame));
        }
    }
    // The last ends when nothing is patched there any more.
    rig.project.remove_amount(amount);
    rig.engine.update(rig.project);
    rig.run(4800);
    CHECK(rig.heard(1).back().velocity == 0);
    CHECK(rig.heard(1).size() % 2 == 0);
}

TEST_CASE("No note of a module hangs when its cable is taken out, at either end",
          "[engine][TOOL-12][TOOL-49][RT-2]")
{
    Rig rig;
    const ModulatorId quantizer = rig.project.add_tool(triad());
    const NotesCableId in = rig.project.add_notes_cable(rig.a, quantizer);
    const NotesCableId out = rig.project.add_notes_cable(quantizer, rig.b);
    rig.engine.update(rig.project);
    rig.press(10, 61);
    rig.press(10, 68);
    rig.run(256);
    REQUIRE(rig.heard(1) == std::vector<Ev>{{10 + delay, 60, 100}, {10 + delay, 67, 100}});
    SECTION("before it")
    {
        rig.project.remove_notes_cable(in);
    }
    SECTION("after it, by itself")
    {
        rig.project.remove_notes_cable(out);
    }
    SECTION("after it, beside another")
    {
        rig.project.remove_notes_cable(out);
        rig.project.add_notes_cable(rig.project.add_tool(triad()), rig.b);
    }
    SECTION("with the module")
    {
        rig.project.remove_modulator(quantizer);
        CHECK(rig.project.notes_cables().empty());
    }
    SECTION("while another edit is made, it goes on")
    {
        rig.project.add_lfo();
        rig.engine.update(rig.project);
        rig.run(640);
        CHECK(rig.heard(1).size() == 2);
        rig.release(1000, 61);
        rig.release(1000, 68);
    }
    rig.engine.update(rig.project);
    rig.run(640);
    const std::vector<Ev> notes = rig.heard(1);
    REQUIRE(notes.size() == 4);
    CHECK(notes[2].velocity == 0);
    CHECK(notes[3].velocity == 0);
    CHECK(notes[2].pitch + notes[3].pitch == 127);
}

TEST_CASE("Notes do not go round, and a cable from a module is saved and copied",
          "[engine][TOOL-48][TOOL-49][TOOL-50][PRJ-3]")
{
    Rig rig;
    Project& project = rig.project;
    const ModulatorId first = project.add_tool(triad());
    const ModulatorId second = project.add_tool(Quantizer{});
    const ModulatorId cv = project.add_notes_to_cv();
    CHECK(project.sends_notes(first));
    CHECK(project.takes_notes(first));
    CHECK_FALSE(project.has_notes_jacks(first)); // it has inputs of its own
    CHECK_FALSE(project.sends_notes(cv));
    CHECK(project.has_notes_jacks(cv));
    CHECK_THROWS_AS(project.add_offset(ModuleOutput(cv, 0),
                                       NotesJackDestination{.to = first, .jack = NotesJack::gate},
                                       1.0),
                    std::exception);
    CHECK_THROWS_AS(project.add_notes_cable(cv, first), std::invalid_argument);
    CHECK_THROWS_AS(project.add_notes_cable(first, first), std::invalid_argument);
    (void)project.add_notes_cable(first, second);
    CHECK_THROWS_AS(project.add_notes_cable(second, first), std::invalid_argument);
    (void)project.add_notes_cable(second, rig.b);
    project.set_track_midi_input(rig.c, MidiInputSource{.track = rig.b});
    CHECK_THROWS_AS(project.add_notes_cable(rig.c, first), std::invalid_argument);
    (void)project.add_notes_cable(rig.a, first);
    REQUIRE(project.notes_cables().size() == 3);

    CHECK(read_project_document(project_document(project), rig.folder.path()).notes_cables()
          == project.notes_cables());

    // A copy of a module takes what that takes; what it sends to stays its own.
    const ModulatorId copy = project.duplicate_modulator(second, false);
    const std::vector<NotesCable> to_copy = cables_to(project, copy);
    REQUIRE(to_copy.size() == 1);
    CHECK(to_copy.front().from == NotesSource{first});
    CHECK(cables_to(project, rig.b).size() == 1);
}

TEST_CASE("Only what sends notes and what takes them are joined, once", "[engine][TOOL-48][TOOL-49]")
{
    Rig rig;
    Project& project = rig.project;
    const TrackId audio = project.add_audio_track("Audio");
    const ModulatorId module = project.add_notes_to_cv();
    const DeviceId stack = project.add_device(rig.b, StackDevice::of(StackRole::instrument));
    const LayerId layer = project.add_layer(rig.b, stack);
    CHECK(project.takes_notes(rig.a));
    CHECK(project.takes_notes(module));
    CHECK(project.takes_notes(layer));
    CHECK_FALSE(project.takes_notes(audio));
    CHECK_FALSE(project.takes_notes(project.add_lfo()));

    (void)project.add_notes_cable(rig.a, module);
    (void)project.add_notes_cable(rig.a, layer);
    CHECK_THROWS_AS(project.add_notes_cable(rig.a, module), std::invalid_argument);
    CHECK_THROWS_AS(project.add_notes_cable(audio, module), std::invalid_argument);
    CHECK_THROWS_AS(project.add_notes_cable(rig.a, rig.b), std::invalid_argument);
    CHECK_THROWS_AS(project.add_notes_cable(rig.a, project.add_lfo()), std::invalid_argument);
    REQUIRE(project.notes_cables().size() == 2);

    SECTION("a cable goes with what it goes to")
    {
        project.remove_modulator(module);
        REQUIRE(project.notes_cables().size() == 1);
        project.remove_device(rig.b, stack);
        CHECK(project.notes_cables().empty());
    }
    SECTION("and with where it comes from")
    {
        project.remove_track(rig.a);
        CHECK(project.notes_cables().empty());
    }
    SECTION("undo brings it back")
    {
        const ProjectSnapshot before = project.snapshot();
        project.remove_notes_cable(project.notes_cables().front().id);
        CHECK_FALSE(project.snapshot() == before);
        project.restore(before);
        CHECK(project.notes_cables().size() == 2);
    }
}

TEST_CASE("A copy takes the same notes, or those of the track it comes to",
          "[engine][TOOL-49][MOD-18]")
{
    Rig rig;
    Project& project = rig.project;
    const ModulatorId own = project.add_notes_to_cv(rig.a);
    project.add_notes_cable(rig.b, own);
    const auto heard_by = [&project](ModulatorId module) {
        std::vector<TrackId> all;
        for (const NotesCable& cable : cables_to(project, module)) {
            all.push_back(std::get<TrackId>(cable.from));
        }
        return all;
    };
    REQUIRE(heard_by(own) == std::vector<TrackId>{rig.a, rig.b});
    SECTION("beside it")
    {
        CHECK(heard_by(project.duplicate_modulator(own, false)) == heard_by(own));
        CHECK(heard_by(project.duplicate_modulator(own, true)) == heard_by(own));
        CHECK(heard_by(own).size() == 2);
    }
    SECTION("on another track")
    {
        CHECK(heard_by(project.paste_modulator(project, own, rig.c))
              == std::vector<TrackId>{rig.c, rig.b});
    }
    SECTION("with its track")
    {
        const TrackId copy = project.duplicate_track(rig.a);
        const ModulatorId there = project.track(copy).modulators.front().id;
        CHECK(heard_by(there) == std::vector<TrackId>{copy, rig.b});
    }
    SECTION("moved")
    {
        project.move_modulator(own, rig.c);
        CHECK(heard_by(own) == std::vector<TrackId>{rig.b});
        const ModulatorId alone = project.add_notes_to_cv(rig.a);
        project.move_modulator(alone, rig.c);
        CHECK(heard_by(alone) == std::vector<TrackId>{rig.c});
    }
}

TEST_CASE("Notes cables and Notes to CV are saved and opened", "[engine][TOOL-50][TOOL-54][PRJ-3]")
{
    Rig rig;
    const ModulatorId module = rig.project.add_notes_to_cv(rig.a);
    Modulator lowest = rig.project.modulator(module);
    lowest.notes_to_cv()->which = NoteChoice::lowest;
    rig.project.set_modulator(lowest);
    const DeviceId stack = rig.project.add_device(rig.b, StackDevice::of(StackRole::instrument));
    const LayerId layer = rig.project.add_layer(rig.b, stack);
    rig.project.add_notes_cable(rig.c, layer);
    rig.patch(ModuleOutput{module, NotesToCv::gate}, layer, NotesJack::gate);
    rig.patch(ModuleOutput{module, NotesToCv::pitch}, module, NotesJack::pitch);

    const std::string text = project_document(rig.project);
    const Project opened = read_project_document(text, rig.folder.path());
    CHECK(opened.notes_cables() == rig.project.notes_cables());
    CHECK(opened.modulator(module) == rig.project.modulator(module));
    CHECK(opened.amounts() == rig.project.amounts());
    CHECK(project_document(opened) == text);
}

TEST_CASE("The outputs of Notes to CV have their names and ranges", "[engine][TOOL-54][TOOL-4][TOOL-43]")
{
    Rig rig;
    const Modulator& module = rig.project.modulator(rig.project.add_notes_to_cv(rig.a));
    REQUIRE(output_count(module.kind) == 4);
    CHECK(module_output_name(module.kind, NotesToCv::pitch) == "Pitch");
    CHECK(module_output_name(module.kind, NotesToCv::random) == "Random");
    CHECK(module.range(NotesToCv::gate).unipolar());
    CHECK_FALSE(module.range(NotesToCv::pitch).unipolar());
    CHECK_FALSE(rig.project.can_be_per_voice(module.id));
}

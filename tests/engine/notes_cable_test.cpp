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

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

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
        patch(ModuleOutput{from, CvNotesToCv::pitch}, to, NotesJack::pitch);
        patch(ModuleOutput{from, CvNotesToCv::gate}, to, NotesJack::gate);
        patch(ModuleOutput{from, CvNotesToCv::velocity}, to, NotesJack::velocity);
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
            all.push_back(cable.from);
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
    rig.patch(ModuleOutput{module, CvNotesToCv::gate}, layer, NotesJack::gate);
    rig.patch(ModuleOutput{module, CvNotesToCv::pitch}, module, NotesJack::pitch);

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
    CHECK(module_output_name(module.kind, CvNotesToCv::pitch) == "Pitch");
    CHECK(module_output_name(module.kind, CvNotesToCv::random) == "Random");
    CHECK(module.range(CvNotesToCv::gate).unipolar());
    CHECK_FALSE(module.range(CvNotesToCv::pitch).unipolar());
    CHECK_FALSE(rig.project.can_be_per_voice(module.id));
}

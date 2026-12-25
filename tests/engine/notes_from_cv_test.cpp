// SPDX-License-Identifier: AGPL-3.0-or-later

// CV patched to what a MIDI Track takes makes notes (TOOL-51), as if they had been played
// (TOOL-52). The loopback device records what each track sends (TEST-2).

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
#include <optional>
#include <ostream>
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

    AmountId patch(const ModulationSource& from, TrackId to, NotesJack jack)
    {
        return project.add_offset(from, NotesJackDestination{.track = to, .jack = jack}, 1.0);
    }
    // The pitch, the gate and the velocity of a track's notes into another's jacks.
    void patch_notes(TrackId from, TrackId to)
    {
        patch(NoteValueSource{.track = from, .value = NoteValue::pitch}, to, NotesJack::pitch);
        patch(NoteValueSource{.track = from, .value = NoteValue::gate}, to, NotesJack::gate);
        patch(NoteValueSource{.track = from, .value = NoteValue::velocity}, to,
              NotesJack::velocity);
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

} // namespace

TEST_CASE("Pitch, gate and velocity patched to a track are its notes, on the same samples",
          "[engine][TOOL-51][TOOL-52]")
{
    Rig rig;
    // Through a track that comes later in the Grid, and one that comes before it.
    rig.patch_notes(rig.a, rig.c);
    rig.patch_notes(rig.c, rig.b);
    rig.engine.update(rig.project);
    rig.press(3, 60);
    rig.release(64, 60);
    rig.press(63 + 64, 72, 1);
    rig.release(500, 72);
    rig.press(500, 35, 127);
    rig.release(630, 35);
    rig.run(960, GENERATE(as<std::size_t>{}, 64, 48, 7));
    const std::vector<Ev> expected{{3 + delay, 60, 100},  {64 + delay, 60, 0},
                                   {127 + delay, 72, 1},  {500 + delay, 72, 0},
                                   {500 + delay, 35, 127}, {630 + delay, 35, 0}};
    CHECK(rig.heard(2) == expected);
    CHECK(rig.heard(1) == expected);
}

TEST_CASE("Of a chord the CV has the most recent note", "[engine][TOOL-51][TOOL-6]")
{
    Rig rig;
    rig.patch_notes(rig.a, rig.b);
    rig.engine.update(rig.project);
    rig.press(0, 60);
    rig.press(100, 64);
    rig.release(200, 64);
    rig.release(300, 60);
    rig.run(640);
    const std::vector<Ev> notes = rig.heard(1);
    REQUIRE(notes.size() >= 4);
    CHECK(notes[0] == Ev{delay, 60, 100});
    CHECK(notes[1] == Ev{100 + delay, 60, 0});
    CHECK(notes[2] == Ev{100 + delay, 64, 100});
    CHECK(notes.back().velocity == 0);
}

TEST_CASE("A track that takes another's notes has those that CV makes there",
          "[engine][TOOL-52][TRK-26]")
{
    Rig rig;
    rig.patch_notes(rig.a, rig.b);
    rig.project.set_track_midi_input(rig.c, MidiInputSource{.track = rig.b});
    rig.engine.update(rig.project);
    rig.press(10, 60);
    rig.release(200, 60);
    rig.run(640);
    CHECK(rig.heard(2) == std::vector<Ev>{{10 + delay, 60, 100}, {200 + delay, 60, 0}});
}

TEST_CASE("Notes that CV makes sound beside those of the clip", "[engine][TOOL-52][MID-11]")
{
    Rig rig;
    rig.patch_notes(rig.a, rig.b);
    const Tick quarter = ticks_per_quarter_note;
    const ClipId own = rig.project.create_midi_clip(rig.b, 0).id;
    rig.project.add_midi_note(
        rig.project.clip_at(rig.b, 0),
        MidiNote{.pitch = 48, .start = 0, .length = quarter, .velocity = 80});
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.b, own));
    rig.press(1'000, 60);
    rig.press(1'500, 48);
    rig.release(2'000, 60);
    rig.release(30'000, 48);
    rig.run(32'000);
    // The pitch that both play sounds once, till the last of them ends.
    CHECK(rig.heard(1)
          == std::vector<Ev>{{0, 48, 80},
                             {1'000 + delay, 60, 100},
                             {1'500 + delay, 60, 0},
                             {1'500 + delay, 48, 0},
                             {1'500 + delay, 48, 100},
                             {30'000 + delay, 48, 0}});
}

TEST_CASE("A held note ends when the cable that made it goes, and once", "[engine][TOOL-51]")
{
    Rig rig;
    rig.patch_notes(rig.a, rig.b);
    rig.engine.update(rig.project);
    rig.press(0, 60);
    rig.run(640);
    REQUIRE(rig.heard(1) == std::vector<Ev>{{delay, 60, 100}});

    SECTION("an edit elsewhere leaves it")
    {
        rig.project.set_track_volume(rig.c, -6.0);
        (void)rig.project.add_midi_track("D");
        rig.engine.update(rig.project);
        rig.run(640);
        CHECK(rig.heard(1).size() == 1);
        rig.release(1'280, 60);
        rig.run(640);
        CHECK(rig.heard(1) == std::vector<Ev>{{delay, 60, 100}, {1'280 + delay, 60, 0}});
    }
    SECTION("the cables taken away")
    {
        while (!rig.project.amounts().empty()) {
            rig.project.remove_amount(rig.project.amounts().front().id);
        }
        rig.engine.update(rig.project);
        rig.run(640);
        rig.release(1'280, 60);
        rig.run(640);
        CHECK(rig.heard(1) == std::vector<Ev>{{delay, 60, 100}, {640, 60, 0}});
    }
}

TEST_CASE("An LFO patched to the gate plays a note each cycle, and starts an envelope with it",
          "[engine][TOOL-51][TOOL-47]")
{
    Rig rig;
    const ModulatorId lfo = rig.project.add_lfo();
    rig.project.set_lfo(lfo, {.waveform = LfoWaveform::square, .rate_hz = 100.0});
    rig.patch(lfo, rig.b, NotesJack::gate);
    // What the notes of that track start comes after them in the same block.
    rig.patch(NoteValueSource{.track = rig.b, .value = NoteValue::gate}, rig.c, NotesJack::gate);
    rig.engine.update(rig.project);
    rig.run(1'920);
    const std::vector<Ev> notes = rig.heard(1);
    REQUIRE(notes.size() >= 7);
    for (std::size_t n = 2; n < notes.size(); ++n) {
        CAPTURE(n);
        CHECK(notes[n].pitch == 60);
        CHECK(notes[n].velocity == (n % 2 == 0 ? 100 : 0));
        CHECK(notes[n].frame - notes[n - 2].frame == 480);
    }
    CHECK(rig.heard(2) == notes);
}

TEST_CASE("A track's own notes patched back to it go round a block late, and say so",
          "[engine][TOOL-51][FOL-8]")
{
    Rig rig;
    rig.patch_notes(rig.a, rig.b);
    const AmountId back = rig.patch(
        NoteValueSource{.track = rig.b, .value = NoteValue::velocity}, rig.b, NotesJack::pitch);
    rig.engine.update(rig.project);
    rig.press(0, 60);
    rig.release(300, 60);
    rig.run(640);
    CHECK(rig.heard(1).front() == Ev{delay, 60, 100});
    const auto late = rig.engine.amount_lateness(back);
    REQUIRE(late);
    CHECK(late->block);
}

TEST_CASE("Cables to a track's jacks are saved, opened and copied with it",
          "[engine][TOOL-51][PRJ-3][MOD-11]")
{
    Rig rig;
    rig.patch_notes(rig.a, rig.b);
    const std::string written = project_document(rig.project);
    const Project opened = read_project_document(written, rig.folder.path());
    CHECK(opened.amounts() == rig.project.amounts());
    CHECK(project_document(opened) == written);

    const TrackId copy = rig.project.duplicate_track(rig.b);
    REQUIRE(rig.project.amounts().size() == 6);
    CHECK(rig.project.amounts().back().destination
          == ModulationDestination{
              NotesJackDestination{.track = copy, .jack = NotesJack::velocity}});
    CHECK_FALSE(rig.project.has(
        NotesJackDestination{.track = rig.project.add_audio_track("D"), .jack = NotesJack::gate}));
}

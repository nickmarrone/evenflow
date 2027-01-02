// SPDX-License-Identifier: AGPL-3.0-or-later

// The note editor of the selected MIDI clip (UI-4, MID-20, MID-21): where
// time and pitch are on screen, what a double-click does, and that a note
// added while a clip plays is heard on its next pass.

#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/app/note_editor_model.hpp>
#include <evenflow/app/pitch_names.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_tostring.hpp>

namespace Catch {
// So that a failed comparison of notes shows them.
template <>
struct StringMaker<evenflow::engine::MidiNote> {
    static std::string convert(const evenflow::engine::MidiNote& n)
    {
        return "{pitch " + std::to_string(n.pitch) + ", start " + std::to_string(n.start)
               + ", length " + std::to_string(n.length) + ", velocity "
               + std::to_string(n.velocity) + "}";
    }
};
} // namespace Catch

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_outputs;
using Kind = NoteEditorModel::GridLine::Kind;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
constexpr int area_width = 1200;
constexpr int area_height = 240;
constexpr std::uint32_t sample_rate = 48000;

MidiNote note(std::uint8_t pitch, Tick start, Tick length, std::uint8_t velocity = 100)
{
    return MidiNote{.pitch = pitch, .start = start, .length = length, .velocity = velocity};
}

struct Rig {
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    AudioFormat format{.sample_rate = static_cast<double>(sample_rate),
                       .max_block_frames = 64,
                       .input_channels = 0,
                       .output_channels = 2,
                       .midi_output_ports = 1};
    LoopbackDevice device{engine, format};
    GroovesModel grooves{session, engine};
    NoteEditorModel editor{session, engine, grooves};
    std::size_t track_index = 0;
    TrackId track{};

    // A MIDI Track sending to port "Synth" on channel 3, with a one-bar clip
    // in Scene 0, selected and shown in an area of 1200 x 240 pixels.
    Rig()
    {
        session.project().set_launch_quantization(LaunchQuantization::none());
        track_index = session.grid().add_midi_track();
        REQUIRE(session.grid().create_midi_clip(track_index, 0).empty());
        track = session.project().tracks().at(track_index).id;
        session.project().set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 3});
        set_midi_outputs(engine, {{"Synth"}});
        engine.update(session.project());
        session.save_as(elsewhere.path() / "Baseline");
        REQUIRE_FALSE(session.has_unsaved_changes());
        session.grid().select_slot(track_index, 0);
        editor.set_size(area_width, area_height);
        editor.refresh();
    }
    ~Rig() { device.stop(); }

    const MidiClip& clip() { return *session.project().tracks().at(track_index).slots.at(0).clip.midi(); }
    [[nodiscard]] NoteEditorModel::Target target() const { return editor.view().target; }
    // A double-click on a pitch's row, at a tick.
    NoteEditorModel::Result click(Tick tick, int pitch, int dx = 0)
    {
        return editor.double_click(target(), editor.x_of(tick) + dx, editor.y_of(pitch) + 5);
    }
    // Puts a note in the clip without going through the editor.
    void put(const MidiNote& n)
    {
        session.project().add_midi_note(session.project().clip_at(track, 0), n);
        engine.update(session.project());
        editor.refresh();
    }
    // The same as a step that can be undone, so that undoing what comes after leaves it.
    void put_as_step(const std::vector<MidiNote>& notes)
    {
        session.editor().edit("Put Notes", [&] {
            for (const MidiNote& n : notes) {
                session.project().add_midi_note(session.project().clip_at(track, 0), n);
            }
        });
        editor.refresh();
    }
    [[nodiscard]] int x_at(Tick tick, int dx = 0) const { return editor.x_of(tick) + dx; }
    [[nodiscard]] int y_at(int pitch) const { return editor.y_of(pitch) + 5; }
    NoteEditorModel::Result press(Tick tick, int pitch, bool extend = false, int dx = 0)
    {
        return editor.press(target(), x_at(tick, dx), y_at(pitch), extend);
    }
    NoteEditorModel::Result drag_to(Tick tick, int pitch, bool copy = false, int dx = 0)
    {
        return editor.drag(x_at(tick, dx), y_at(pitch), copy);
    }
    NoteEditorModel::Result release_at(Tick tick, int pitch, bool copy = false, int dx = 0)
    {
        return editor.release(x_at(tick, dx), y_at(pitch), copy);
    }
    // A whole gesture on a note's body: press at `from`, release at `to`.
    NoteEditorModel::Result move(Tick from, int from_pitch, Tick to, int to_pitch, bool copy = false)
    {
        (void)press(from, from_pitch);
        (void)drag_to(to, to_pitch, copy);
        return release_at(to, to_pitch, copy);
    }
    [[nodiscard]] std::vector<MidiNote> selected_notes()
    {
        std::vector<MidiNote> found;
        for (const auto& box : editor.visible_notes()) {
            if (box.selected) {
                found.push_back(note(box.pitch, box.start, box.length, box.velocity));
            }
        }
        return found;
    }
    // The pitches and frames of what the port has received, as "on 64 @ 120000".
    [[nodiscard]] std::vector<std::string> heard() const
    {
        std::vector<std::string> events;
        for (const auto& record : device.midi_events(0)) {
            events.push_back(std::string(record.message.is_note_on() ? "on " : "off ")
                             + std::to_string(record.message.data1) + " @ "
                             + std::to_string(record.frame));
        }
        return events;
    }
};

} // namespace

TEST_CASE("The editor shows the selected MIDI clip and nothing else", "[app][UI-4][MID-20]")
{
    Rig rig;
    CHECK(rig.editor.view().shown);
    CHECK(rig.editor.view().length == bar);
    CHECK(rig.editor.view().region_end == bar);
    CHECK(rig.editor.view().signature == TimeSignature{});

    rig.session.grid().select_track(rig.track_index);
    CHECK(rig.editor.refresh());
    CHECK_FALSE(rig.editor.view().shown);
    CHECK(rig.editor.visible_notes().empty());
    CHECK(rig.editor.grid_lines().empty());
    CHECK(rig.editor.key_rows().empty());
    CHECK_FALSE(rig.editor.refresh());
}

TEST_CASE("Time runs across, fitted to the clip, and pitch runs down from 127",
          "[app][MID-20]")
{
    Rig rig;
    auto& editor = rig.editor;
    CHECK(editor.x_of(0) == 0);
    CHECK(editor.x_of(bar) == area_width);
    CHECK(editor.x_of(bar / 2) == area_width / 2);
    for (const int x : {0, 1, 599, 1199}) {
        CHECK(editor.x_of(editor.tick_at(x)) == x);
    }
    CHECK(editor.tick_at(-1) < 0);

    // Higher pitches are higher on screen, a row apart.
    CHECK(editor.y_of(61) == editor.y_of(60) - NoteEditorModel::row_height);
    for (const int pitch : {55, 60, 64}) {
        CHECK(editor.pitch_at(editor.y_of(pitch)) == pitch);
        CHECK(editor.pitch_at(editor.y_of(pitch) + NoteEditorModel::row_height - 1) == pitch);
    }
    CHECK_FALSE(editor.pitch_at(-1).has_value());
    CHECK_FALSE(editor.pitch_at(area_height).has_value());

    // An empty clip starts around middle C.
    const int middle = editor.y_of(60) + NoteEditorModel::row_height / 2;
    CHECK(std::abs(middle - area_height / 2) <= NoteEditorModel::row_height);
}

TEST_CASE("A clip with notes starts scrolled to them", "[app][MID-20]")
{
    Rig rig;
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(100, 0, quarter));
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(96, quarter, quarter));
    rig.session.grid().select_track(rig.track_index);
    rig.editor.refresh();
    rig.session.grid().select_slot(rig.track_index, 0);
    rig.editor.refresh();
    const auto notes = rig.editor.visible_notes();
    REQUIRE(notes.size() == 2);
    for (const auto& n : notes) {
        CHECK(n.rect.y >= 0);
        CHECK(n.rect.y + n.rect.height <= area_height);
    }
    CHECK(rig.editor.pitch_at(rig.editor.y_of(98)).has_value());
}

TEST_CASE("The grid step follows the zoom and stays wide enough to hit", "[app][MID-21]")
{
    // A 16th at a bar across 1200 pixels is 75 wide; a 32nd would be 37.
    CHECK(NoteEditorModel::step_for(bar / 1200.0) == bar / 16);
    CHECK(NoteEditorModel::step_for(bar / 4800.0) == bar / 64);
    CHECK(NoteEditorModel::step_for(bar / 300.0) == bar / 4);
    // So far out that nothing is wide enough: a whole note.
    CHECK(NoteEditorModel::step_for(1e6) == bar);

    Rig rig;
    CHECK(rig.editor.grid_step() == bar / 16);
    CHECK(rig.editor.zoom_by(2.0, 0));
    CHECK(rig.editor.grid_step() == bar / 32);
    const double pixels = static_cast<double>(rig.editor.grid_step()) / rig.editor.ticks_per_pixel();
    CHECK(pixels >= NoteEditorModel::min_step_width);
}

TEST_CASE("The time axis has the clip's bars, beats and steps, in its own time signature",
          "[app][MID-20]")
{
    Rig rig;
    const auto count = [](const std::vector<NoteEditorModel::GridLine>& lines, Kind kind) {
        return std::ranges::count(lines, kind, &NoteEditorModel::GridLine::kind);
    };
    auto lines = rig.editor.grid_lines();
    CHECK(count(lines, Kind::bar) == 1);
    CHECK(count(lines, Kind::beat) == 3);
    CHECK(count(lines, Kind::step) == 12);
    REQUIRE_FALSE(lines.empty());
    CHECK(lines.front().x == 0);
    CHECK(lines.front().label == "1");

    // 3/4 of its own, on a clip of two bars of that.
    rig.session.project().set_clip_time_signature(rig.session.project().clip_at(rig.track, 0),
        TimeSignature{3, 4});
    rig.session.project().set_midi_clip_length(rig.session.project().clip_at(rig.track, 0),
        6 * quarter);
    CHECK(rig.editor.refresh());
    CHECK(rig.editor.view().signature == TimeSignature{3, 4});
    lines = rig.editor.grid_lines();
    const auto second_bar = std::ranges::find(lines, std::string("2"), &NoteEditorModel::GridLine::label);
    REQUIRE(second_bar != lines.end());
    CHECK(second_bar->kind == Kind::bar);
    CHECK(second_bar->x == rig.editor.x_of(3 * quarter));
    CHECK(count(lines, Kind::bar) == 2);
    CHECK(count(lines, Kind::beat) == 4);

    // In 6/8 a beat is an eighth note.
    rig.session.project().set_clip_time_signature(rig.session.project().clip_at(rig.track, 0),
        TimeSignature{6, 8});
    rig.editor.refresh();
    lines = rig.editor.grid_lines();
    CHECK(count(lines, Kind::bar) == 2);
    CHECK(count(lines, Kind::beat) == 10);
}

TEST_CASE("The keyboard strip has a row for each pitch in view", "[app][MID-20]")
{
    Rig rig;
    const auto rows = rig.editor.key_rows();
    REQUIRE_FALSE(rows.empty());
    CHECK(rows.size() <= area_height / NoteEditorModel::row_height + 2);
    const auto c4 = std::ranges::find(rows, 60, &NoteEditorModel::KeyRow::pitch);
    REQUIRE(c4 != rows.end());
    CHECK(c4->label == "C4");
    CHECK_FALSE(c4->black);
    CHECK(c4->y == rig.editor.y_of(60));
    const auto c_sharp = std::ranges::find(rows, 61, &NoteEditorModel::KeyRow::pitch);
    REQUIRE(c_sharp != rows.end());
    CHECK(c_sharp->black);
    CHECK(c_sharp->label.empty());
    CHECK(evenflow::app::pitch_name(0) == "C-1");
    CHECK(evenflow::app::pitch_name(127) == "G9");
    int blacks = 0;
    for (int pitch = 0; pitch < 12; ++pitch) {
        blacks += NoteEditorModel::black_key(pitch) ? 1 : 0;
    }
    CHECK(blacks == 5);
}

TEST_CASE("Scrolling and zooming keep the view inside the clip and the pitches", "[app][MID-20]")
{
    Rig rig;
    auto& editor = rig.editor;
    // Fitted: there is nowhere to scroll across, and zooming out does nothing.
    CHECK_FALSE(editor.scroll_by(100, 0));
    CHECK_FALSE(editor.zoom_by(0.5, 0));
    CHECK_FALSE(editor.zoom_by(0.0, 0));
    CHECK_FALSE(editor.fit());

    // Zoomed in 4 times with the tick under x = 600 held still.
    const Tick held = editor.tick_at(600);
    CHECK(editor.zoom_by(4.0, 600));
    CHECK(std::abs(editor.tick_at(600) - held) <= static_cast<Tick>(editor.ticks_per_pixel()));
    CHECK(editor.x_of(bar) > area_width);
    CHECK(editor.scroll_by(100000, 0));
    CHECK(editor.x_of(bar) == area_width);
    CHECK_FALSE(editor.scroll_by(1, 0));
    CHECK(editor.scroll_by(-100000, 0));
    CHECK(editor.x_of(0) == 0);
    // The finest zoom has a sixty-fourth 64 pixels wide, no more.
    for (int i = 0; i < 20; ++i) {
        editor.zoom_by(2.0, 0);
    }
    CHECK(editor.x_of(bar / 64) == 64);
    CHECK(editor.fit());
    CHECK(editor.x_of(bar) == area_width);

    // Pitch scrolls from 127 at the top to 0 at the bottom.
    CHECK(editor.scroll_by(0, -100000));
    CHECK(editor.y_of(127) == 0);
    CHECK(editor.scroll_by(0, 100000));
    CHECK(editor.y_of(0) + NoteEditorModel::row_height == area_height);
    CHECK_FALSE(editor.scroll_by(0, 1));

    // The wheel: along pitch, along time (when zoomed in), or zoomed.
    CHECK(editor.wheel(1.0, false, false, 0));
    CHECK(editor.y_of(0) + NoteEditorModel::row_height > area_height);
    CHECK_FALSE(editor.wheel(1.0, true, false, 0)); // fitted
    CHECK(editor.wheel(1.0, false, true, 300));
    CHECK(editor.x_of(bar) > area_width);
    CHECK(editor.wheel(-1.0, false, true, 300));
}

TEST_CASE("Resizing a fitted editor refits it", "[app][MID-20]")
{
    Rig rig;
    rig.editor.set_size(600, area_height);
    CHECK(rig.editor.x_of(bar) == 600);
    CHECK(rig.editor.grid_step() == bar / 8);
    rig.editor.set_size(300, area_height);
    CHECK(rig.editor.x_of(bar) == 300);
    CHECK(rig.editor.grid_step() == bar / 4);
    CHECK(rig.editor.width() == 300);
    CHECK(rig.editor.height() == area_height);
}

TEST_CASE("A taller editor shows more above and below what was in the middle", "[app][MID-20]")
{
    Rig rig;
    const auto middle = rig.editor.pitch_at(area_height / 2);
    REQUIRE(middle);
    rig.editor.set_size(area_width, area_height * 2);
    CHECK(rig.editor.pitch_at(area_height) == middle);
    CHECK(rig.editor.pitch_at(0) > *middle);
    rig.editor.set_size(area_width, area_height / 2);
    CHECK(rig.editor.pitch_at(area_height / 4) == middle);
}

TEST_CASE("Double-clicking empty space adds a note of one grid step at velocity 100",
          "[app][MID-21]")
{
    Rig rig;
    const Tick step = rig.editor.grid_step();
    REQUIRE(step == bar / 16);

    // Part way into the third step, on E4: the note starts on the step.
    const auto result = rig.click(2 * step, 64, 20);
    CHECK(result.message.empty());
    REQUIRE(rig.clip().notes.size() == 1);
    CHECK(rig.clip().notes[0] == note(64, 2 * step, step, 100));
    CHECK(rig.session.has_unsaved_changes());

    // What to repaint is the note's place, and the model sees it.
    REQUIRE(result.dirty.has_value());
    CHECK(rig.editor.hit_at(rig.editor.x_of(2 * step) + 3, rig.editor.y_of(64) + 3)
          != NoteEditorModel::Hit::none);
    const auto boxes = rig.editor.visible_notes();
    REQUIRE(boxes.size() == 1);
    CHECK(boxes[0].pitch == 64);
    CHECK(boxes[0].velocity == 100);
    CHECK(boxes[0].rect.width == rig.editor.x_of(3 * step) - rig.editor.x_of(2 * step));
    CHECK(result.dirty->x <= boxes[0].rect.x);
    CHECK(result.dirty->x + result.dirty->width >= boxes[0].rect.x + boxes[0].rect.width);
    CHECK(result.dirty->y == boxes[0].rect.y);
    CHECK(rig.editor.refresh());
    CHECK(rig.editor.view().note_count == 1);
    CHECK(rig.editor.visible_notes().size() == 1);

    // A different pitch at the same time is another note.
    CHECK(rig.click(2 * step, 67).message.empty());
    CHECK(rig.clip().notes.size() == 2);
}

TEST_CASE("The step is the one the zoom gives", "[app][MID-21]")
{
    Rig rig;
    rig.editor.zoom_by(4.0, 0);
    const Tick step = rig.editor.grid_step();
    REQUIRE(step == bar / 64);
    CHECK(rig.click(10 * step, 60).message.empty());
    CHECK(rig.clip().notes.at(0) == note(60, 10 * step, step, 100));
}

TEST_CASE("Double-clicking a note deletes it, and only it", "[app][MID-21]")
{
    Rig rig;
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, 0, quarter));
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, quarter, quarter));
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(62, 0, quarter));
    rig.editor.refresh();
    rig.session.save();
    REQUIRE_FALSE(rig.session.has_unsaved_changes());

    const auto result = rig.click(quarter + quarter / 2, 60);
    CHECK(result.message.empty());
    CHECK(rig.clip().notes == std::vector<MidiNote>{note(60, 0, quarter), note(62, 0, quarter)});
    CHECK(rig.session.has_unsaved_changes());
    REQUIRE(result.dirty.has_value());
    CHECK(result.dirty->x <= rig.editor.x_of(quarter));
    CHECK(result.dirty->x + result.dirty->width >= rig.editor.x_of(2 * quarter));

    // On the same place now there is nothing: a note is added there instead.
    CHECK(rig.click(quarter + quarter / 2, 60).message.empty());
    CHECK(rig.clip().notes.size() == 3);
}

TEST_CASE("A very short note can still be hit", "[app][MID-21]")
{
    Rig rig;
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, quarter, 10));
    rig.editor.refresh();
    CHECK(rig.editor.hit_at(rig.editor.x_of(quarter), rig.editor.y_of(60) + 2)
          != NoteEditorModel::Hit::none);
    CHECK(rig.editor.hit_at(rig.editor.x_of(quarter) + 3, rig.editor.y_of(60) + 2)
          != NoteEditorModel::Hit::none);
    CHECK(rig.editor.hit_at(rig.editor.x_of(quarter) + 4, rig.editor.y_of(60) + 2)
          == NoteEditorModel::Hit::none);
    CHECK(rig.editor.hit_at(rig.editor.x_of(quarter) - 1, rig.editor.y_of(60) + 2)
          == NoteEditorModel::Hit::none);
    CHECK(rig.editor.hit_at(rig.editor.x_of(quarter), rig.editor.y_of(61) + 2)
          == NoteEditorModel::Hit::none);
}

TEST_CASE("A new note never changes one of the same pitch", "[app][MID-3][MID-21][MID-25]")
{
    Rig rig;
    const Tick step = rig.editor.grid_step();
    auto& project = rig.session.project();

    SECTION("it ends where the next note starts")
    {
        project.add_midi_note(project.clip_at(rig.track, 0), note(60, 3 * step + step / 2, step));
        rig.editor.refresh();
        CHECK(rig.click(3 * step, 60).message.empty());
        CHECK(rig.clip().notes
              == std::vector<MidiNote>{note(60, 3 * step, step / 2), note(60, 3 * step + step / 2, step)});
    }
    SECTION("it starts after an earlier note that its step starts in")
    {
        project.add_midi_note(project.clip_at(rig.track, 0), note(60, 4 * step, step / 2));
        rig.editor.refresh();
        // Empty space in the second half of the step.
        CHECK(rig.click(4 * step + step / 2, 60, 4).message.empty());
        CHECK(rig.clip().notes
              == std::vector<MidiNote>{note(60, 4 * step, step / 2),
                                       note(60, 4 * step + step / 2, step)});
    }
    SECTION("a note of another pitch does not matter")
    {
        project.add_midi_note(project.clip_at(rig.track, 0), note(61, 3 * step, 2 * step));
        rig.editor.refresh();
        CHECK(rig.click(3 * step, 60).message.empty());
        CHECK(rig.clip().notes.size() == 2);
        CHECK(rig.clip().notes[1] == note(61, 3 * step, 2 * step));
    }
}

TEST_CASE("Clicking past the end of the clip adds nothing", "[app][MID-21]")
{
    Rig rig;
    // A wide area: a one-bar clip then fills only part of it.
    rig.editor.set_size(5000, area_height);
    rig.editor.refresh();
    REQUIRE(rig.editor.clip_end_x() < 5000);
    const auto result =
        rig.editor.double_click(rig.target(), rig.editor.clip_end_x() + 10, rig.editor.y_of(60) + 2);
    CHECK(result.message == "That is past the end of the clip.");
    CHECK_FALSE(result.dirty.has_value());
    CHECK(rig.clip().notes.empty());
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("A note at the end of the clip is cut to fit it", "[app][MID-21]")
{
    Rig rig;
    // The clip is 322 560 ticks; the grid step is 20 160: make the last step
    // shorter than that.
    rig.session.project().set_midi_clip_length(rig.session.project().clip_at(rig.track, 0),
        bar - 5000);
    rig.editor.refresh();
    const Tick step = rig.editor.grid_step();
    CHECK(rig.click(bar - 5000 - 1000, 60).message.empty());
    REQUIRE(rig.clip().notes.size() == 1);
    CHECK(rig.clip().notes[0].start == bar - 5000 - 1000 - ((bar - 5000 - 1000) % step));
    CHECK(rig.clip().notes[0].end() == bar - 5000);
}

TEST_CASE("Notes past the part that plays are marked silent", "[app][MID-10][MID-20]")
{
    Rig rig;
    rig.session.project().set_midi_clip_region(rig.session.project().clip_at(rig.track, 0),
        bar / 4, bar / 2);
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, 0, bar / 8));
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, bar / 4, bar / 8));
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, bar / 2, bar / 8));
    rig.editor.refresh();
    CHECK(rig.editor.region_start_x() == rig.editor.x_of(bar / 4));
    CHECK(rig.editor.region_end_x() == rig.editor.x_of(bar / 2));
    const auto notes = rig.editor.visible_notes();
    REQUIRE(notes.size() == 3);
    CHECK(notes[0].silent);
    CHECK_FALSE(notes[1].silent);
    CHECK(notes[2].silent);
}

TEST_CASE("Only the notes in view are drawn, however many the clip has", "[app][MID-20]")
{
    Rig rig;
    rig.session.project().set_midi_clip_length(rig.session.project().clip_at(rig.track, 0),
        256 * bar);
    for (Tick n = 0; n < 4000; ++n) {
        rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
                                            note(static_cast<std::uint8_t>(55 + n % 10), n * bar / 16, bar / 32));
    }
    rig.session.grid().select_track(rig.track_index);
    rig.editor.refresh();
    rig.session.grid().select_slot(rig.track_index, 0);
    rig.editor.refresh();
    REQUIRE(rig.editor.view().note_count == 4000);
    rig.editor.zoom_by(1e6, 0);
    const auto notes = rig.editor.visible_notes();
    CHECK(notes.size() < 100);
    CHECK_FALSE(notes.empty());
    for (const auto& n : notes) {
        CHECK(n.rect.x + n.rect.width >= 0);
        CHECK(n.rect.x < area_width);
    }
}

TEST_CASE("The velocity lane's bars are as tall as the velocity", "[app][MID-20]")
{
    CHECK(NoteEditorModel::velocity_bar_height(127, 50) == 50);
    CHECK(NoteEditorModel::velocity_bar_height(100, 50) == 39);
    CHECK(NoteEditorModel::velocity_bar_height(1, 50) == 2);
    CHECK(NoteEditorModel::velocity_bar_height(64, 0) == 2);
}

TEST_CASE("A double-click meant for a clip that has gone does nothing and says so",
          "[app][UI-4][MID-21]")
{
    Rig rig;

    SECTION("the clip was deleted")
    {
        const auto target = rig.target();
        REQUIRE(rig.session.grid().delete_selection());
        const auto result = rig.editor.double_click(target, 100, 100);
        CHECK(result.message == "That clip is no longer in the Project.");
        CHECK_FALSE(result.dirty.has_value());
    }
    SECTION("another Project was opened")
    {
        const auto target = rig.target();
        rig.session.save();
        const auto folder = rig.session.project().folder();
        rig.session.open(folder);
        // The same id is in the reopened Project, but it is not the one meant.
        const auto result = rig.editor.double_click(target, 100, 100);
        CHECK(result.message == "That clip is no longer in the Project.");
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(0).clip.midi()->notes.empty());
    }
    SECTION("another clip is selected")
    {
        const auto target = rig.target();
        REQUIRE(rig.session.grid().create_midi_clip(rig.track_index, 1).empty());
        rig.session.grid().select_slot(rig.track_index, 1);
        // The clip is there, but the editor is about to show another: not
        // this one's pixels.
        rig.editor.refresh();
        const auto result = rig.editor.double_click(target, 100, rig.editor.y_of(60) + 2);
        CHECK(result.message == "That clip is no longer in the Project.");
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(1).clip.midi()->notes.empty());
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(0).clip.midi()->notes.empty());
    }
}

TEST_CASE("A new selection starts at the clip, not where the last was scrolled", "[app][MID-20]")
{
    Rig rig;
    REQUIRE(rig.session.grid().create_midi_clip(rig.track_index, 1).empty());
    rig.editor.zoom_by(4.0, 0);
    rig.editor.scroll_by(300, -100);
    rig.session.grid().select_slot(rig.track_index, 1);
    CHECK(rig.editor.refresh());
    CHECK(rig.editor.x_of(0) == 0);
    CHECK(rig.editor.x_of(bar) == area_width);
    CHECK(rig.editor.view().target != Rig{}.target());
}

TEST_CASE("refresh says when something drawn has changed, and not otherwise", "[app][MID-20]")
{
    Rig rig;
    CHECK_FALSE(rig.editor.refresh());
    // A change from outside the editor.
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, 0, quarter));
    CHECK(rig.editor.refresh());
    CHECK_FALSE(rig.editor.refresh());
    // The same count of notes, but a note moved.
    rig.session.project().remove_midi_note(rig.session.project().clip_at(rig.track, 0), 0);
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(61, 0, quarter));
    CHECK(rig.editor.refresh());
    rig.session.project().set_midi_clip_region(rig.session.project().clip_at(rig.track, 0),
        0, bar / 2);
    CHECK(rig.editor.refresh());
    CHECK_FALSE(rig.editor.refresh());
    // Scrolling is the view's own business: the call says it moved.
    CHECK(rig.editor.scroll_by(0, 10));
    CHECK_FALSE(rig.editor.refresh());
}

TEST_CASE("A note added while a clip plays is heard on its next pass", "[app][MID-21][RT-2]")
{
    Rig rig;
    const Tick step = rig.editor.grid_step();
    REQUIRE(step == bar / 16);
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, 0, quarter));
    rig.editor.refresh();
    rig.engine.update(rig.session.project());
    const ClipId clip = rig.target().clip;
    REQUIRE(rig.engine.launch_clip(rig.track, clip));

    // At 120 BPM a bar is two seconds. Half way through the first pass, add E4
    // on the second beat, one grid step long.
    constexpr std::size_t bar_frames = 2 * sample_rate;
    rig.device.step(bar_frames / 2);
    CHECK(rig.heard() == std::vector<std::string>{"on 60 @ 0", "off 60 @ 24000"});
    REQUIRE(rig.click(quarter, 64).message.empty());

    // The rest of the first pass does not have it; the next does, and the
    // note that was already there still plays.
    rig.device.step(bar_frames);
    const std::vector<std::string> expected{
        "on 60 @ 0",
        "off 60 @ 24000",
        "on 60 @ " + std::to_string(bar_frames),
        "on 64 @ " + std::to_string(bar_frames + 24000),
        "off 60 @ " + std::to_string(bar_frames + 24000),
        "off 64 @ " + std::to_string(bar_frames + 24000 + 6000),
    };
    auto heard = rig.heard();
    // The two offs and the on that share a frame come in either order here.
    std::ranges::sort(heard);
    auto sorted = expected;
    std::ranges::sort(sorted);
    CHECK(heard == sorted);
}

TEST_CASE("A deleted note falls silent on the clip's next pass", "[app][MID-21][RT-2]")
{
    Rig rig;
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(60, 0, quarter));
    rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
        note(64, quarter, quarter));
    rig.editor.refresh();
    rig.engine.update(rig.session.project());
    REQUIRE(rig.engine.launch_clip(rig.track, rig.target().clip));
    constexpr std::size_t bar_frames = 2 * sample_rate;
    rig.device.step(bar_frames / 2);
    REQUIRE(rig.click(quarter + quarter / 2, 64).message.empty());
    rig.device.clear_midi_events();
    rig.device.step(bar_frames);
    const auto heard = rig.heard();
    // A note that was sounding when it was deleted still ends (MID-11), but
    // does not start again.
    CHECK(std::ranges::none_of(heard, [](const std::string& e) { return e.starts_with("on 64"); }));
    CHECK(std::ranges::any_of(heard, [](const std::string& e) { return e.find("on 60") == 0; }));
}

// ---- Selecting, moving, copying and resizing (MID-22 to MID-25) ------------------------

namespace {
constexpr Tick step_ticks = bar / 16; // the grid step of a fitted 1200-pixel editor
}

TEST_CASE("Clicking selects a note, a modifier adds and removes, empty space clears",
          "[app][MID-22]")
{
    Rig rig;
    rig.put(note(60, 2 * step_ticks, 2 * step_ticks));
    rig.put(note(64, 6 * step_ticks, 2 * step_ticks));
    const Tick a = 3 * step_ticks;
    const Tick b = 7 * step_ticks;
    CHECK(rig.editor.selected_count() == 0);
    rig.session.save();

    CHECK(rig.press(a, 60).dirty.has_value());
    CHECK(rig.release_at(a, 60).message.empty());
    CHECK(rig.selected_notes() == std::vector{note(60, 2 * step_ticks, 2 * step_ticks)});
    // Another click replaces the selection.
    (void)rig.press(b, 64);
    (void)rig.release_at(b, 64);
    CHECK(rig.selected_notes() == std::vector{note(64, 6 * step_ticks, 2 * step_ticks)});
    // With the modifier, the first is added; again, it is taken out.
    (void)rig.press(a, 60, true);
    (void)rig.release_at(a, 60, false);
    CHECK(rig.editor.selected_count() == 2);
    CHECK_FALSE(rig.editor.dragging());
    (void)rig.press(b, 64, true);
    (void)rig.release_at(b, 64);
    CHECK(rig.selected_notes() == std::vector{note(60, 2 * step_ticks, 2 * step_ticks)});
    // Empty space clears.
    (void)rig.press(0, 70);
    (void)rig.release_at(0, 70);
    CHECK(rig.editor.selected_count() == 0);
    // Selecting changes nothing in the Project.
    CHECK_FALSE(rig.session.has_unsaved_changes());
    CHECK(rig.clip().notes.size() == 2);
}

TEST_CASE("A click on one of several selected notes picks that note out, a drag does not",
          "[app][MID-22]")
{
    Rig rig;
    rig.put(note(60, 0, 2 * step_ticks));
    rig.put(note(64, 0, 2 * step_ticks));
    rig.editor.select_all(rig.target());
    REQUIRE(rig.editor.selected_count() == 2);
    (void)rig.press(step_ticks, 60);
    (void)rig.release_at(step_ticks, 60);
    CHECK(rig.selected_notes() == std::vector{note(60, 0, 2 * step_ticks)});

    rig.editor.select_all(rig.target());
    (void)rig.move(step_ticks, 60, 5 * step_ticks, 60);
    CHECK(rig.editor.selected_count() == 2);
    CHECK(rig.clip().notes == std::vector{note(60, 4 * step_ticks, 2 * step_ticks),
                                          note(64, 4 * step_ticks, 2 * step_ticks)});
}

TEST_CASE("Dragging a rectangle selects the notes it touches", "[app][MID-22]")
{
    Rig rig;
    rig.put(note(60, 2 * step_ticks, step_ticks));
    rig.put(note(62, 4 * step_ticks, step_ticks));
    rig.put(note(72, 4 * step_ticks, step_ticks));
    rig.put(note(60, 10 * step_ticks, step_ticks));

    // From above the second note's end, down to below the first note.
    (void)rig.press(step_ticks, 65);
    CHECK_FALSE(rig.editor.selection_rect().has_value()); // not yet a drag
    CHECK_FALSE(rig.drag_to(step_ticks, 65, false, 1).dirty.has_value());
    CHECK(rig.drag_to(5 * step_ticks, 59).dirty.has_value());
    CHECK(rig.editor.dragging());
    REQUIRE(rig.editor.selection_rect().has_value());
    CHECK(rig.editor.selection_rect()->x == rig.x_at(step_ticks));
    CHECK(rig.selected_notes() == std::vector{note(60, 2 * step_ticks, step_ticks),
                                              note(62, 4 * step_ticks, step_ticks)});
    // Shrinking the rectangle takes one out again.
    (void)rig.drag_to(3 * step_ticks, 59);
    CHECK(rig.selected_notes() == std::vector{note(60, 2 * step_ticks, step_ticks)});
    CHECK(rig.release_at(3 * step_ticks, 59).message.empty());
    CHECK_FALSE(rig.editor.selection_rect().has_value());
    CHECK_FALSE(rig.editor.dragging());
    CHECK(rig.editor.selected_count() == 1);

    // With the modifier it adds to what was selected.
    (void)rig.press(9 * step_ticks, 62, true);
    (void)rig.drag_to(12 * step_ticks, 58);
    (void)rig.release_at(12 * step_ticks, 58);
    CHECK(rig.selected_notes() == std::vector{note(60, 2 * step_ticks, step_ticks),
                                              note(60, 10 * step_ticks, step_ticks)});
    CHECK(rig.clip().notes.size() == 4);
}

TEST_CASE("Select all and clear selection", "[app][MID-22]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    rig.put(note(64, 5 * step_ticks, step_ticks));
    CHECK(rig.editor.select_all(rig.target()).dirty.has_value());
    CHECK(rig.editor.selected_count() == 2);
    CHECK_FALSE(rig.editor.select_all(rig.target()).dirty.has_value());
    CHECK(rig.editor.clear_selection(rig.target()).dirty.has_value());
    CHECK(rig.editor.selected_count() == 0);
    CHECK_FALSE(rig.editor.clear_selection(rig.target()).dirty.has_value());
    // A clip that is not the one shown is not touched.
    rig.session.grid().select_track(rig.track_index);
    rig.editor.refresh();
    CHECK(rig.editor.select_all(rig.target()).message == "That clip is no longer in the Project.");
}

TEST_CASE("The selection goes with notes that are gone and with the clip", "[app][MID-22]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    rig.put(note(64, 5 * step_ticks, step_ticks));
    rig.editor.select_all(rig.target());
    rig.session.project().remove_midi_note(rig.session.project().clip_at(rig.track, 0), 0);
    CHECK(rig.editor.refresh());
    CHECK(rig.editor.selected_count() == 1);

    // A double-click that deletes a selected note takes it out too.
    CHECK(rig.click(5 * step_ticks, 64).message.empty());
    CHECK(rig.editor.selected_count() == 0);

    rig.put(note(60, 0, step_ticks));
    rig.editor.select_all(rig.target());
    REQUIRE(rig.session.grid().create_midi_clip(rig.track_index, 1).empty());
    rig.session.grid().select_slot(rig.track_index, 1);
    rig.editor.refresh();
    CHECK(rig.editor.selected_count() == 0);
    rig.session.grid().select_slot(rig.track_index, 0);
    rig.editor.refresh();
    CHECK(rig.editor.selected_count() == 0);
}

TEST_CASE("Dragging moves the notes, one edit when the drag ends", "[app][MID-23]")
{
    Rig rig;
    rig.put(note(60, 2 * step_ticks, 2 * step_ticks));
    REQUIRE(rig.session.has_unsaved_changes()); // the put above
    rig.session.save();
    REQUIRE_FALSE(rig.session.has_unsaved_changes());
    const auto before = rig.clip().notes;

    (void)rig.press(3 * step_ticks, 60);
    CHECK(rig.drag_to(5 * step_ticks, 64).dirty.has_value());
    // Mid-drag the Project has not changed; the note is shown where it would
    // land, and the one that is there is faint.
    CHECK(rig.clip().notes == before);
    CHECK_FALSE(rig.session.has_unsaved_changes());
    const auto landing = rig.editor.landing_notes();
    REQUIRE(landing.size() == 1);
    CHECK(landing[0].pitch == 64);
    CHECK(landing[0].start == 4 * step_ticks);
    CHECK(landing[0].length == 2 * step_ticks);
    CHECK(landing[0].rect.x == rig.x_at(4 * step_ticks));
    CHECK(landing[0].rect.y == rig.editor.y_of(64));
    REQUIRE(rig.editor.visible_notes().size() == 1);
    CHECK(rig.editor.visible_notes()[0].lifted);
    // Moving the pointer on shows it somewhere else, still not an edit.
    (void)rig.drag_to(6 * step_ticks, 60);
    CHECK(rig.editor.landing_notes()[0].start == 5 * step_ticks);
    CHECK(rig.clip().notes == before);

    const auto result = rig.release_at(5 * step_ticks, 64);
    CHECK(result.message.empty());
    CHECK(result.dirty.has_value());
    CHECK(rig.clip().notes == std::vector{note(64, 4 * step_ticks, 2 * step_ticks)});
    CHECK(rig.session.has_unsaved_changes());
    CHECK_FALSE(rig.editor.dragging());
    CHECK(rig.editor.landing_notes().empty());
    // It stays selected, where it is now.
    CHECK(rig.selected_notes() == rig.clip().notes);
    CHECK_FALSE(rig.editor.visible_notes()[0].lifted);
}

TEST_CASE("A press that does not go far enough changes nothing", "[app][MID-23]")
{
    Rig rig;
    rig.put(note(60, 2 * step_ticks, 2 * step_ticks));
    rig.session.save();
    (void)rig.press(3 * step_ticks, 60);
    (void)rig.drag_to(3 * step_ticks, 60, false, 2);
    CHECK_FALSE(rig.editor.dragging());
    (void)rig.release_at(3 * step_ticks, 60, false, 2);
    // Far enough to start, but back where it began: nothing moves.
    (void)rig.press(3 * step_ticks, 60);
    (void)rig.drag_to(3 * step_ticks, 60, false, 20);
    CHECK(rig.editor.dragging());
    (void)rig.release_at(3 * step_ticks, 60, false, 5);
    CHECK(rig.clip().notes == std::vector{note(60, 2 * step_ticks, 2 * step_ticks)});
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("A move keeps each note's offset from the grid", "[app][MID-23][MID-26]")
{
    Rig rig;
    const Tick s = step_ticks;
    rig.put(note(60, 2 * s + s / 8, s / 2));
    rig.put(note(64, 3 * s + s / 16, s / 2));
    rig.editor.select_all(rig.target());
    // The pointer goes 3 steps and an eighth: the notes go 3 whole steps.
    (void)rig.press(2 * s + 3 * s / 8, 60);
    (void)rig.drag_to(5 * s + s / 2, 60);
    (void)rig.release_at(5 * s + s / 2, 60);
    CHECK(rig.clip().notes == std::vector{note(60, 5 * s + s / 8, s / 2),
                                          note(64, 6 * s + s / 16, s / 2)});
}

TEST_CASE("A modifier while dragging copies instead of moving", "[app][MID-23]")
{
    Rig rig;
    rig.put(note(60, 0, 2 * step_ticks, 90));
    rig.put(note(64, 0, 2 * step_ticks, 80));
    rig.editor.select_all(rig.target());
    (void)rig.press(step_ticks, 60);
    (void)rig.drag_to(5 * step_ticks, 60, true);
    CHECK_FALSE(rig.editor.visible_notes()[0].lifted); // the originals stay
    CHECK(rig.editor.landing_notes().size() == 2);
    (void)rig.release_at(5 * step_ticks, 60, true);
    CHECK(rig.clip().notes == std::vector{note(60, 0, 2 * step_ticks, 90),
                                          note(64, 0, 2 * step_ticks, 80),
                                          note(60, 4 * step_ticks, 2 * step_ticks, 90),
                                          note(64, 4 * step_ticks, 2 * step_ticks, 80)});
    // The copies are what is selected.
    CHECK(rig.editor.selected_count() == 2);
    CHECK(rig.selected_notes() == std::vector{note(60, 4 * step_ticks, 2 * step_ticks, 90),
                                              note(64, 4 * step_ticks, 2 * step_ticks, 80)});
    // Released without it, a drag that began as a copy is a move.
    (void)rig.press(5 * step_ticks, 60);
    (void)rig.drag_to(8 * step_ticks, 60, true);
    (void)rig.release_at(8 * step_ticks, 60, false);
    CHECK(rig.clip().notes.size() == 4);
    CHECK(rig.clip().notes[2].start == 7 * step_ticks);
}

TEST_CASE("A moved group stops at the clip's start and end and keeps its shape",
          "[app][MID-23]")
{
    Rig rig;
    const Tick s = step_ticks;
    rig.put(note(60, s, s));
    rig.put(note(62, 3 * s + s / 8, s));
    rig.editor.select_all(rig.target());
    // Far to the left: the first note reaches tick 0, the second keeps its
    // distance from it.
    (void)rig.press(s + s / 2, 60);
    (void)rig.drag_to(-20 * s, 60);
    (void)rig.release_at(-20 * s, 60);
    CHECK(rig.clip().notes == std::vector{note(60, 0, s), note(62, 2 * s + s / 8, s)});
    // Far to the right: the second note's end is the clip's end.
    (void)rig.press(s / 2, 60);
    (void)rig.drag_to(40 * s, 60);
    (void)rig.release_at(40 * s, 60);
    CHECK(rig.clip().notes == std::vector{note(60, bar - 3 * s - s / 8, s), note(62, bar - s, s)});
    CHECK(evenflow::engine::valid_notes(rig.clip().notes));
}

TEST_CASE("The arrow keys move the selection by a step, a semitone or an octave",
          "[app][MID-23]")
{
    Rig rig;
    rig.put(note(60, 4 * step_ticks, step_ticks));
    rig.put(note(126, 8 * step_ticks, step_ticks));
    const auto target = rig.target();
    rig.session.save();
    // Nothing selected, nothing moves.
    CHECK_FALSE(rig.editor.nudge(target, 1, 0).dirty.has_value());

    rig.editor.select_all(target);
    CHECK(rig.editor.nudge(target, 1, 0).dirty.has_value());
    CHECK(rig.clip().notes == std::vector{note(60, 5 * step_ticks, step_ticks),
                                          note(126, 9 * step_ticks, step_ticks)});
    (void)rig.editor.nudge(target, -2, 0);
    CHECK(rig.clip().notes[0].start == 3 * step_ticks);
    (void)rig.editor.nudge(target, 0, -1);
    CHECK(rig.clip().notes[0].pitch == 59);
    CHECK(rig.clip().notes[1].pitch == 125);
    // An octave up: the group stops where its top note reaches 127.
    (void)rig.editor.nudge(target, 0, 12);
    CHECK(rig.clip().notes[0].pitch == 61);
    CHECK(rig.clip().notes[1].pitch == 127);
    CHECK_FALSE(rig.editor.nudge(target, 0, 12).dirty.has_value());
    (void)rig.editor.nudge(target, 0, -127);
    CHECK(rig.clip().notes[0].pitch == 0);
    CHECK(rig.clip().notes[1].pitch == 66);
    // At the clip's start a step left goes only as far as tick 0, and then
    // nowhere.
    (void)rig.editor.nudge(target, -100, 0);
    CHECK(rig.clip().notes[0].start == 0);
    CHECK_FALSE(rig.editor.nudge(target, -1, 0).dirty.has_value());
    CHECK(rig.session.has_unsaved_changes());
    CHECK(evenflow::engine::valid_notes(rig.clip().notes));
}

TEST_CASE("Dragging a note's edge changes its start or its length", "[app][MID-24]")
{
    Rig rig;
    rig.put(note(60, 4 * step_ticks, 4 * step_ticks));
    const Tick end = 8 * step_ticks;
    REQUIRE(rig.editor.hit_at(rig.x_at(4 * step_ticks, 1), rig.y_at(60)) == NoteEditorModel::Hit::left_edge);
    REQUIRE(rig.editor.hit_at(rig.x_at(end, -2), rig.y_at(60)) == NoteEditorModel::Hit::right_edge);
    REQUIRE(rig.editor.hit_at(rig.x_at(6 * step_ticks), rig.y_at(60)) == NoteEditorModel::Hit::body);
    REQUIRE(rig.editor.hit_at(rig.x_at(end, 2), rig.y_at(60)) == NoteEditorModel::Hit::none);

    // The right edge to the right: longer.
    (void)rig.press(end, 60, false, -2);
    (void)rig.drag_to(end + 2 * step_ticks, 60, false, -2);
    CHECK(rig.editor.landing_notes().at(0).length == 6 * step_ticks);
    CHECK(rig.release_at(end + 2 * step_ticks, 60, false, -2).message.empty());
    CHECK(rig.clip().notes == std::vector{note(60, 4 * step_ticks, 6 * step_ticks)});
    // The left edge to the left: earlier and longer, the end where it was.
    (void)rig.press(4 * step_ticks, 60, false, 1);
    (void)rig.drag_to(2 * step_ticks, 62, false, 1);
    (void)rig.release_at(2 * step_ticks, 62, false, 1);
    CHECK(rig.clip().notes == std::vector{note(60, 2 * step_ticks, 8 * step_ticks)});
    // The left edge to the right shortens it from the front.
    (void)rig.press(2 * step_ticks, 60, false, 1);
    (void)rig.drag_to(7 * step_ticks, 60, false, 1);
    (void)rig.release_at(7 * step_ticks, 60, false, 1);
    CHECK(rig.clip().notes == std::vector{note(60, 7 * step_ticks, 3 * step_ticks)});
    // Never shorter than a tick, never past the clip's ends.
    (void)rig.press(7 * step_ticks, 60, false, 1);
    (void)rig.drag_to(60 * step_ticks, 60, false, 1);
    (void)rig.release_at(60 * step_ticks, 60, false, 1);
    CHECK(rig.clip().notes == std::vector{note(60, 10 * step_ticks - 1, 1)});
    (void)rig.press(10 * step_ticks - 1, 60, false, 3);
    (void)rig.drag_to(60 * step_ticks, 60, false, 3);
    (void)rig.release_at(60 * step_ticks, 60, false, 3);
    CHECK(rig.clip().notes == std::vector{note(60, 10 * step_ticks - 1, 6 * step_ticks + 1)});
    CHECK(rig.session.has_unsaved_changes());
}

TEST_CASE("Selected notes resize together by the same amount", "[app][MID-24]")
{
    Rig rig;
    rig.put(note(60, 2 * step_ticks, 2 * step_ticks));
    rig.put(note(64, 5 * step_ticks, 3 * step_ticks));
    rig.put(note(67, 9 * step_ticks, 2 * step_ticks)); // not selected
    rig.editor.select_all(rig.target());
    (void)rig.press(9 * step_ticks, 67, true); // takes the third out
    REQUIRE(rig.editor.selected_count() == 2);
    // Drag the first note's right edge one step to the right.
    (void)rig.press(4 * step_ticks, 60, false, -2);
    (void)rig.drag_to(5 * step_ticks, 60, false, -2);
    (void)rig.release_at(5 * step_ticks, 60, false, -2);
    CHECK(rig.clip().notes == std::vector{note(60, 2 * step_ticks, 3 * step_ticks),
                                          note(64, 5 * step_ticks, 4 * step_ticks),
                                          note(67, 9 * step_ticks, 2 * step_ticks)});
    // A note that is not selected is resized alone, and the selection moves to it.
    (void)rig.press(11 * step_ticks, 67, false, -2);
    (void)rig.drag_to(10 * step_ticks, 67, false, -2);
    (void)rig.release_at(10 * step_ticks, 67, false, -2);
    CHECK(rig.clip().notes[2] == note(67, 9 * step_ticks, step_ticks));
    CHECK(rig.editor.selected_count() == 1);
    // Left edges: both starts move, both ends stay.
    rig.editor.select_all(rig.target());
    (void)rig.press(2 * step_ticks, 60, false, 1);
    (void)rig.drag_to(step_ticks, 60, false, 1);
    (void)rig.release_at(step_ticks, 60, false, 1);
    CHECK(rig.clip().notes == std::vector{note(60, step_ticks, 4 * step_ticks),
                                          note(64, 4 * step_ticks, 5 * step_ticks),
                                          note(67, 8 * step_ticks, 2 * step_ticks)});
}

TEST_CASE("A moved note that covers another note's start removes it, and one that covers only "
          "its end shortens it",
          "[app][MID-25][MID-3]")
{
    const Tick s = step_ticks;
    SECTION("moving by the mouse onto another note of the same pitch")
    {
        Rig rig;
        rig.put(note(60, 0, 2 * s));
        rig.put(note(64, 6 * s, 4 * s));
        rig.put(note(64, 12 * s, 2 * s)); // covered only at its start by the move below
        // The first note goes to E and covers 5..7: the start of the E at 6 is
        // covered, so that one goes.
        (void)rig.move(s, 60, 6 * s, 64);
        CHECK(rig.clip().notes == std::vector{note(64, 5 * s, 2 * s), note(64, 12 * s, 2 * s)});
        CHECK(evenflow::engine::valid_notes(rig.clip().notes));
    }
    SECTION("covering only the end of the other note")
    {
        Rig rig;
        rig.put(note(64, 0, 4 * s));
        rig.put(note(60, 8 * s, 2 * s));
        // The C goes to E at step 2, inside the E that lasts to step 4.
        (void)rig.move(9 * s, 60, 3 * s, 64);
        CHECK(rig.clip().notes == std::vector{note(64, 0, 2 * s), note(64, 2 * s, 2 * s)});
    }
    SECTION("several notes moved at once, over each other and over a note that stays")
    {
        Rig rig;
        rig.put(note(60, 0, 2 * s));
        rig.put(note(60, 2 * s, 2 * s));
        rig.put(note(60, 4 * s, 2 * s)); // stays: covered at its start
        rig.put(note(60, 7 * s, 4 * s)); // stays: covered at its start by the second
        (void)rig.press(s, 60);
        (void)rig.press(3 * s, 60, true);
        REQUIRE(rig.editor.selected_count() == 2);
        // Two steps right: the first lands where the second was, the second
        // lands on the one at 4.
        CHECK(rig.editor.nudge(rig.target(), 2, 0).message.empty());
        CHECK(rig.clip().notes == std::vector{note(60, 2 * s, 2 * s), note(60, 4 * s, 2 * s),
                                              note(60, 7 * s, 4 * s)});
        // Three more steps: the second reaches 7 and covers the start of the
        // last note, which goes; the first lands where the second was.
        CHECK(rig.editor.nudge(rig.target(), 3, 0).message.empty());
        CHECK(rig.clip().notes == std::vector{note(60, 5 * s, 2 * s), note(60, 7 * s, 2 * s)});
        CHECK(evenflow::engine::valid_notes(rig.clip().notes));
    }
    SECTION("several notes moved at once over notes that stay, cut or removed")
    {
        Rig rig;
        rig.put(note(60, 0, 2 * s));
        rig.put(note(62, 0, 2 * s));
        rig.put(note(61, 0, 4 * s));
        rig.put(note(60, 3 * s, 4 * s)); // the moved C at 4 starts inside it: cut
        rig.put(note(62, 4 * s, 2 * s)); // the moved D at 4 covers its start: removed
        (void)rig.press(s, 60);
        (void)rig.press(s, 62, true);
        CHECK(rig.editor.nudge(rig.target(), 4, 0).message.empty());
        CHECK(rig.clip().notes == std::vector{note(61, 0, 4 * s), note(60, 3 * s, s),
                                              note(60, 4 * s, 2 * s), note(62, 4 * s, 2 * s)});
        CHECK(evenflow::engine::valid_notes(rig.clip().notes));
    }
    SECTION("a resize covering the next note")
    {
        Rig rig;
        rig.put(note(60, 0, 2 * s));
        rig.put(note(60, 3 * s, 2 * s));
        rig.put(note(60, 6 * s, 2 * s));
        // The first note's right edge to step 7: the second goes (start
        // covered), the third is cut to start at 7.
        (void)rig.press(2 * s, 60, false, -2);
        (void)rig.drag_to(7 * s, 60, false, -2);
        (void)rig.release_at(7 * s, 60, false, -2);
        CHECK(rig.clip().notes == std::vector{note(60, 0, 7 * s)});
    }
    SECTION("a resize of the left edge over the end of the note before")
    {
        Rig rig;
        rig.put(note(60, 0, 3 * s));
        rig.put(note(60, 4 * s, 2 * s));
        (void)rig.press(4 * s, 60, false, 1);
        (void)rig.drag_to(2 * s, 60, false, 1);
        (void)rig.release_at(2 * s, 60, false, 1);
        CHECK(rig.clip().notes == std::vector{note(60, 0, 2 * s), note(60, 2 * s, 4 * s)});
    }
    SECTION("a copy")
    {
        Rig rig;
        rig.put(note(60, 0, 4 * s));
        (void)rig.move(s, 60, 3 * s, 60, true);
        // Selected first by the press; the copy starts inside the original.
        CHECK(rig.clip().notes == std::vector{note(60, 0, 2 * s), note(60, 2 * s, 4 * s)});
    }
}

TEST_CASE("Delete removes the selected notes and never the clip", "[app][MID-22]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    rig.put(note(62, 0, step_ticks));
    rig.put(note(64, 0, step_ticks));
    CHECK_FALSE(rig.editor.delete_selected(rig.target()).dirty.has_value());
    rig.session.save();
    (void)rig.press(10, 60);
    (void)rig.release_at(10, 60);
    (void)rig.press(10, 64, true);
    (void)rig.release_at(10, 64);
    const auto result = rig.editor.delete_selected(rig.target());
    CHECK(result.message.empty());
    CHECK(result.dirty.has_value());
    CHECK(rig.clip().notes == std::vector{note(62, 0, step_ticks)});
    CHECK(rig.editor.selected_count() == 0);
    CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(0).clip.is_midi());
    CHECK(rig.session.has_unsaved_changes());
}

TEST_CASE("Edits to a clip that has gone, or a Project that was replaced, do nothing and say so",
          "[app][UI-4][MID-22]")
{
    Rig rig;
    rig.put(note(60, 0, 2 * step_ticks));
    rig.editor.select_all(rig.target());
    const auto target = rig.target();

    SECTION("the clip is deleted in the middle of a drag")
    {
        (void)rig.press(step_ticks, 60);
        (void)rig.drag_to(4 * step_ticks, 60);
        REQUIRE(rig.session.grid().delete_selection());
        const auto result = rig.release_at(4 * step_ticks, 60);
        CHECK(result.message == "That clip is no longer in the Project.");
        CHECK_FALSE(rig.editor.dragging());
    }
    SECTION("the Project is replaced in the middle of a drag")
    {
        (void)rig.press(step_ticks, 60);
        (void)rig.drag_to(4 * step_ticks, 60);
        rig.session.save();
        rig.session.open(rig.session.project().folder());
        const auto result = rig.release_at(4 * step_ticks, 60);
        CHECK(result.message == "That clip is no longer in the Project.");
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(0).clip.midi()->notes.size() == 1);
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(0).clip.midi()->notes[0]
              == note(60, 0, 2 * step_ticks));
    }
    SECTION("the keys and the mouse, after the clip is gone")
    {
        REQUIRE(rig.session.grid().delete_selection());
        const std::string gone = "That clip is no longer in the Project.";
        CHECK(rig.editor.press(target, 5, 5, false).message == gone);
        CHECK(rig.editor.nudge(target, 1, 0).message == gone);
        CHECK(rig.editor.delete_selected(target).message == gone);
        CHECK(rig.editor.clear_selection(target).message == gone);
    }
    SECTION("the notes changed under a drag")
    {
        (void)rig.press(step_ticks, 60);
        (void)rig.drag_to(4 * step_ticks, 60);
        rig.session.project().remove_midi_note(rig.session.project().clip_at(rig.track, 0), 0);
        rig.session.project().add_midi_note(rig.session.project().clip_at(rig.track, 0),
            note(70, 0, step_ticks));
        rig.editor.refresh();
        CHECK(rig.release_at(4 * step_ticks, 60).message.empty());
        CHECK(rig.clip().notes == std::vector{note(70, 0, step_ticks)});
    }
}

TEST_CASE("A note moved while a clip plays is heard moved on its next pass",
          "[app][MID-23][RT-2]")
{
    Rig rig;
    rig.put(note(60, 0, quarter));
    REQUIRE(rig.engine.launch_clip(rig.track, rig.target().clip));
    constexpr std::size_t bar_frames = 2 * sample_rate;
    rig.device.step(bar_frames / 2);
    CHECK(rig.heard() == std::vector<std::string>{"on 60 @ 0", "off 60 @ 24000"});

    // C up to E, one beat later, by dragging.
    REQUIRE(rig.move(quarter / 2, 60, quarter + quarter / 2, 64).message.empty());
    rig.device.clear_midi_events();
    rig.device.step(bar_frames);
    const auto heard = rig.heard();
    CHECK(std::ranges::none_of(heard, [](const std::string& e) { return e.starts_with("on 60"); }));
    CHECK(std::ranges::count(heard, "on 64 @ " + std::to_string(bar_frames + 24000)) == 1);
}

// ---- Snapping and the grid (MID-26) ------------------------------------------------

namespace {

// A note whose timing is loose, well off every grid.
MidiNote loose_note() { return note(60, 1234, 40'000); }

// Moves the loose note by the pointer going `distance` ticks on, from the
// note's body; `free` holds the modifier that ignores snapping.
Tick moved_start(Rig& rig, Tick distance, bool free = false)
{
    // Room for a move of any step up to a whole note, and a note wide enough to
    // be pressed on its body.
    rig.session.project().set_midi_clip_length(rig.session.project().clip_at(rig.track, 0),
        4 * bar);
    rig.engine.update(rig.session.project());
    rig.editor.refresh();
    const MidiNote start = loose_note();
    rig.put(start);
    const Tick from = start.start + 20'000;
    (void)rig.editor.press(rig.target(), rig.x_at(from), rig.y_at(60), false);
    (void)rig.editor.drag(rig.x_at(from + distance), rig.y_at(60), false, free);
    (void)rig.editor.release(rig.x_at(from + distance), rig.y_at(60), false, free);
    REQUIRE(rig.clip().notes.size() == 1);
    return rig.clip().notes[0].start;
}

} // namespace

TEST_CASE("The grid is chosen from 1/1 to 1/64, triplets included, or follows the zoom",
          "[app][MID-26]")
{
    const auto choices = NoteEditorModel::grid_choices();
    REQUIRE(choices.size() == 15);
    CHECK(choices.front() == NoteEditorModel::Grid{});
    CHECK(NoteEditorModel::grid_name(choices[0]) == "Follow zoom");
    CHECK(NoteEditorModel::grid_name({.division = 1, .triplet = false}) == "1/1");
    CHECK(NoteEditorModel::grid_name({.division = 16, .triplet = true}) == "1/16T");
    CHECK(NoteEditorModel::grid_name({.division = 64, .triplet = false}) == "1/64");
    CHECK(NoteEditorModel::step_of({.division = 1, .triplet = false}) == bar);
    CHECK(NoteEditorModel::step_of({.division = 4, .triplet = false}) == quarter);
    CHECK(NoteEditorModel::step_of({.division = 8, .triplet = true}) == bar / 12);
    CHECK(NoteEditorModel::step_of({.division = 64, .triplet = true}) == bar / 96);
    CHECK(NoteEditorModel::step_of({}) == 0);
    // Three triplet steps fill two straight ones.
    for (int division = 1; division <= 64; division *= 2) {
        CHECK(3 * NoteEditorModel::step_of({.division = division, .triplet = true})
              == 2 * NoteEditorModel::step_of({.division = division, .triplet = false}));
    }

    Rig rig;
    CHECK(rig.editor.grid() == NoteEditorModel::Grid{});
    CHECK(rig.editor.grid_step() == step_ticks);
    CHECK(rig.editor.set_grid({.division = 8, .triplet = true}));
    CHECK(rig.editor.grid_step() == bar / 12);
    // It does not follow the zoom any more.
    CHECK(rig.editor.zoom_by(2.0, 0));
    CHECK(rig.editor.grid_step() == bar / 12);
    // Not a choice: refused, nothing changes.
    CHECK_FALSE(rig.editor.set_grid({.division = 5, .triplet = false}));
    CHECK_FALSE(rig.editor.set_grid({.division = 0, .triplet = true}));
    CHECK_FALSE(rig.editor.set_grid({.division = 128, .triplet = false}));
    CHECK(rig.editor.grid() == NoteEditorModel::Grid{.division = 8, .triplet = true});
    CHECK(rig.editor.set_grid({}));
    CHECK(rig.editor.grid_step() == NoteEditorModel::step_for(rig.editor.ticks_per_pixel()));
}

TEST_CASE("A loosely timed note keeps its offset when moved one grid step, straight or triplet",
          "[app][MID-26]")
{
    for (const auto& grid : NoteEditorModel::grid_choices()) {
        if (grid.division == 0) {
            continue;
        }
        CAPTURE(NoteEditorModel::grid_name(grid));
        Rig rig;
        REQUIRE(rig.editor.set_grid(grid));
        const Tick step = rig.editor.grid_step();
        REQUIRE(step == NoteEditorModel::step_of(grid));
        // The pointer goes a little more than a step; the note goes one.
        const Tick start = moved_start(rig, step + step / 5);
        CHECK(start == loose_note().start + step);
        CHECK(rig.clip().notes[0].length == loose_note().length);
        CHECK(valid_notes(rig.clip().notes));
    }
}

TEST_CASE("Snapping off, or a modifier held, moves by the pointer's own distance",
          "[app][MID-26]")
{
    constexpr Tick distance = 28'000; // 1.39 steps of 1/16 (20160)
    SECTION("on: whole steps")
    {
        Rig rig;
        REQUIRE(rig.editor.set_grid({.division = 16, .triplet = false}));
        CHECK(moved_start(rig, distance) == loose_note().start + 20160);
    }
    SECTION("the modifier ignores it, only while held")
    {
        Rig rig;
        REQUIRE(rig.editor.set_grid({.division = 16, .triplet = false}));
        const Tick start = moved_start(rig, distance, true);
        // Within a pixel of the pointer's distance, and not on a step.
        CHECK(std::abs(start - (loose_note().start + distance)) <= 1100);
        CHECK(start != loose_note().start + 20160);
        CHECK(rig.editor.snap());
    }
    SECTION("off: single ticks")
    {
        Rig rig;
        REQUIRE(rig.editor.set_grid({.division = 16, .triplet = false}));
        rig.editor.set_snap(false);
        CHECK_FALSE(rig.editor.snap());
        const Tick start = moved_start(rig, distance);
        CHECK(std::abs(start - (loose_note().start + distance)) <= 1100);
        CHECK(start != loose_note().start + 20160);
        CHECK(valid_notes(rig.clip().notes));
    }
}

TEST_CASE("Snapping off, or a modifier held, resizes by single ticks", "[app][MID-26][MID-24]")
{
    for (const bool free : {false, true}) {
        CAPTURE(free);
        Rig rig;
        rig.put(note(60, 4 * step_ticks, 4 * step_ticks));
        const int right = rig.x_at(8 * step_ticks) - 1;
        const int y = rig.y_at(60);
        (void)rig.editor.press(rig.target(), right, y, false);
        (void)rig.editor.drag(right + 7, y, false, free);
        (void)rig.editor.release(right + 7, y, false, free);
        REQUIRE(rig.clip().notes.size() == 1);
        // Seven pixels is under a tenth of a step: on the grid the end stays; free it moves.
        CHECK((rig.clip().notes[0].length == 4 * step_ticks) == !free);
        if (free) {
            CHECK(rig.clip().notes[0].length > 4 * step_ticks);
            CHECK(rig.clip().notes[0].length < 5 * step_ticks);
        }
    }
}

TEST_CASE("A double-click adds on the chosen grid, or where it was made with snapping off",
          "[app][MID-21][MID-26]")
{
    SECTION("the chosen step is the note's length and the grid it starts on")
    {
        Rig rig;
        REQUIRE(rig.editor.set_grid({.division = 8, .triplet = true}));
        const Tick step = bar / 12;
        REQUIRE(rig.click(2 * step + step / 3, 60).message.empty());
        CHECK(rig.clip().notes == std::vector{note(60, 2 * step, step)});
    }
    SECTION("off: it starts where the click was, one step long")
    {
        Rig rig;
        rig.editor.set_snap(false);
        const int x = rig.x_at(2 * step_ticks + 4000);
        REQUIRE(rig.editor.double_click(rig.target(), x, rig.y_at(60)).message.empty());
        REQUIRE(rig.clip().notes.size() == 1);
        CHECK(rig.clip().notes[0].start == rig.editor.tick_at(x));
        CHECK(rig.clip().notes[0].length == step_ticks);
    }
    SECTION("the modifier does the same for one click")
    {
        Rig rig;
        const int x = rig.x_at(2 * step_ticks + 4000);
        REQUIRE(rig.editor.double_click(rig.target(), x, rig.y_at(60), true).message.empty());
        CHECK(rig.clip().notes[0].start == rig.editor.tick_at(x));
        REQUIRE(rig.click(6 * step_ticks + 4000, 60).message.empty());
        CHECK(rig.clip().notes[1].start == 6 * step_ticks);
    }
}

TEST_CASE("The arrow keys move by the chosen step, snapping on or off", "[app][MID-23][MID-26]")
{
    Rig rig;
    rig.put(loose_note());
    rig.editor.select_all(rig.target());
    REQUIRE(rig.editor.set_grid({.division = 4, .triplet = true}));
    rig.editor.set_snap(false);
    (void)rig.editor.nudge(rig.target(), 1, 0);
    CHECK(rig.clip().notes[0].start == loose_note().start + bar / 6);
}

TEST_CASE("The grid lines follow the chosen step and keep the beats and bars",
          "[app][MID-20][MID-26]")
{
    Rig rig;
    const auto xs_of = [&](Kind kind) {
        std::vector<int> xs;
        for (const auto& line : rig.editor.grid_lines()) {
            if (line.kind == kind) {
                xs.push_back(line.x);
            }
        }
        return xs;
    };
    REQUIRE(rig.editor.set_grid({.division = 8, .triplet = true}));
    const auto steps = xs_of(Kind::step);
    // 12 steps in the bar; those that are not on a beat are step lines (8 of 12).
    CHECK(steps.size() == 8);
    CHECK(std::ranges::count(steps, rig.x_at(bar / 12)) == 1);
    CHECK(std::ranges::count(steps, rig.x_at(bar / 6)) == 1);
    CHECK(xs_of(Kind::beat) == std::vector{rig.x_at(quarter), rig.x_at(2 * quarter),
                                           rig.x_at(3 * quarter)});
    CHECK(xs_of(Kind::bar) == std::vector{0});
    const auto lines = rig.editor.grid_lines();
    CHECK(std::ranges::is_sorted(lines, {}, &NoteEditorModel::GridLine::x));

    // A step too fine for the zoom is not drawn: only beats and bar remain.
    rig.editor.set_size(300, area_height);
    CHECK(xs_of(Kind::step).size() > 0);
    REQUIRE(rig.editor.set_grid({.division = 64, .triplet = true}));
    CHECK(xs_of(Kind::step).empty());
    CHECK(xs_of(Kind::beat).size() == 3);
}

// ---- Velocity (MID-27) --------------------------------------------------------------

namespace {

constexpr int lane = 44; // the lane's height, as the view draws it

// Where, in the note area's pixels, the handle of a bar of `velocity` is.
int handle_y(int velocity)
{
    return area_height + lane - NoteEditorModel::velocity_bar_height(velocity, lane - 2);
}

NoteEditorModel::Result press_handle(Rig& rig, Tick start, int velocity)
{
    return rig.editor.press_lane(rig.target(), rig.x_at(start, 1), handle_y(velocity), lane);
}

int velocity_at(Rig& rig, std::size_t index) { return rig.clip().notes.at(index).velocity; }

} // namespace

TEST_CASE("Dragging a handle in the lane changes the velocity, one edit on release",
          "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 4 * step_ticks, 2 * step_ticks, 100));
    rig.session.save();
    REQUIRE_FALSE(rig.session.has_unsaved_changes());

    const auto pressed = press_handle(rig, 4 * step_ticks, 100);
    CHECK(pressed.message.empty());
    CHECK(rig.editor.selected_count() == 1);
    // Five pixels up is 127 / 42 a pixel: about 15.
    const int y = handle_y(100) - 5;
    CHECK(rig.editor.drag(rig.x_at(4 * step_ticks, 1), y, false).dirty.has_value());
    CHECK(rig.editor.dragging());
    // Shown while it goes on, not yet in the Project.
    REQUIRE(rig.editor.visible_notes().size() == 1);
    CHECK(rig.editor.visible_notes()[0].velocity == 115);
    CHECK(velocity_at(rig, 0) == 100);
    CHECK_FALSE(rig.session.has_unsaved_changes());
    CHECK(rig.editor.landing_notes().empty());

    const auto released = rig.editor.release(rig.x_at(4 * step_ticks, 1), y, false);
    CHECK(released.message.empty());
    CHECK(released.dirty.has_value());
    CHECK(rig.clip().notes == std::vector{note(60, 4 * step_ticks, 2 * step_ticks, 115)});
    CHECK(rig.session.has_unsaved_changes());
    CHECK_FALSE(rig.editor.dragging());
    CHECK(rig.editor.visible_notes()[0].velocity == 115);
}

TEST_CASE("A handle drag that goes nowhere changes nothing", "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks, 100));
    rig.session.save();
    (void)press_handle(rig, 0, 100);
    (void)rig.editor.drag(rig.x_at(0, 1), handle_y(100), false);
    (void)rig.editor.release(rig.x_at(0, 1), handle_y(100), false);
    CHECK(velocity_at(rig, 0) == 100);
    CHECK_FALSE(rig.session.has_unsaved_changes());
    // Up and back down to where it began is the same.
    (void)press_handle(rig, 0, 100);
    (void)rig.editor.drag(rig.x_at(0, 1), handle_y(100) - 9, false);
    (void)rig.editor.release(rig.x_at(0, 1), handle_y(100), false);
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("Selected notes change velocity together by the same amount, each kept in 1..127",
          "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks, 50));
    rig.put(note(62, 4 * step_ticks, step_ticks, 120));
    rig.put(note(64, 8 * step_ticks, step_ticks, 100));
    rig.put(note(65, 12 * step_ticks, step_ticks, 70)); // not selected
    (void)rig.press(0, 60);
    (void)rig.press(4 * step_ticks, 62, true);
    (void)rig.press(8 * step_ticks, 64, true);
    REQUIRE(rig.editor.selected_count() == 3);
    REQUIRE_FALSE(rig.editor.selected_velocity().has_value()); // they differ

    SECTION("up: the top clamps at 127")
    {
        (void)press_handle(rig, 0, 50);
        (void)rig.editor.drag(rig.x_at(0, 1), handle_y(50) - 10, false); // +30
        (void)rig.editor.release(rig.x_at(0, 1), handle_y(50) - 10, false);
        CHECK(velocity_at(rig, 0) == 80);
        CHECK(velocity_at(rig, 1) == 127);
        CHECK(velocity_at(rig, 2) == 127);
        CHECK(velocity_at(rig, 3) == 70);
        CHECK(rig.editor.selected_count() == 3);
    }
    SECTION("down: the bottom clamps at 1, and the others still move by the same amount")
    {
        (void)press_handle(rig, 0, 50);
        (void)rig.editor.drag(rig.x_at(0, 1), handle_y(50) + 20, false); // -60
        (void)rig.editor.release(rig.x_at(0, 1), handle_y(50) + 20, false);
        CHECK(velocity_at(rig, 0) == 1);
        CHECK(velocity_at(rig, 1) == 60);
        CHECK(velocity_at(rig, 2) == 40);
        CHECK(velocity_at(rig, 3) == 70);
        CHECK(valid_notes(rig.clip().notes));
    }
}

TEST_CASE("Pressing the handle of a note that is not selected selects only it; empty lane does "
          "nothing",
          "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks, 50));
    rig.put(note(62, 8 * step_ticks, step_ticks, 100));
    (void)rig.press(0, 60);
    REQUIRE(rig.editor.selected_count() == 1);

    // Nothing under the pointer: no gesture, the selection stays.
    CHECK_FALSE(rig.editor.press_lane(rig.target(), rig.x_at(4 * step_ticks), handle_y(100), lane)
                    .dirty.has_value());
    CHECK_FALSE(rig.editor.drag(rig.x_at(4 * step_ticks), 0, false).dirty.has_value());
    CHECK_FALSE(rig.editor.dragging());
    CHECK(rig.selected_notes() == std::vector{note(60, 0, step_ticks, 50)});
    // Above the bar, out of reach of its handle: nothing either.
    CHECK_FALSE(rig.editor.press_lane(rig.target(), rig.x_at(8 * step_ticks, 1), handle_y(100) - 20,
                                       lane)
                    .dirty.has_value());

    CHECK(press_handle(rig, 8 * step_ticks, 100).dirty.has_value());
    CHECK(rig.selected_notes() == std::vector{note(62, 8 * step_ticks, step_ticks, 100)});
}

TEST_CASE("Of notes that start together, the handle nearest the pointer is the one grabbed",
          "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks, 40));
    rig.put(note(64, 0, step_ticks, 110));
    (void)press_handle(rig, 0, 40);
    CHECK(rig.selected_notes() == std::vector{note(60, 0, step_ticks, 40)});
    (void)rig.editor.cancel();
    (void)press_handle(rig, 0, 110);
    CHECK(rig.selected_notes() == std::vector{note(64, 0, step_ticks, 110)});
}

TEST_CASE("A modifier-drag on the note itself changes its velocity and does not move it",
          "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 4 * step_ticks, 2 * step_ticks, 64));
    rig.put(note(67, 4 * step_ticks, 2 * step_ticks, 64));
    const int x = rig.x_at(5 * step_ticks);
    const int y = rig.y_at(60);
    CHECK(rig.editor.press_note_velocity(rig.target(), x, y).dirty.has_value());
    CHECK(rig.editor.selected_count() == 1);
    // A pixel is a velocity step here; also sideways and across pitches changes nothing else.
    (void)rig.editor.drag(x + 30, y - 12, false);
    CHECK(rig.editor.visible_notes()[0].velocity == 76);
    CHECK(velocity_at(rig, 0) == 64);
    CHECK(rig.editor.landing_notes().empty());
    (void)rig.editor.release(x + 30, y - 12, false);
    CHECK(rig.clip().notes == std::vector{note(60, 4 * step_ticks, 2 * step_ticks, 76),
                                          note(67, 4 * step_ticks, 2 * step_ticks, 64)});

    // On empty space there is no note to change.
    CHECK_FALSE(rig.editor.press_note_velocity(rig.target(), x, rig.y_at(80)).dirty.has_value());
    CHECK_FALSE(rig.editor.dragging());
}

TEST_CASE("A value typed sets the selected notes' velocity, clamped to 1..127", "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks, 50));
    rig.put(note(62, 4 * step_ticks, step_ticks, 90));
    rig.put(note(64, 8 * step_ticks, step_ticks, 90));
    rig.session.save();
    CHECK_FALSE(rig.editor.selected_velocity().has_value()); // none selected
    CHECK(rig.editor.selection_text().empty());

    // With nothing selected, nothing changes.
    CHECK_FALSE(rig.editor.set_velocity(rig.target(), 30).dirty.has_value());
    CHECK_FALSE(rig.session.has_unsaved_changes());

    (void)rig.press(4 * step_ticks, 62);
    (void)rig.press(8 * step_ticks, 64, true);
    CHECK(rig.editor.selected_velocity() == 90);
    CHECK(rig.editor.selection_text() == "2 notes chosen: D4 and E4");
    CHECK(rig.editor.set_velocity(rig.target(), 33).message.empty());
    CHECK(velocity_at(rig, 0) == 50);
    CHECK(velocity_at(rig, 1) == 33);
    CHECK(velocity_at(rig, 2) == 33);
    CHECK(rig.session.has_unsaved_changes());
    CHECK(rig.editor.selected_velocity() == 33);
    (void)rig.editor.set_velocity(rig.target(), 0);
    CHECK(velocity_at(rig, 1) == 1);
    (void)rig.editor.set_velocity(rig.target(), 500);
    CHECK(velocity_at(rig, 2) == 127);
    CHECK(velocity_at(rig, 0) == 50);
    // The same value again is not an edit.
    rig.session.save();
    CHECK_FALSE(rig.editor.set_velocity(rig.target(), 127).dirty.has_value());
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("Velocity edits to a clip that has gone do nothing and say so", "[app][MID-27]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks, 50));
    (void)rig.press(0, 60);
    const auto target = rig.target();
    rig.session.grid().select_track(rig.track_index);
    rig.editor.refresh();
    CHECK_FALSE(rig.editor.press_lane(target, 1, handle_y(50), lane).message.empty());
    CHECK_FALSE(rig.editor.press_note_velocity(target, 1, 1).message.empty());
    CHECK_FALSE(rig.editor.set_velocity(target, 20).message.empty());
    CHECK(velocity_at(rig, 0) == 50);
}

TEST_CASE("A velocity change is heard on the clip's next pass", "[app][MID-27][RT-2]")
{
    Rig rig;
    rig.put(note(60, 0, quarter, 100));
    REQUIRE(rig.engine.launch_clip(rig.track, rig.target().clip));
    constexpr std::size_t bar_frames = 2 * sample_rate;
    rig.device.step(bar_frames / 2);
    const auto on_velocity = [&] {
        for (const auto& record : rig.device.midi_events(0)) {
            if (record.message.is_note_on()) {
                return static_cast<int>(record.message.data2);
            }
        }
        return -1;
    };
    CHECK(on_velocity() == 100);

    (void)rig.press(quarter / 2, 60);
    REQUIRE(rig.editor.set_velocity(rig.target(), 40).message.empty());
    rig.device.clear_midi_events();
    rig.device.step(bar_frames);
    CHECK(on_velocity() == 40);
}

// ---- Preview (MID-28) ----------------------------------------------------------------

namespace {

constexpr std::size_t preview_frames = 12'000; // Engine::preview_seconds at 48 kHz

// The note-on velocities the port has received.
std::vector<int> note_on_velocities(Rig& rig)
{
    std::vector<int> found;
    for (const auto& record : rig.device.midi_events(0)) {
        if (record.message.is_note_on()) {
            found.push_back(record.message.data2);
        }
    }
    return found;
}

} // namespace

TEST_CASE("Preview is off until it is turned on, and then a double-click's note sounds",
          "[app][MID-28]")
{
    Rig rig;
    CHECK_FALSE(rig.editor.preview());
    REQUIRE(rig.click(0, 60).message.empty());
    rig.device.step(64);
    CHECK(rig.heard().empty());

    rig.editor.set_preview(true);
    CHECK(rig.editor.preview());
    REQUIRE(rig.click(4 * step_ticks, 64).message.empty());
    rig.device.step(64);
    CHECK(rig.heard() == std::vector<std::string>{"on 64 @ 64"});
    // It ends by itself, with no clip playing and the transport stopped.
    rig.device.step(2 * preview_frames);
    CHECK(rig.heard() == std::vector<std::string>{"on 64 @ 64", "off 64 @ " + std::to_string(64 + preview_frames)});
    // Previewing changed nothing in the Project but the note itself.
    CHECK(rig.clip().notes.size() == 2);
}

TEST_CASE("Pressing a note sounds it; taking it out of the selection does not",
          "[app][MID-28]")
{
    Rig rig;
    rig.put(note(60, 0, 2 * step_ticks));
    rig.put(note(67, 4 * step_ticks, 2 * step_ticks, 50));
    rig.editor.set_preview(true);
    rig.session.save();

    (void)rig.press(step_ticks, 60);
    (void)rig.editor.release(rig.x_at(step_ticks), rig.y_at(60), false);
    rig.device.step(64);
    CHECK(rig.heard() == std::vector<std::string>{"on 60 @ 0"});
    CHECK_FALSE(rig.session.has_unsaved_changes());

    // Adding to the selection sounds the added note; taking it out is silent.
    (void)rig.press(5 * step_ticks, 67, true);
    (void)rig.editor.release(rig.x_at(5 * step_ticks), rig.y_at(67), false);
    rig.device.step(64);
    CHECK(note_on_velocities(rig) == std::vector{100, 50});
    (void)rig.press(5 * step_ticks, 67, true);
    rig.device.step(64);
    CHECK(note_on_velocities(rig) == std::vector{100, 50});
}

TEST_CASE("A move sounds the moved notes as it is made, not while it is dragged", "[app][MID-28]")
{
    Rig rig;
    rig.put(note(60, 2 * step_ticks, 2 * step_ticks));
    rig.editor.set_preview(true);
    (void)rig.press(3 * step_ticks, 60);
    rig.device.step(64);
    rig.device.clear_midi_events(); // the press sounded it
    (void)rig.drag_to(5 * step_ticks, 64);
    rig.device.step(64);
    CHECK(rig.heard().empty());
    (void)rig.release_at(5 * step_ticks, 64);
    rig.device.step(64);
    REQUIRE(rig.clip().notes.size() == 1);
    REQUIRE(rig.heard().size() == 1);
    CHECK(rig.heard()[0].starts_with("on 64"));

    // The arrow keys too.
    rig.device.clear_midi_events();
    (void)rig.editor.nudge(rig.target(), 0, 1);
    rig.device.step(64);
    REQUIRE(rig.heard().size() == 1);
    CHECK(rig.heard()[0].starts_with("on 65"));
}

TEST_CASE("A velocity change sounds the note at its new velocity", "[app][MID-28][MID-27]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks, 100));
    (void)rig.press(0, 60);
    rig.editor.set_preview(true);
    REQUIRE(rig.editor.set_velocity(rig.target(), 35).message.empty());
    rig.device.step(64);
    CHECK(note_on_velocities(rig) == std::vector{35});
}

TEST_CASE("Only a few notes of a large group sound at once", "[app][MID-28]")
{
    Rig rig;
    for (int n = 0; n < 20; ++n) {
        rig.put(note(static_cast<std::uint8_t>(40 + n), 0, step_ticks));
    }
    rig.editor.select_all(rig.target());
    rig.editor.set_preview(true);
    (void)rig.editor.nudge(rig.target(), 1, 0);
    rig.device.step(64);
    CHECK(note_on_velocities(rig).size() == NoteEditorModel::max_previewed);
}

TEST_CASE("An edit that is refused makes no sound", "[app][MID-28]")
{
    Rig rig;
    rig.editor.set_preview(true);
    const auto stale = rig.target();
    rig.session.grid().select_track(rig.track_index);
    rig.editor.refresh();
    CHECK_FALSE(rig.editor.double_click(stale, 10, 10).message.empty());
    rig.device.step(64);
    CHECK(rig.heard().empty());
    // Nor does a click past the clip's end.
    rig.session.grid().select_slot(rig.track_index, 0);
    rig.editor.refresh();
    CHECK_FALSE(rig.editor.double_click(rig.target(), area_width + 50, 60).message.empty());
    rig.device.step(64);
    CHECK(rig.heard().empty());
}

TEST_CASE("Notes are chosen, added and made longer without the mouse", "[app][UI-64][MID-22]")
{
    Rig rig;
    const auto chosen = [&rig] {
        const auto notes = rig.selected_notes();
        REQUIRE(notes.size() == 1);
        return notes.front();
    };
    // The first of a clip, and one after it.
    REQUIRE(rig.editor.add_next(rig.target()).message.empty());
    const MidiNote first = chosen();
    CHECK(first.start == 0);
    CHECK(first.length == rig.editor.grid_step());
    REQUIRE(rig.editor.add_next(rig.target()).message.empty());
    CHECK(chosen().start == first.length);
    CHECK(chosen().pitch == first.pitch);

    // To the one before it and back, and no further than the ends.
    (void)rig.editor.select_next(rig.target(), true);
    CHECK(chosen() == first);
    (void)rig.editor.select_next(rig.target(), true);
    CHECK(chosen() == first);
    (void)rig.editor.select_next(rig.target(), false);
    CHECK(chosen().start == first.length);
    (void)rig.editor.select_next(rig.target(), false);
    CHECK(chosen().start == first.length);

    REQUIRE(rig.editor.lengthen(rig.target(), 1).message.empty());
    CHECK(chosen().length == 2 * first.length);
    REQUIRE(rig.editor.lengthen(rig.target(), -1).message.empty());
    CHECK(chosen().length == first.length);

    // One out of sight comes into view.
    rig.put(note(5, bar - quarter, quarter));
    (void)rig.editor.select_next(rig.target(), false);
    CHECK(chosen().pitch == 5);
    // At the end there is no room for another.
    CHECK_FALSE(rig.editor.add_next(rig.target()).message.empty());
}

TEST_CASE("A clip is cropped around the selected notes, to lines of the grid", "[app][TED-8]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    rig.put(note(62, 2 * step_ticks + 10, step_ticks / 2));
    rig.put(note(64, 4 * step_ticks, step_ticks));
    rig.editor.refresh();
    CHECK(rig.editor.crop(rig.target()).message == "Select the notes to crop to first.");
    (void)rig.editor.select_all(rig.target());
    CHECK(rig.editor.crop(rig.target()).message.empty());
    CHECK(rig.clip().start == 0);
    CHECK(rig.clip().end == 5 * step_ticks);
    CHECK(rig.clip().notes.size() == 3);
}

TEST_CASE("The tools work on the selected notes, or on all, each as one step",
          "[app][NOTE-1][NOTE-2][NOTE-4]")
{
    Rig rig;
    rig.put_as_step({note(60, 500, step_ticks), note(62, 2 * step_ticks - 400, step_ticks)});
    rig.session.save_as(rig.elsewhere.path() / "Before");
    const std::vector<MidiNote> before = rig.clip().notes;

    CHECK(rig.editor.quantize(rig.target()).message.empty());
    CHECK(rig.clip().notes
          == std::vector<MidiNote>{note(60, 0, step_ticks), note(62, 2 * step_ticks, step_ticks)});
    CHECK(rig.editor.selected_count() == 0);
    REQUIRE(rig.session.undo());
    rig.editor.refresh();
    CHECK(rig.clip().notes == before);
    CHECK_FALSE(rig.session.has_unsaved_changes());

    // One alone, which stays selected where it goes.
    (void)rig.editor.select_next(rig.target(), false);
    CHECK(rig.editor.quantize(rig.target()).message.empty());
    CHECK(rig.selected_notes() == std::vector<MidiNote>{note(60, 0, step_ticks)});
    CHECK(rig.clip().notes[1] == before[1]);
    CHECK_FALSE(rig.editor.quantize(rig.target()).dirty); // it is there

    CHECK(rig.editor.split_into(rig.target(), 3).message.empty());
    CHECK(rig.clip().notes.size() == 4);
    CHECK(rig.editor.selected_count() == 3);
    CHECK(rig.editor.join(rig.target()).message.empty());
    CHECK(rig.clip().notes.size() == 2);
    CHECK(rig.editor.split_at(rig.target(), rig.x_at(step_ticks / 2), true).message.empty());
    CHECK(rig.clip().notes.size() == 3);

    // At random, and otherwise when it is done again.
    (void)rig.editor.clear_selection(rig.target());
    rig.editor.set_humanizing({.milliseconds = 30, .velocities = 30});
    const std::vector<MidiNote> plain = rig.clip().notes;
    (void)rig.editor.humanize(rig.target());
    const std::vector<MidiNote> once = rig.clip().notes;
    CHECK_FALSE(once == plain);
    REQUIRE(rig.session.undo());
    rig.editor.refresh();
    CHECK(rig.clip().notes == plain);
    (void)rig.editor.humanize(rig.target());
    CHECK_FALSE(rig.clip().notes == once);
}

TEST_CASE("How notes are quantized is held to what it can be", "[app][NOTE-1]")
{
    Rig rig;
    CHECK(NoteEditorModel::quantize_grids().size() == 10);
    rig.editor.set_quantizing({.to = {.division = 8, .triplet = true}, .strength = 130, .swing = 20,
                               .leave = 80});
    CHECK(rig.editor.quantizing()
          == NoteEditorModel::Quantize{.to = {.division = 8, .triplet = true},
                                       .strength = 100, .swing = 50, .leave = 50});
    rig.editor.set_quantizing({.to = {.division = 0, .triplet = false}});
    CHECK(rig.editor.quantizing().to == NoteEditorModel::Grid{.division = 8, .triplet = true});
    rig.editor.set_humanizing({.milliseconds = 90, .velocities = -3});
    CHECK(rig.editor.humanizing() == NoteEditorModel::Humanize{.milliseconds = 30, .velocities = 0});
}

TEST_CASE("A note that is switched off is silent, looks so, and is saved", "[app][NOTE-3][PRJ-1]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    rig.put(note(62, step_ticks, step_ticks));
    (void)rig.editor.select_next(rig.target(), false);
    CHECK_FALSE(rig.editor.all_off());
    CHECK(rig.editor.switch_off(rig.target(), true).message.empty());
    CHECK(rig.editor.all_off());
    CHECK(rig.editor.visible_notes().at(0).off);
    CHECK_FALSE(rig.editor.visible_notes().at(1).off);

    rig.session.save();
    const Project saved = open_project(rig.session.project().folder());
    CHECK(saved.tracks().at(rig.track_index).slots.at(0).clip.midi()->notes == rig.clip().notes);

    REQUIRE(rig.engine.launch_clip(rig.track, rig.target().clip));
    rig.device.step(2 * sample_rate);
    const auto heard = rig.heard();
    CHECK(std::ranges::none_of(heard, [](const std::string& each) {
        return each.starts_with("on 60");
    }));
    CHECK(std::ranges::any_of(heard, [](const std::string& each) {
        return each.starts_with("on 62");
    }));
}

TEST_CASE("Folded, only the pitches of the clip or of its scale have a row", "[app][NOTE-8]")
{
    using Fold = NoteEditorModel::Fold;
    Rig rig;
    rig.editor.set_size(area_width, 2000);
    const auto pitches = [&rig] {
        std::vector<int> all;
        for (const auto& row : rig.editor.key_rows()) {
            all.push_back(row.pitch);
        }
        return all;
    };
    CHECK(pitches().size() == 128);
    rig.editor.set_fold(Fold::used);
    CHECK(pitches().size() == 128); // there are no notes yet
    rig.put_as_step({note(60, 0, step_ticks), note(61, step_ticks, step_ticks),
                     note(72, 0, step_ticks)});
    CHECK(pitches() == std::vector{72, 61, 60});
    CHECK(rig.editor.key_rows().at(1).label == "C#4");
    CHECK(rig.editor.pitch_at(rig.editor.y_of(61) + 3) == 61);
    CHECK_FALSE(rig.editor.pitch_at(rig.editor.y_of(60) + NoteEditorModel::row_height));
    // A drag up a row takes the note to the next pitch that has one.
    (void)rig.move(step_ticks / 2, 60, step_ticks / 2, 61);
    CHECK(rig.clip().notes.front().pitch == 61);
    REQUIRE(rig.session.undo());
    rig.editor.refresh();

    rig.editor.set_fold(Fold::scale);
    CHECK(pitches().size() == 128); // it has no scale
    REQUIRE(rig.editor.set_scale(rig.target(), Scale{.root = 0, .steps = 1}).message.empty());
    rig.editor.refresh();
    // All Cs, and the note beside them.
    CHECK(pitches() == std::vector{120, 108, 96, 84, 72, 61, 60, 48, 36, 24, 12, 0});
    CHECK(rig.editor.key_rows().front().root);
    CHECK_FALSE(rig.editor.key_rows().at(5).in_scale);
    REQUIRE(rig.editor.fit_to_scale(rig.target()).message.empty());
    rig.editor.refresh();
    CHECK(pitches().size() == 11);
    rig.editor.set_fold(Fold::none);
    CHECK(pitches().size() == 128);
    // Those few that were there are still in sight.
    rig.editor.set_size(area_width, area_height);
    rig.editor.set_fold(Fold::used);
    rig.editor.set_fold(Fold::none);
    CHECK(rig.editor.pitch_at(rig.editor.y_of(60) + 3) == 60);
    CHECK(rig.editor.y_of(60) < area_height);
    CHECK(rig.editor.y_of(60) >= 0);
}

TEST_CASE("Transforms work on the selected notes, or on the whole clip with its length",
          "[app][NOTE-5][NOTE-9]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    rig.put(note(64, 4 * step_ticks, step_ticks, 50));
    const std::vector<MidiNote> before = rig.clip().notes;
    auto& editor = rig.editor;

    CHECK(editor.reverse(rig.target()).message.empty());
    CHECK(rig.clip().notes == std::vector<MidiNote>{note(64, 11 * step_ticks, step_ticks, 50),
                                                    note(60, 15 * step_ticks, step_ticks)});
    CHECK(editor.reverse(rig.target()).message.empty());
    CHECK(rig.clip().notes == before);
    CHECK(editor.stretch(rig.target(), 2, 1).message.empty());
    CHECK(rig.clip().length == 2 * bar);
    CHECK(editor.stretch(rig.target(), 1, 2).message.empty());
    CHECK(rig.clip().length == bar);
    CHECK(rig.clip().notes == before);

    editor.refresh();
    (void)editor.select_all(rig.target());
    CHECK(editor.reverse(rig.target()).message.empty());
    CHECK(rig.clip().notes == std::vector<MidiNote>{note(64, 0, step_ticks, 50),
                                                    note(60, 4 * step_ticks, step_ticks)});
    CHECK(editor.stretch(rig.target(), 4, 1).message == "The clip is too short for that.");
    CHECK(editor.turn_over(rig.target()).message.empty());
    CHECK(rig.clip().notes.front().pitch == 60);
    CHECK(editor.transpose(rig.target(), 70).message == "A note would leave the pitches there are.");
    CHECK(editor.make_legato(rig.target()).message.empty());
    CHECK(rig.clip().notes.front().length == 4 * step_ticks);
    CHECK(editor.draw_velocities(rig.target(), NoteEditorModel::Line{.first = 20, .last = 90})
              .message.empty());
    CHECK(rig.clip().notes.front().velocity == 20);
    CHECK(rig.clip().notes.back().velocity == 90);

    // By the scale of the clip, which new ones may take over.
    REQUIRE(editor.set_scale(rig.target(), Scale{.root = 0, .steps = named_scales()[0].steps})
                .message.empty());
    editor.refresh();
    CHECK(editor.transpose_in_scale(rig.target(), 1).message.empty());
    CHECK(rig.clip().notes.front().pitch == 62);
    CHECK(rig.clip().notes.back().pitch == 65);
    CHECK_FALSE(editor.project_scale());
    (void)editor.set_project_scale(rig.clip().scale);
    CHECK(editor.project_scale() == rig.clip().scale);
}

TEST_CASE("The selected notes get a chance, a spread, repeats and a group", "[app][NOTE-6][NOTE-7]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    rig.put(note(64, 4 * step_ticks, step_ticks));
    auto& editor = rig.editor;
    REQUIRE(editor.set_chance(rig.target(), 50).message.empty());
    editor.refresh();
    CHECK(editor.odds().chance == 50);
    CHECK(editor.odds().repeats == 1);
    CHECK_FALSE(editor.odds().grouped);
    REQUIRE(editor.clear_selection(rig.target()).message.empty());
    (void)editor.select_next(rig.target(), false);
    REQUIRE(editor.selected_count() == 1);
    REQUIRE(editor.set_repeats(rig.target(), 3).message.empty());
    REQUIRE(editor.set_velocity_spread(rig.target(), 20).message.empty());
    REQUIRE(editor.group(rig.target(), true).message.empty());
    editor.refresh();
    CHECK(rig.clip().notes[0].repeats == 3);
    CHECK(rig.clip().notes[1].repeats == 1);
    CHECK(editor.visible_notes().front().velocity_spread == 20);
    CHECK(editor.odds().grouped);
    (void)editor.clear_selection(rig.target());
    CHECK_FALSE(editor.odds().repeats);
    CHECK(rig.session.undo());
    CHECK(editor.refresh()); // it sees that the group is gone
    CHECK_FALSE(editor.odds().grouped);
}

TEST_CASE("Notes are made in the time of the selected ones, and tried again as one undo step",
          "[app][NOTE-10]")
{
    Rig rig;
    rig.put_as_step({note(40, 4 * step_ticks + 10, step_ticks), note(41, 6 * step_ticks, step_ticks)});
    const std::vector<MidiNote> before = rig.clip().notes;
    auto& editor = rig.editor;
    editor.refresh();
    (void)editor.select_all(rig.target());

    editor.line_settings.rests = 0;
    REQUIRE(editor.make_line(rig.target()).message.empty());
    CHECK(rig.clip().notes.size() == before.size() + 3);
    CHECK(editor.selected_count() == 3);
    const std::vector<MidiNote> first = rig.clip().notes;
    bool others = false;
    for (int n = 0; n < 5; ++n) {
        REQUIRE(editor.make_line(rig.target()).message.empty());
        CHECK(rig.clip().notes.size() == before.size() + 3);
        others = others || rig.clip().notes != first;
    }
    CHECK(others);
    editor.rhythm_settings = {.hits = 1, .steps = 1};
    REQUIRE(editor.make_rhythm(rig.target()).message.empty());
    CHECK(rig.clip().notes.size() == before.size() + 3);
    REQUIRE(rig.session.undo());
    editor.refresh();
    CHECK(rig.clip().notes == before);

    // Once the user has gone on, what was made stays.
    REQUIRE(editor.make_rhythm(rig.target()).message.empty());
    editor.refresh();
    (void)editor.clear_selection(rig.target());
    CHECK(editor.make_chords(rig.target()).message == "Choose a scale for the clip first.");
    (void)editor.set_project_scale(Scale{.root = 0, .steps = named_scales()[0].steps});
    REQUIRE(editor.make_chords(rig.target()).message.empty());
    CHECK(rig.clip().notes.size() > 3 + before.size());
    CHECK(rig.clip().notes.front().start == 0);
    editor.chord_settings.low = 125;
    CHECK(editor.make_chords(rig.target()).message == "A note would leave the pitches there are.");
}

TEST_CASE("The notes of the clips that play with one lie behind it, round after round",
          "[app][NOTE-11]")
{
    Rig rig;
    const TrackId other = rig.session.project().add_midi_track("Other");
    const ClipId clip = rig.session.project().create_midi_clip(other, 0).id;
    rig.session.project().set_midi_clip_length(clip, bar / 2);
    rig.session.project().add_midi_note(clip, note(60, step_ticks, step_ticks));
    CHECK(rig.editor.notes_behind().empty());
    rig.editor.show_behind(true);
    const auto behind = rig.editor.notes_behind();
    REQUIRE(behind.size() == 2);
    CHECK(behind[0].x == rig.editor.x_of(step_ticks));
    CHECK(behind[1].x == rig.editor.x_of(step_ticks + bar / 2));
    CHECK(behind[0].y == rig.editor.y_of(60));
}

TEST_CASE("A groove is taken from one clip and put on another, whose notes stay",
          "[app][GRV-2][GRV-3][GRV-4][GRV-5]")
{
    Rig rig;
    const TempFolder own;
    auto& editor = rig.editor;
    rig.grooves.set_folder(own.path() / "Grooves");
    for (const Tick start : {Tick{0}, step_ticks + 3000, 2 * step_ticks, 3 * step_ticks + 3000}) {
        rig.put(note(60, start, 100));
    }
    const std::size_t came_with = rig.grooves.choices().size();
    CHECK(came_with == factory_grooves().size());
    const auto sixteenths = NoteEditorModel::Grid{.division = 16, .triplet = false};
    REQUIRE(NoteEditorModel::step_of(sixteenths) == step_ticks);
    CHECK(editor.take_groove(rig.target(), sixteenths).message.starts_with("Saved as the groove"));
    CHECK(editor.take_groove(rig.target(), sixteenths).message.find("(2)") != std::string::npos);
    const auto choices = rig.grooves.choices();
    REQUIRE(choices.size() == came_with + 2);
    const Groove& taken = choices[came_with].groove;
    CHECK(taken.steps.at(1).move == 3000);

    // On another clip, with straight notes.
    REQUIRE(rig.session.grid().create_midi_clip(rig.track_index, 1).empty());
    rig.session.grid().select_slot(rig.track_index, 1);
    editor.refresh();
    REQUIRE(editor.double_click(rig.target(), rig.x_at(step_ticks) + 2, rig.y_at(60)).message.empty());
    editor.refresh();
    CHECK(editor.heard_outlines().empty());
    REQUIRE(editor.set_groove(rig.target(), taken).message.empty());
    editor.refresh();
    CHECK(editor.groove_name() == taken.name);
    REQUIRE(editor.heard_outlines().size() == 1);
    CHECK(editor.heard_outlines()[0].x == editor.x_of(step_ticks + 3000));

    const Gesture drag = Gesture::start();
    for (const int timing : {150, 200}) {
        GrooveUse use = *editor.groove();
        use.timing = timing;
        REQUIRE(editor.change_groove(rig.target(), use, drag).message.empty());
        editor.refresh();
    }
    CHECK(editor.heard_outlines()[0].x == editor.x_of(step_ticks + 6000));
    rig.grooves.set_amount(0.5);
    CHECK(rig.grooves.amount() == 0.5);
    CHECK(editor.heard_outlines()[0].x == editor.x_of(step_ticks + 3000));
    REQUIRE(rig.session.undo()); // the amount
    REQUIRE(rig.session.undo()); // the whole drag
    editor.refresh();
    CHECK(editor.groove()->timing == 100);

    REQUIRE(editor.write_groove(rig.target()).message.empty());
    editor.refresh();
    CHECK_FALSE(editor.groove());
    const auto& written = *rig.session.project().tracks().at(rig.track_index).slots.at(1).clip.midi();
    CHECK(written.notes.at(0).start == step_ticks + 3000);
}

TEST_CASE("The outlines are where the notes are heard while something moves the amount",
          "[app][GRV-3][GRV-4][GRV-5]")
{
    Rig rig;
    auto& editor = rig.editor;
    rig.put(note(60, step_ticks, step_ticks / 2));
    const Groove late{.name = "Late", .step = step_ticks, .steps = {{}, {.move = 4000}, {}, {}}};
    REQUIRE(editor.set_groove(rig.target(), late).message.empty());
    editor.refresh();
    REQUIRE(editor.heard_outlines().size() == 1);
    CHECK(editor.heard_outlines()[0].x == editor.x_of(step_ticks + 4000));

    rig.session.project().set_automation(GrooveAmountDestination{}, {{.tick = 0, .value = 0.5}});
    rig.engine.update(rig.session.project());
    rig.engine.transport().play();
    rig.device.step(4'800);
    CHECK(editor.heard_outlines()[0].x == editor.x_of(step_ticks + 2000));
    // Taken over by hand, they follow that.
    rig.grooves.set_amount(1.0);
    rig.device.step(4'800);
    CHECK(editor.heard_outlines()[0].x == editor.x_of(step_ticks + 4000));
    rig.engine.controllers().release(GrooveAmountDestination{});
    rig.device.step(4'800);

    // And so they are written.
    REQUIRE(editor.write_groove(rig.target()).message.empty());
    CHECK(rig.clip().notes.at(0).start == step_ticks + 2000);
}

TEST_CASE("Notes to Clip puts what the MIDI effects make into the next Slot", "[app][MFX-4]")
{
    Rig rig;
    rig.put(note(60, 0, step_ticks));
    CHECK_FALSE(rig.editor.notes_to_clip(rig.target()).message.empty()); // it has none
    evenflow::engine::Project& project = rig.session.project();
    const auto on = std::ranges::find_if(project.tracks(), [&](const auto& track) {
        return std::ranges::any_of(track.slots, [&](const auto& slot) {
            return slot.clip.midi() != nullptr && slot.clip.midi()->id == rig.clip().id;
        });
    });
    REQUIRE(on != project.tracks().end());
    using evenflow::engine::NoteLengthSetting;
    auto device = evenflow::engine::EffectDevice::of(evenflow::engine::EffectKind::note_length);
    device.values[NoteLengthSetting::unit] = NoteLengthSetting::by_share;
    device.values[NoteLengthSetting::share] = 50.0;
    project.add_device(on->id, device);
    CHECK(rig.editor.notes_to_clip(rig.target()).message.empty());
    const auto* const made = project.track(on->id).slots[1].clip.midi();
    REQUIRE(made != nullptr);
    CHECK(made->notes == std::vector<MidiNote>{note(60, 0, step_ticks / 2)});
    CHECK(rig.session.history().undo_name() == "Notes to Clip");
}

TEST_CASE("Notes are duplicated behind themselves, on the beat, as one step", "[app][NOTE-12]")
{
    Rig rig;
    const auto starts = [&rig] {
        std::vector<Tick> all;
        for (const MidiNote& n : rig.clip().notes) {
            all.push_back(n.start);
        }
        return all;
    };
    constexpr Tick sixteenth = quarter / 4;

    SECTION("a short one by the steps it lasts")
    {
        rig.put_as_step({note(60, quarter, sixteenth - 10)});
        rig.editor.set_grid({.division = 16, .triplet = false});
        (void)rig.editor.select_all(rig.target());
        CHECK(rig.editor.duplicate_selected(rig.target()).message.empty());
        CHECK(rig.editor.duplicate_selected(rig.target()).message.empty());
        CHECK(starts() == std::vector<Tick>{quarter, quarter + sixteenth, quarter + 2 * sixteenth});
        CHECK(rig.editor.selected_notes().size() == 1);
        rig.session.editor().undo();
        rig.session.editor().undo();
        CHECK(starts() == std::vector<Tick>{quarter});
    }
    SECTION("several by whole beats, so that a pattern goes on as it was")
    {
        rig.put_as_step({note(60, 0, sixteenth), note(62, quarter, sixteenth)});
        (void)rig.editor.select_all(rig.target());
        CHECK(rig.editor.duplicate_selected(rig.target()).message.empty());
        CHECK(starts() == std::vector<Tick>{0, quarter, 2 * quarter, 3 * quarter});
        // No room is left.
        const auto full = rig.editor.duplicate_selected(rig.target());
        CHECK(full.message == "There is no room for them before the clip's end.");
        CHECK(rig.clip().notes.size() == 4);
    }
    SECTION("but for those that the clip has no room for")
    {
        rig.put_as_step({note(60, 0, quarter), note(62, quarter, quarter),
                         note(64, 2 * quarter, quarter)});
        (void)rig.editor.select_all(rig.target());
        const auto most = rig.editor.duplicate_selected(rig.target());
        CHECK(most.message == "2 notes did not fit before the clip's end.");
        CHECK(most.dirty.has_value());
        CHECK(starts() == std::vector<Tick>{0, quarter, 2 * quarter, 3 * quarter});
    }
}

TEST_CASE("Notes are pasted where they were, or behind the selected ones", "[app][NOTE-12]")
{
    Rig rig;
    rig.put_as_step({note(60, quarter, quarter), note(67, 2 * quarter, quarter, 30)});
    (void)rig.editor.select_all(rig.target());
    const std::vector<MidiNote> copied = rig.editor.selected_notes();
    REQUIRE(copied == rig.clip().notes);
    CHECK(rig.editor.delete_selected(rig.target(), "Cut Notes").message.empty());
    REQUIRE(rig.clip().notes.empty());

    CHECK(rig.editor.paste(rig.target(), copied).message.empty());
    CHECK(rig.clip().notes == copied);
    CHECK(rig.editor.selected_notes() == copied);

    (void)rig.editor.clear_selection(rig.target());
    (void)rig.editor.select_next(rig.target(), false);
    REQUIRE(rig.editor.selected_notes() == std::vector{copied.front()});
    CHECK(rig.editor.paste(rig.target(), copied).message.empty());
    CHECK(rig.clip().notes
          == std::vector{note(60, quarter, quarter), note(60, 2 * quarter, quarter),
                         note(67, 2 * quarter, quarter, 30), note(67, 3 * quarter, quarter, 30)});
}

// SPDX-License-Identifier: AGPL-3.0-or-later

// The note editor of the selected MIDI clip (UI-4, MID-20, MID-21): where
// time and pitch are on screen, what a double-click does, and that a note
// added while a clip plays is heard on its next pass.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/note_editor_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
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
    NoteEditorModel editor{session, engine};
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
        engine.set_midi_outputs({"Synth"});
        engine.update(session.project());
        session.save_as(elsewhere.path() / "Baseline");
        REQUIRE_FALSE(session.has_unsaved_changes());
        session.grid().select_slot(track_index, 0);
        editor.set_size(area_width, area_height);
        editor.refresh();
    }
    ~Rig() { device.stop(); }

    const MidiClip& clip() { return *session.project().tracks().at(track_index).slots.at(0).midi_clip; }
    [[nodiscard]] NoteEditorModel::Target target() const { return editor.view().target; }
    // A double-click on a pitch's row, at a tick.
    NoteEditorModel::Result click(Tick tick, int pitch, int dx = 0)
    {
        return editor.double_click(target(), editor.x_of(tick) + dx, editor.y_of(pitch) + 5);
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
    rig.session.project().add_midi_note(rig.track, 0, note(100, 0, quarter));
    rig.session.project().add_midi_note(rig.track, 0, note(96, quarter, quarter));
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
    rig.session.project().set_midi_clip_time_signature(rig.track, 0, TimeSignature{3, 4});
    rig.session.project().set_midi_clip_length(rig.track, 0, 6 * quarter);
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
    rig.session.project().set_midi_clip_time_signature(rig.track, 0, TimeSignature{6, 8});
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
    CHECK(NoteEditorModel::pitch_name(0) == "C-1");
    CHECK(NoteEditorModel::pitch_name(127) == "G9");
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
    const auto box = rig.editor.note_at(rig.editor.x_of(2 * step) + 3, rig.editor.y_of(64) + 3);
    REQUIRE(box.has_value());
    CHECK(box->pitch == 64);
    CHECK(box->velocity == 100);
    CHECK(box->rect.width == rig.editor.x_of(3 * step) - rig.editor.x_of(2 * step));
    CHECK(result.dirty->x <= box->rect.x);
    CHECK(result.dirty->x + result.dirty->width >= box->rect.x + box->rect.width);
    CHECK(result.dirty->y == box->rect.y);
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
    rig.session.project().add_midi_note(rig.track, 0, note(60, 0, quarter));
    rig.session.project().add_midi_note(rig.track, 0, note(60, quarter, quarter));
    rig.session.project().add_midi_note(rig.track, 0, note(62, 0, quarter));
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
    rig.session.project().add_midi_note(rig.track, 0, note(60, quarter, 10));
    rig.editor.refresh();
    CHECK(rig.editor.note_at(rig.editor.x_of(quarter), rig.editor.y_of(60) + 2).has_value());
    CHECK(rig.editor.note_at(rig.editor.x_of(quarter) + 3, rig.editor.y_of(60) + 2).has_value());
    CHECK_FALSE(rig.editor.note_at(rig.editor.x_of(quarter) + 4, rig.editor.y_of(60) + 2));
    CHECK_FALSE(rig.editor.note_at(rig.editor.x_of(quarter) - 1, rig.editor.y_of(60) + 2));
    CHECK_FALSE(rig.editor.note_at(rig.editor.x_of(quarter), rig.editor.y_of(61) + 2));
}

TEST_CASE("A new note never changes one of the same pitch", "[app][MID-3][MID-21][MID-25]")
{
    Rig rig;
    const Tick step = rig.editor.grid_step();
    auto& project = rig.session.project();

    SECTION("it ends where the next note starts")
    {
        project.add_midi_note(rig.track, 0, note(60, 3 * step + step / 2, step));
        rig.editor.refresh();
        CHECK(rig.click(3 * step, 60).message.empty());
        CHECK(rig.clip().notes
              == std::vector<MidiNote>{note(60, 3 * step, step / 2), note(60, 3 * step + step / 2, step)});
    }
    SECTION("it starts after an earlier note that its step starts in")
    {
        project.add_midi_note(rig.track, 0, note(60, 4 * step, step / 2));
        rig.editor.refresh();
        // Empty space in the second half of the step.
        CHECK(rig.click(4 * step + step / 2, 60, 4).message.empty());
        CHECK(rig.clip().notes
              == std::vector<MidiNote>{note(60, 4 * step, step / 2),
                                       note(60, 4 * step + step / 2, step)});
    }
    SECTION("a note of another pitch does not matter")
    {
        project.add_midi_note(rig.track, 0, note(61, 3 * step, 2 * step));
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
    rig.session.project().set_midi_clip_length(rig.track, 0, bar - 5000);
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
    rig.session.project().set_midi_clip_region(rig.track, 0, bar / 4, bar / 2);
    rig.session.project().add_midi_note(rig.track, 0, note(60, 0, bar / 8));
    rig.session.project().add_midi_note(rig.track, 0, note(60, bar / 4, bar / 8));
    rig.session.project().add_midi_note(rig.track, 0, note(60, bar / 2, bar / 8));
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
    rig.session.project().set_midi_clip_length(rig.track, 0, 256 * bar);
    for (Tick n = 0; n < 4000; ++n) {
        rig.session.project().add_midi_note(rig.track, 0,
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
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(0).midi_clip->notes.empty());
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
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(1).midi_clip->notes.empty());
        CHECK(rig.session.project().tracks().at(rig.track_index).slots.at(0).midi_clip->notes.empty());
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
    rig.session.project().add_midi_note(rig.track, 0, note(60, 0, quarter));
    CHECK(rig.editor.refresh());
    CHECK_FALSE(rig.editor.refresh());
    // The same count of notes, but a note moved.
    rig.session.project().remove_midi_note(rig.track, 0, 0);
    rig.session.project().add_midi_note(rig.track, 0, note(61, 0, quarter));
    CHECK(rig.editor.refresh());
    rig.session.project().set_midi_clip_region(rig.track, 0, 0, bar / 2);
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
    rig.session.project().add_midi_note(rig.track, 0, note(60, 0, quarter));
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
    rig.session.project().add_midi_note(rig.track, 0, note(60, 0, quarter));
    rig.session.project().add_midi_note(rig.track, 0, note(64, quarter, quarter));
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

// SPDX-License-Identifier: AGPL-3.0-or-later

// What each command of the Edit menu is for, by the part of the window that was clicked last
// and what is selected there, with a window that only notes what it is asked.

#include <evenflow/app/edit_commands.hpp>
#include <evenflow/app/project_models.hpp>

#include "../engine/wav_writer.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <optional>
#include <string>
#include <vector>

using evenflow::test::TempFolder;
using namespace evenflow::app;
using namespace evenflow::engine;
using Part = EditWindow::Part;

namespace {

constexpr Tick bar = 4 * ticks_per_quarter_note;

struct FakeWindow final : EditWindow {
    Part clicked = Part::grid;
    bool timeline = false;
    bool covered = false; // by the lower area
    bool clip_tab = false;
    bool notes_in_sight = false;
    std::optional<ModulatorId> module;
    std::vector<std::string> asked;
    std::string said;
    std::optional<Part> said_by;

    [[nodiscard]] Part part() const override { return clicked; }
    [[nodiscard]] bool timeline_chosen() const override { return timeline; }
    [[nodiscard]] bool timeline_shows() const override { return timeline && !covered; }
    [[nodiscard]] std::optional<ModulatorId> module_selected() const override { return module; }
    void say(Part by, const std::string& message) override
    {
        said_by = by;
        said = message;
    }
    void duplicate(Part) override { asked.emplace_back("duplicate"); }
    void remove(Part) override { asked.emplace_back("remove"); }
    void pasted(const std::string& message) override
    {
        asked.emplace_back("pasted");
        said = message;
    }
    void log(const std::string&) override { asked.emplace_back("log"); }
    [[nodiscard]] bool notes_show() const override { return notes_in_sight; }
    void show_notes(const NoteEditorModel::Result& done) override
    {
        said_by = Part::notes;
        said = done.message;
    }
    [[nodiscard]] bool can_crop_clip() const override { return clip_tab; }
    void crop_clip() override { asked.emplace_back("crop"); }
    [[nodiscard]] bool can_quantize_clip() const override { return clip_tab; }
    void quantize_clip() override { asked.emplace_back("quantize"); }
};

// A track of notes with a clip in its first Slot and one at the start of the Timeline.
struct Rig {
    TempFolder scratch;
    TempFolder settings;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ProjectModels models{session, engine, catalog, settings.path()};
    OpenProjectModels& open = models.open();
    FakeWindow window;
    EditCommands edits{session, open, models.notes, window};
    std::size_t row = open.grid.add_midi_track();
    TrackId keys = project().tracks().at(row).id;
    ClipId slot = project().create_midi_clip(keys, 0).id;
    ClipId clip = project().create_midi_clip_at(keys, 0, bar);

    Project& project() { return session.project(); }
    [[nodiscard]] std::size_t clips() { return project().track(keys).timeline.size(); }
    void on_the_timeline(Part part)
    {
        window.timeline = true;
        window.clicked = part;
    }
};

} // namespace

TEST_CASE("Copy takes what is selected in the part that was clicked last", "[app][PRJ-42]")
{
    Rig rig;
    rig.open.grid.select_track(rig.row);
    CHECK_FALSE(rig.edits.can(Edit::paste));
    CHECK(rig.edits.can(Edit::copy));
    REQUIRE(rig.edits.perform(Edit::copy));
    CHECK(rig.edits.pastes() == "Track");

    rig.open.grid.select_slot(rig.row, 0);
    CHECK(rig.edits.can(Edit::copy));
    REQUIRE(rig.edits.perform(Edit::copy));
    REQUIRE(rig.open.clipboard.clips() != nullptr);

    // A clip of the Grid cannot be seen in the Timeline, and a clip there is not selected yet.
    rig.on_the_timeline(Part::grid);
    CHECK_FALSE(rig.edits.can(Edit::copy));
    rig.window.clicked = Part::clips;
    CHECK_FALSE(rig.edits.can(Edit::copy));
    REQUIRE(rig.edits.perform(Edit::copy));
    CHECK(rig.window.said == "No clip is selected.");
    rig.open.timeline_editor.select(rig.clip);
    CHECK(rig.edits.can(Edit::copy));
    REQUIRE(rig.edits.perform(Edit::copy));
    CHECK(rig.window.said.empty());

    rig.window.clicked = Part::takes;
    CHECK_FALSE(rig.edits.can(Edit::copy));
    REQUIRE(rig.edits.perform(Edit::copy));
    CHECK(rig.window.said == "No take is selected.");

    // The Chain can always be asked, and says itself what to select first.
    rig.window.clicked = Part::chain;
    CHECK(rig.edits.can(Edit::copy));
    REQUIRE(rig.edits.perform(Edit::copy));
    CHECK(rig.window.said_by == Part::chain);
    CHECK_FALSE(rig.window.said.empty());

    rig.window.clicked = Part::modulation;
    CHECK_FALSE(rig.edits.can(Edit::copy));
    rig.window.clicked = Part::other;
    CHECK_FALSE(rig.edits.can(Edit::copy));
}

TEST_CASE("Cut takes away only what it could copy", "[app][PRJ-42]")
{
    Rig rig;
    rig.open.grid.select_track(rig.row);
    CHECK_FALSE(rig.edits.can(Edit::cut)); // tracks are not cut
    rig.open.grid.select_slot(rig.row, 0);
    CHECK(rig.edits.can(Edit::cut));
    REQUIRE(rig.edits.perform(Edit::cut));
    CHECK(rig.open.clipboard.clips() != nullptr);
    CHECK(rig.window.asked == std::vector<std::string>{"remove"});

    rig.on_the_timeline(Part::clips);
    rig.open.timeline_editor.select(rig.clip);
    CHECK(rig.edits.can(Edit::cut));
    REQUIRE(rig.edits.perform(Edit::cut));
    CHECK(rig.clips() == 0);
    CHECK(rig.session.history().undo_name() == "Cut");

    // Clips go where the Timeline is in sight, and into Slots where it is not.
    REQUIRE(rig.edits.perform(Edit::paste));
    CHECK(rig.clips() == 1);
    rig.window.covered = true;
    rig.window.asked.clear();
    REQUIRE(rig.edits.perform(Edit::paste));
    CHECK(rig.clips() == 1);
    CHECK(rig.window.asked == std::vector<std::string>{"pasted"});
}

TEST_CASE("The edit lock holds Cut and Paste back", "[app][PRJ-42]")
{
    Rig rig;
    rig.on_the_timeline(Part::clips);
    rig.open.timeline_editor.select(rig.clip);
    REQUIRE(rig.edits.perform(Edit::copy));
    rig.session.edit_lock().set(true);
    REQUIRE(rig.edits.perform(Edit::cut));
    REQUIRE(rig.edits.perform(Edit::paste));
    CHECK(rig.clips() == 1);
}

TEST_CASE("Select All is for the clips in sight", "[app][UI-173][UI-20]")
{
    Rig rig;
    (void)rig.project().create_midi_clip(rig.keys, 2);
    REQUIRE(rig.edits.can(Edit::select_all));
    REQUIRE(rig.edits.perform(Edit::select_all));
    CHECK(rig.open.grid.selected_slots().size() == 2);
    REQUIRE(rig.edits.perform(Edit::copy));
    REQUIRE(rig.open.clipboard.clips() != nullptr);
    CHECK(rig.open.clipboard.clips()->count() == 2);

    rig.on_the_timeline(Part::grid);
    REQUIRE(rig.edits.perform(Edit::select_all));
    CHECK(rig.open.grid.selected_slots().empty());
    CHECK(rig.open.timeline_editor.clips() == std::vector{rig.clip});
    REQUIRE(rig.session.editor().edit("Clear", [&] { rig.project().remove_clip(rig.clip); }).empty());
    REQUIRE(rig.edits.perform(Edit::select_all));
    CHECK(rig.window.said == "There is no clip to select.");
}

TEST_CASE("Delete and Duplicate are for the part that was clicked last", "[app][PRJ-42]")
{
    Rig rig;
    for (const Edit edit : {Edit::duplicate, Edit::remove}) {
        rig.window.timeline = false;
        rig.window.clicked = Part::grid;
        rig.window.asked.clear();
        rig.open.grid.select_slot(rig.row, 0);
        CHECK(rig.edits.can(edit));
        CHECK_FALSE(rig.edits.perform(edit)); // the Grid's own
        // It is out of sight in the Timeline; a track is not.
        rig.window.timeline = true;
        CHECK_FALSE(rig.edits.can(edit));
        rig.open.grid.select_track(rig.row);
        CHECK(rig.edits.can(edit));

        rig.window.clicked = Part::modulation;
        rig.window.module.reset();
        CHECK(rig.edits.can(edit) == (edit == Edit::duplicate));
        for (const Part part : {Part::chain, Part::modulation}) {
            rig.window.clicked = part;
            rig.window.module = ModulatorId{1};
            CHECK(rig.edits.can(edit));
            CHECK(rig.edits.perform(edit));
        }
        CHECK(rig.window.asked.size() == 2);
    }

    // Never the track under the clips, when none of them is selected.
    rig.window.clicked = Part::clips;
    CHECK(rig.edits.perform(Edit::remove));
    CHECK(rig.clips() == 1);
    CHECK(rig.open.grid.track_position(rig.keys).has_value());
    rig.open.timeline_editor.select(rig.clip);
    CHECK(rig.edits.perform(Edit::duplicate));
    CHECK(rig.clips() == 2);
    CHECK(rig.edits.perform(Edit::remove));
    CHECK(rig.clips() == 1);
    rig.window.clicked = Part::takes;
    CHECK(rig.edits.perform(Edit::remove));
    CHECK(rig.open.grid.track_position(rig.keys).has_value());
}

TEST_CASE("What is for clips or time of the Timeline is off without them", "[app][TED-15]")
{
    Rig rig;
    const std::array of_clips{Edit::split, Edit::crossfade, Edit::reverse, Edit::consolidate,
                              Edit::take_tempo};
    const std::array of_time{Edit::crop, Edit::insert_time, Edit::remove_time};
    const auto all = [&rig](const auto& edits, bool can) {
        for (const Edit edit : edits) {
            CAPTURE(static_cast<int>(edit));
            CHECK(rig.edits.can(edit) == can);
        }
    };
    rig.on_the_timeline(Part::clips);
    all(of_clips, false);
    all(of_time, false);
    CHECK_FALSE(rig.edits.can(Edit::loop_range));
    CHECK_FALSE(rig.edits.can(Edit::next_take));
    rig.open.timeline_editor.select(rig.clip);
    all(of_clips, true);
    all(of_time, false);
    CHECK(rig.edits.can(Edit::loop_range));
    CHECK(rig.edits.can(Edit::next_take));
    rig.open.timeline_editor.select_time(0, bar / 2, rig.row, rig.row);
    all(of_clips, true);
    all(of_time, true);

    // Not while another part was clicked last; the loop range can still be set to it.
    rig.window.clicked = Part::chain;
    all(of_clips, false);
    all(of_time, false);
    CHECK(rig.edits.can(Edit::loop_range));
    CHECK(rig.edits.perform(Edit::loop_range));
    CHECK(rig.project().loop_range() == LoopRange{0, bar / 2});

    rig.window.clicked = Part::clips;
    CHECK(rig.edits.perform(Edit::crop));
    CHECK(rig.project().track(rig.keys).timeline.at(0).end(rig.project().tempo()) == bar / 2);
}

TEST_CASE("Crop and Quantize are for the clip in the Clip tab too", "[app][UI-54]")
{
    Rig rig;
    rig.window.clicked = Part::clip;
    CHECK_FALSE(rig.edits.can(Edit::crop));
    REQUIRE(rig.edits.perform(Edit::quantize)); // it can always be chosen, and says why not
    CHECK(rig.window.asked.empty());
    CHECK_FALSE(rig.window.said.empty());
    rig.window.clip_tab = true;
    CHECK(rig.edits.can(Edit::crop));
    REQUIRE(rig.edits.perform(Edit::crop));
    REQUIRE(rig.edits.perform(Edit::quantize));
    CHECK(rig.window.asked == std::vector<std::string>{"crop", "quantize"});
}

TEST_CASE("Notes are copied, cut, pasted and duplicated, and not their clip", "[app][NOTE-12][PRJ-42]")
{
    Rig rig;
    const auto notes_of = [&rig](ClipId id) { return rig.project().find_clip(id)->midi->notes; };
    const MidiNote first{.pitch = 60, .start = 0, .length = ticks_per_quarter_note};
    const MidiNote other{.pitch = 64, .start = ticks_per_quarter_note,
                         .length = ticks_per_quarter_note};
    rig.project().set_midi_notes(rig.slot, {first, other});
    rig.open.grid.select_slot(rig.row, 0);
    NoteEditorModel& editor = rig.models.notes;
    editor.set_size(1200, 240);
    editor.refresh();
    rig.window.clicked = Part::notes;
    rig.window.notes_in_sight = true;

    // With none selected it is never the clip that they are in.
    for (const Edit edit : {Edit::copy, Edit::cut, Edit::duplicate, Edit::remove}) {
        CHECK_FALSE(rig.edits.can(edit));
        CHECK(rig.edits.perform(edit));
    }
    CHECK(rig.edits.pastes().empty());
    CHECK(rig.window.asked.empty());
    CHECK(notes_of(rig.slot).size() == 2);

    (void)editor.select_next(editor.view().target, false);
    REQUIRE(editor.selected_notes() == std::vector<MidiNote>{first});
    REQUIRE(rig.edits.can(Edit::copy));
    CHECK(rig.edits.perform(Edit::copy));
    CHECK(rig.edits.pastes() == "Note");
    (void)editor.select_all(editor.view().target);
    REQUIRE(rig.edits.can(Edit::duplicate));
    CHECK(rig.edits.perform(Edit::duplicate));
    CHECK(notes_of(rig.slot).size() == 4);
    CHECK(rig.edits.pastes() == "Note"); // as before
    CHECK(rig.edits.perform(Edit::cut));
    CHECK(notes_of(rig.slot).size() == 2);
    CHECK(rig.edits.pastes() == "Notes");
    CHECK(rig.session.editor().history().undo_name() == "Cut Notes");

    // Into another clip, chosen in the Grid, at the place they had.
    const ClipId second = rig.project().create_midi_clip(rig.keys, 1).id;
    rig.open.grid.select_slot(rig.row, 1);
    editor.refresh();
    rig.window.clicked = Part::grid;
    CHECK(rig.edits.perform(Edit::paste));
    REQUIRE(notes_of(second).size() == 2);
    CHECK(notes_of(second).front().start == 2 * ticks_per_quarter_note);
    CHECK(rig.window.asked.empty());

    // Out of sight they are not changed.
    rig.window.notes_in_sight = false;
    CHECK(rig.edits.perform(Edit::paste));
    CHECK(rig.window.asked == std::vector<std::string>{"pasted"});
    CHECK_FALSE(rig.window.said.empty());
    CHECK(notes_of(second).size() == 2);
}

TEST_CASE("From the Clip tab a clip of the Timeline is duplicated, and not its track",
          "[app][PRJ-42][UI-129]")
{
    Rig rig;
    rig.on_the_timeline(Part::clip);
    rig.open.grid.select_track(rig.row);
    rig.open.timeline_editor.select(rig.clip);
    const std::size_t tracks = rig.project().tracks().size();
    CHECK(rig.edits.can(Edit::duplicate));
    CHECK(rig.edits.perform(Edit::duplicate));
    CHECK(rig.clips() == 2);
    CHECK(rig.edits.can(Edit::remove));
    CHECK(rig.edits.perform(Edit::remove));
    CHECK(rig.clips() == 1);
    CHECK(rig.project().tracks().size() == tracks);
}

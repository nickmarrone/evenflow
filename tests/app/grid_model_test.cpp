// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/finish_tasks.hpp"
#include "../engine/midi_bytes.hpp"
#include "../engine/unity_level.hpp"
#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/next_action.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using evenflow::app::GridModel;
using evenflow::app::ProjectEditor;
using evenflow::app::launch_quantization_choices;
using evenflow::app::launch_quantization_name;
using evenflow::engine::ClipId;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::QuantizationGrid;
using evenflow::engine::TrackId;
using evenflow::engine::project_document;
using evenflow::test::copy_to_timeline;
using evenflow::test::set_track_group;
using evenflow::test::Bytes;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

struct App {
    TempFolder sources;
    TempFolder folder;
    std::shared_ptr<evenflow::engine::BackgroundWorker> worker =
        std::make_shared<evenflow::engine::BackgroundWorker>();
    Project project{folder.path(), 4, {.cache = nullptr, .worker = worker}};
    Engine engine;
    App()
    {
        (void)evenflow::test::add_unity_track(project, "Audio 1");
        // At once, so the tests need not wait for a bar line.
        project.set_launch_quantization(evenflow::engine::LaunchQuantization::none());
    }
};

} // namespace

TEST_CASE("The Grid shows each Slot empty until a file is imported into it", "[app][GRID-1][UI-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    CHECK(grid.track_count() == 1);
    CHECK(grid.scene_count() == 4);
    CHECK(grid.track_name(0) == "Audio 1");
    CHECK_FALSE(grid.slot(0, 2).filled);

    const auto file = app.sources.write("kick.wav", float_wav_file(48000, {std::vector<float>(10, 0.5f)}));
    CHECK(grid.import_file(0, 2, file).empty());

    const auto slot = grid.slot(0, 2);
    CHECK(slot.filled);
    CHECK(slot.name == "kick");
    CHECK_FALSE(slot.playing);
}

TEST_CASE("A file that cannot be imported gives a message, not a dialog", "[app][AUD-1][UI-22]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file = app.sources.write("notes.wav", Bytes{'h', 'i'});

    const std::string message = grid.import_file(0, 0, file);

    CHECK_THAT(message, ContainsSubstring("notes.wav"));
    CHECK_FALSE(grid.slot(0, 0).filled);
}

TEST_CASE("A Slot's launch control plays its clip and the track's stop control stops it",
          "[app][GRID-3][UI-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    // Tape: the first sample is the file's own (Smooth, the default,
    // starts from its stretcher's silence).
    grid.set_default_stretch_mode(evenflow::engine::StretchMode::repitch);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(4800, 0.5f)}));
    REQUIRE(grid.import_file(0, 1, file).empty());
    OfflineRenderer renderer(app.engine, stereo);

    grid.launch(0, 0); // empty: nothing happens
    grid.launch(0, 1);
    const auto played = renderer.render(1200);
    CHECK(played[0][0] == 0.5f);
    CHECK(grid.slot(0, 1).playing);
    // Imported through the app, the clip is fitted to the tempo (AUD-20): 0.1 s
    // become one bar of 2 s, of which 1200 frames at 48 kHz have played.
    CHECK(grid.slot(0, 1).progress == Catch::Approx(0.0125).margin(0.001));

    grid.stop(0);
    (void)renderer.render(1200);
    CHECK_FALSE(grid.slot(0, 1).playing);
}

TEST_CASE("A playing clip's progress runs through its region", "[app][AUD-40][UI-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(4800, 0.5f)}));
    REQUIRE(grid.import_file(0, 1, file).empty());
    app.project.set_clip_stretch(app.project.clip_at(app.project.tracks()[0].id, 1), false);
    app.project.set_clip_region(app.project.clip_at(app.project.tracks()[0].id, 1), 1200, 3600);
    app.engine.update(app.project);
    OfflineRenderer renderer(app.engine, stereo);

    grid.launch(0, 1);
    (void)renderer.render(1200);
    CHECK(grid.slot(0, 1).playing);
    // 1200 frames into a region of 2400.
    CHECK(grid.slot(0, 1).progress == Catch::Approx(0.5));
}

TEST_CASE("Removing a playing clip empties its Slot and silences it", "[app][GRID-1][RT-2]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    REQUIRE(grid.import_file(0, 0, file).empty());
    OfflineRenderer renderer(app.engine, stereo);
    grid.launch(0, 0);
    (void)renderer.render(640);

    grid.remove_clip(0, 0);
    const auto after = renderer.render(1000);

    CHECK_FALSE(grid.slot(0, 0).filled);
    CHECK_FALSE(grid.slot(0, 0).playing);
    CHECK(after[0][999] == 0.0f);
}

TEST_CASE("A launched Slot shows as pending until its boundary, then as playing",
          "[app][GRID-5][UI-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    grid.set_launch_quantization({.grid = QuantizationGrid::quarter_note});
    CHECK(grid.launch_quantization() == LaunchQuantization{.grid = QuantizationGrid::quarter_note});
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    REQUIRE(grid.import_file(0, 0, file).empty());
    REQUIRE(grid.import_file(0, 1, file).empty());
    OfflineRenderer renderer(app.engine, stereo);
    REQUIRE(app.engine.transport().play());
    (void)renderer.render(1000); // 120 BPM: the next quarter note is at 24 000

    grid.launch(0, 0);
    (void)renderer.render(1000);
    CHECK(grid.slot(0, 0).pending);
    CHECK_FALSE(grid.slot(0, 0).playing);

    // Another launch on the track replaces the pending one (GRID-5).
    grid.launch(0, 1);
    (void)renderer.render(1000);
    CHECK_FALSE(grid.slot(0, 0).pending);
    CHECK(grid.slot(0, 1).pending);

    (void)renderer.render(22'000);
    CHECK_FALSE(grid.slot(0, 1).pending);
    CHECK(grid.slot(0, 1).playing);
}

TEST_CASE("A clip's launch quantization is Global until set", "[app][TR-11]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    REQUIRE(grid.import_file(0, 2, file).empty());
    CHECK_FALSE(grid.clip_launch_quantization(0, 2).has_value());

    // The clip's own value is heard at once: here, a bar instead of None.
    grid.set_clip_launch_quantization(0, 2, LaunchQuantization{});
    CHECK(grid.clip_launch_quantization(0, 2) == LaunchQuantization{});
    OfflineRenderer renderer(app.engine, stereo);
    REQUIRE(app.engine.transport().play());
    (void)renderer.render(1000);
    grid.launch(0, 2);
    (void)renderer.render(1000);
    CHECK(grid.slot(0, 2).pending);

    grid.set_clip_launch_quantization(0, 2, std::nullopt);
    CHECK_FALSE(grid.clip_launch_quantization(0, 2).has_value());
}

TEST_CASE("Every launch quantization value can be chosen by name", "[app][TR-10][UI-2]")
{
    const auto choices = launch_quantization_choices();
    // None, four bar and five note values, and a triplet of each of the nine.
    CHECK(choices.size() == 19);
    CHECK(choices.front() == LaunchQuantization::none());
    std::set<std::string> names;
    for (const LaunchQuantization& choice : choices) {
        names.insert(launch_quantization_name(choice));
    }
    CHECK(names.size() == choices.size());
    CHECK(launch_quantization_name(LaunchQuantization::none()) == "None");
    CHECK(launch_quantization_name({.grid = QuantizationGrid::one_bar}) == "1 bar");
    CHECK(launch_quantization_name({.grid = QuantizationGrid::eight_bars}) == "8 bars");
    CHECK(launch_quantization_name({.grid = QuantizationGrid::sixteenth_note}) == "1/16");
    CHECK(launch_quantization_name({.grid = QuantizationGrid::eighth_note, .triplet = true})
          == "1/8 triplet");
}

TEST_CASE("Grid edits reach the engine while a clip plays, and bad moves give a message",
          "[app][GRID-6][GRID-1]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    REQUIRE(grid.import_file(0, 0, file).empty());
    grid.add_midi_track("Notes");
    CHECK(grid.track_count() == 2);

    OfflineRenderer renderer(app.engine, stereo);
    grid.launch(0, 0);
    (void)renderer.render(200);
    REQUIRE(grid.slot(0, 0).playing);

    // The playing clip goes on through a reorder, a rename and a Scene move.
    grid.move_track(0, 1);
    grid.rename_track(1, "Renamed");
    grid.add_scene("Extra");
    grid.move_scene(0, 2);
    (void)renderer.render(200);
    CHECK(grid.track_name(1) == "Renamed");
    CHECK(grid.scene_name(grid.scene_count() - 1) == "Extra");
    CHECK(grid.slot(1, 2).playing);
    CHECK_FALSE(grid.slot(1, 0).filled);

    // An audio clip onto the MIDI Track is refused, and nothing changes.
    CHECK_FALSE(grid.move_clip(1, 2, 0, 0).empty());
    CHECK_FALSE(grid.copy_clip(1, 2, 0, 0).empty());
    CHECK(grid.slot(1, 2).playing);
    CHECK_FALSE(grid.slot(0, 0).filled);

    CHECK(grid.move_clip(1, 2, 1, 3).empty());
    (void)renderer.render(200);
    CHECK(grid.slot(1, 3).playing);
}

TEST_CASE("A Scene's launch control launches its row and stops tracks with an empty Slot",
          "[app][GRID-10][GRID-12]")
{
    App app;
    (void)evenflow::test::add_unity_track(app.project, "Audio 2");
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    REQUIRE(grid.import_file(0, 0, file).empty());
    REQUIRE(grid.import_file(1, 1, file).empty());
    OfflineRenderer renderer(app.engine, stereo);

    grid.launch_scene(0);
    (void)renderer.render(640);
    CHECK(grid.slot(0, 0).playing);
    CHECK_FALSE(grid.slot(1, 1).playing);

    // Scene 1 is empty on track 0 and filled on track 1.
    grid.launch_scene(1);
    (void)renderer.render(1000);
    CHECK_FALSE(grid.slot(0, 0).playing);
    CHECK(grid.slot(1, 1).playing);
}

TEST_CASE("What launching a Scene does to each track is said before", "[app][UI-86][GRID-10][GRID-40]")
{
    App app;
    (void)evenflow::test::add_unity_track(app.project, "Audio 2");
    (void)evenflow::test::add_unity_track(app.project, "Audio 3");
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    for (const auto& [track, scene] : {std::pair{0, 0}, {1, 0}, {1, 1}}) {
        REQUIRE(grid.import_file(static_cast<std::size_t>(track), static_cast<std::size_t>(scene),
                                 file)
                    .empty());
    }
    grid.rename_clip(1, 1, "Second");
    using Does = GridModel::SceneEffect::Does;
    using Effects = std::vector<GridModel::SceneEffect>;
    CHECK(grid.scene_effects(0)
          == Effects{{.track = 0, .does = Does::starts, .clip = "level"},
                     {.track = 1, .does = Does::starts, .clip = "level"},
                     {.track = 2, .does = Does::stays_silent}});

    OfflineRenderer renderer(app.engine, stereo);
    grid.launch_scene(0);
    (void)renderer.render(640);
    CHECK(grid.scene_effects(1)
          == Effects{{.track = 0, .does = Does::stops, .now = "level"},
                     {.track = 1, .does = Does::starts, .clip = "Second", .now = "level"},
                     {.track = 2, .does = Does::stays_silent}});
    grid.set_stop_mark(0, 1, false);
    CHECK(grid.scene_effects(1)[0].does == Does::plays_on);

    // As it says, so it is.
    grid.launch_scene(1);
    (void)renderer.render(1000);
    CHECK(grid.slot(0, 0).playing);
    CHECK(grid.slot(1, 1).playing);
}

TEST_CASE("Scenes are shown numbered by position, with their name", "[app][GRID-12]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    CHECK(grid.scene_label(0) == "1");
    CHECK(grid.scene_label(2) == "3");
    grid.rename_scene(2, "Chorus");
    CHECK(grid.scene_label(2) == "3  Chorus");
    // The number follows the position when the Scene moves.
    grid.move_scene(2, 0);
    CHECK(grid.scene_label(0) == "1  Chorus");
    CHECK(grid.scene_label(2) == "3");
}

TEST_CASE("A stretched clip's progress runs through its region in ticks", "[app][AUD-11][UI-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(4800, 0.5f)}));
    REQUIRE(grid.import_file(0, 1, file).empty());
    // The fitted clip is one bar of 322 560 ticks; play its second half.
    const auto track = app.project.tracks()[0].id;
    app.project.set_clip_tick_region(app.project.clip_at(track, 1), 161'280, std::nullopt);
    app.engine.update(app.project);
    OfflineRenderer renderer(app.engine, stereo);

    grid.launch(0, 1);
    (void)renderer.render(24'000); // a quarter of the bar's 96 000 frames
    CHECK(grid.slot(0, 1).playing);
    CHECK(grid.slot(0, 1).progress == Catch::Approx(0.5).margin(0.01));
}

TEST_CASE("A MIDI Track's Slots hold MIDI clips that launch, move and show their progress",
          "[app][MID-1][MID-2][TRK-12][GRID-1][UI-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    grid.add_midi_track("Notes");
    REQUIRE(grid.is_midi_track(1));
    CHECK_FALSE(grid.is_midi_track(0));

    // A Standard MIDI File is imported into a MIDI Track's Slot; an audio file is
    // not, and a MIDI file does not go on an Audio Track.
    using evenflow::test::MidiTrackBytes;
    MidiTrackBytes notes;
    notes.note_on(0, 0, 60, 100).note_off(480, 0, 60).end();
    const auto mid = app.sources.write("tune.mid", evenflow::test::midi_file_bytes(0, 480, {notes}));
    CHECK(grid.import_file(1, 1, mid).empty());
    CHECK(grid.slot(1, 1).filled);
    CHECK(grid.slot(1, 1).name == "tune");
    CHECK_FALSE(grid.import_file(0, 0, mid).empty());
    CHECK_FALSE(grid.slot(0, 0).filled);
    const auto broken = app.sources.write("broken.mid", Bytes{'n', 'o', 'p', 'e'});
    CHECK_THAT(grid.import_file(1, 2, broken), ContainsSubstring("MIDI"));
    CHECK_FALSE(grid.slot(1, 2).filled);

    CHECK(grid.create_midi_clip(1, 0).empty());
    CHECK(grid.slot(1, 0).filled);
    CHECK_FALSE(grid.create_midi_clip(0, 0).empty());
    grid.rename_clip(1, 0, "Empty one");
    CHECK(grid.slot(1, 0).name == "Empty one");

    // Launching plays the clip: the grid shows it playing, with progress.
    OfflineRenderer renderer(app.engine, stereo);
    app.engine.update(app.project);
    grid.launch(1, 1);
    (void)renderer.render(2000);
    CHECK(grid.slot(1, 1).playing);
    CHECK(grid.slot(1, 1).progress > 0.0);
    CHECK_FALSE(grid.slot(1, 0).playing);

    // A MIDI clip moves and copies between MIDI Tracks' Slots, and not onto an Audio Track.
    CHECK(grid.copy_clip(1, 1, 1, 3).empty());
    CHECK(grid.slot(1, 3).name == "tune");
    CHECK_FALSE(grid.move_clip(1, 1, 0, 1).empty());
    CHECK(grid.slot(1, 1).filled);
    CHECK(grid.move_clip(1, 0, 1, 2).empty());
    CHECK_FALSE(grid.slot(1, 0).filled);
    CHECK(grid.slot(1, 2).filled);
}

TEST_CASE("A Group is added to the Grid, and takes no clips", "[app][GRP-1][GRP-3][GRID-6]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    (void)grid.add_midi_track();
    REQUIRE(grid.add_group() == 2);
    REQUIRE(grid.add_group() == 3);
    CHECK(grid.track_name(2) == "Group 1");
    CHECK(grid.track_name(3) == "Group 2");
    CHECK(grid.is_group(2));
    CHECK_FALSE(grid.is_midi_track(2));
    CHECK_FALSE(grid.is_group(0));
    CHECK_FALSE(grid.is_group(1));

    // Each way to a clip says why there is none.
    const auto sound = app.sources.write(
        "sound.wav", float_wav_file(48000, {std::vector<float>(100, 0.5f)}));
    CHECK_THAT(grid.import_file(2, 0, sound), ContainsSubstring("Group"));
    CHECK_FALSE(grid.create_midi_clip(2, 0).empty());
    REQUIRE(grid.import_file(0, 0, sound).empty());
    REQUIRE(grid.create_midi_clip(1, 0).empty());
    for (const std::size_t track : {std::size_t{0}, std::size_t{1}}) {
        CHECK_THAT(grid.move_clip(track, 0, 2, 0), ContainsSubstring("Group"));
        CHECK_THAT(grid.copy_clip(track, 0, 2, 0), ContainsSubstring("Group"));
        CHECK(grid.slot(track, 0).filled);
    }
    CHECK_FALSE(grid.slot(2, 0).filled);
}

TEST_CASE("A track moved right passes a Group whole, and stays in its own", "[app][GRP-1][GRID-6]")
{
    App app; // one Audio Track
    const auto group = app.project.add_group("Group");
    const auto first = app.project.add_audio_track("First");
    const auto second = app.project.add_audio_track("Second");
    set_track_group(app.project, first, group);
    set_track_group(app.project, second, group);
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto lone = grid.track_id(0);

    CHECK_FALSE(grid.can_move_left(0));
    CHECK(grid.can_move_right(0));
    CHECK_FALSE(grid.can_move_left(*grid.track_position(first)));
    CHECK(grid.can_move_right(*grid.track_position(first)));
    CHECK(grid.can_move_left(*grid.track_position(second)));
    CHECK_FALSE(grid.can_move_right(*grid.track_position(second)));
    CHECK_FALSE(grid.can_move_right(*grid.track_position(group)));

    CHECK(grid.move_track_right(0) == 3);
    CHECK(grid.track_ids() == std::vector{group, first, second, lone});
    CHECK(grid.move_track_right(0) == 1);
    CHECK(grid.track_ids() == std::vector{lone, group, first, second});
    CHECK(grid.move_track_left(1) == 0);
    CHECK(grid.track_ids() == std::vector{group, first, second, lone});
    CHECK(grid.move_track_right(1) == 2);
    CHECK(grid.move_track_left(3) == 0);
    CHECK(grid.track_ids() == std::vector{lone, group, second, first});
}

namespace {

// "Audio 1", Drums {Kick, Hats {Hat}}, Bass
struct Grouped {
    App app;
    TrackId audio = app.project.tracks()[0].id;
    TrackId drums = app.project.add_group("Drums");
    TrackId kick = app.project.add_audio_track("Kick");
    TrackId hats = app.project.add_group("Hats");
    TrackId hat = app.project.add_midi_track("Hat");
    TrackId bass = app.project.add_midi_track("Bass");
    std::optional<ProjectEditor> editor;
    std::optional<GridModel> model;

    Grouped()
    {
        set_track_group(app.project, kick, drums);
        set_track_group(app.project, hats, drums);
        set_track_group(app.project, hat, hats);
        editor.emplace(app.project, app.engine);
        model.emplace(*editor, app.engine);
    }
    GridModel& grid() { return *model; }
    std::size_t at(TrackId track) { return grid().track_position(track).value(); }
    void select(const std::vector<TrackId>& tracks)
    {
        grid().clear_selection();
        for (const TrackId track : tracks) {
            grid().toggle_track(at(track));
        }
    }
    // The names in order, each after as many dots as there are Groups around it.
    std::vector<std::string> outline() const
    {
        std::vector<std::string> lines;
        for (const auto& track : app.project.tracks()) {
            std::string line = track.name;
            for (auto group = track.group; group; group = app.project.track(*group).group) {
                line.insert(line.begin(), '.');
            }
            lines.push_back(line);
        }
        return lines;
    }
    // That the last edit was one step of this name, which is taken back whole.
    void check_undo(const std::string& step, const std::string& before)
    {
        CHECK(editor->history().undo_name() == step);
        (void)editor->undo();
        CHECK(project_document(app.project) == before);
        CHECK_FALSE(editor->history().can_undo());
    }
};

using Outline = std::vector<std::string>;

} // namespace

TEST_CASE("Several tracks are selected one by one, or from one to another", "[app][GRP-2]")
{
    Grouped rig;
    GridModel& grid = rig.grid();
    using Kind = GridModel::Selection::Kind;
    using Positions = std::vector<std::size_t>;
    CHECK(grid.selected_tracks().empty());

    grid.select_track(4);
    CHECK(grid.selected_tracks() == Positions{4});
    grid.toggle_track(1);
    CHECK(grid.selected_tracks() == Positions{1, 4});
    CHECK(grid.selection().track == 1); // the one whose chain is shown
    CHECK(grid.is_track_selected(4));
    CHECK_FALSE(grid.is_track_selected(2));
    grid.pick_track(4);
    CHECK(grid.selected_tracks() == Positions{1, 4});
    CHECK(grid.selection().track == 4);
    grid.toggle_track(4);
    CHECK(grid.selection().track == 1);
    grid.toggle_track(1);
    CHECK(grid.selection().kind == Kind::none);
    CHECK(grid.selected_tracks().empty());

    grid.select_tracks_to(3); // from nothing
    CHECK(grid.selected_tracks() == Positions{3});
    grid.select_tracks_to(5);
    CHECK(grid.selected_tracks() == Positions{3, 4, 5});
    grid.select_tracks_to(1); // from the same one again
    CHECK(grid.selected_tracks() == Positions{1, 2, 3});
    CHECK(grid.selection().track == 3);
    grid.pick_track(5);
    CHECK(grid.selected_tracks() == Positions{5});

    // One that is gone is selected no more, and a Slot is no track.
    grid.select_tracks_to(4);
    grid.remove_track(4);
    CHECK(grid.selected_tracks() == Positions{4});
    grid.select_slot(0, 0);
    CHECK(grid.selected_tracks().empty());
    grid.toggle_track(1);
    CHECK(grid.selected_tracks() == Positions{1});
}

TEST_CASE("The selected tracks are put into a Group, and a Group is removed",
          "[app][GRP-2][PRJ-30]")
{
    Grouped rig;
    GridModel& grid = rig.grid();
    const std::string before = project_document(rig.app.project);
    CHECK_FALSE(grid.group_selection());
    CHECK_FALSE(grid.ungroup_selection());

    SECTION("a Group of several")
    {
        rig.select({rig.bass, rig.audio});
        CHECK_FALSE(grid.can_ungroup());
        CHECK_FALSE(grid.ungroup_selection());
        CHECK(grid.group_selection());
        CHECK(rig.outline()
              == Outline{"Group 1", ".Audio 1", ".Bass", "Drums", ".Kick", ".Hats", "..Hat"});
        CHECK(grid.selected_tracks() == std::vector<std::size_t>{0});
        CHECK(grid.can_ungroup());
        rig.check_undo("Group Tracks", before);
    }
    SECTION("a Group of one")
    {
        rig.select({rig.hat});
        CHECK(grid.group_selection());
        CHECK(rig.outline()
              == Outline{"Audio 1", "Drums", ".Kick", ".Hats", "..Group 1", "...Hat", "Bass"});
        rig.check_undo("Group Track", before);
    }
    SECTION("a Group removed")
    {
        rig.select({rig.drums, rig.bass});
        CHECK(grid.can_ungroup());
        CHECK(grid.ungroup_selection());
        CHECK(rig.outline() == Outline{"Audio 1", "Kick", "Hats", ".Hat", "Bass"});
        CHECK(grid.selected_tracks() == std::vector<std::size_t>{1, 2});
        CHECK(grid.selection().track == 1);
        rig.check_undo("Ungroup", before);
    }
    SECTION("a Group removed, and one in it")
    {
        rig.select({rig.hats, rig.drums});
        CHECK(grid.ungroup_selection());
        CHECK(rig.outline() == Outline{"Audio 1", "Kick", "Hat", "Bass"});
        CHECK(grid.selected_tracks() == std::vector<std::size_t>{1, 2});
        rig.check_undo("Ungroup", before);
    }
}

TEST_CASE("Several selected tracks are copied and deleted in one step",
          "[app][GRP-2][GRP-7][PRJ-30]")
{
    Grouped rig;
    GridModel& grid = rig.grid();
    const std::string before = project_document(rig.app.project);
    rig.select({rig.bass, rig.hat, rig.hats});

    SECTION("copied")
    {
        CHECK(grid.duplicate_selection());
        CHECK(rig.outline()
              == Outline{"Audio 1", "Drums", ".Kick", ".Hats", "..Hat", ".Hats copy", "..Hat",
                         "Bass", "Bass copy"});
        CHECK(grid.selected_tracks() == std::vector<std::size_t>{5, 8});
        rig.check_undo("Duplicate Tracks", before);
    }
    SECTION("deleted")
    {
        CHECK(grid.delete_selection());
        CHECK(rig.outline() == Outline{"Audio 1", "Drums", ".Kick"});
        CHECK(grid.selection().kind == GridModel::Selection::Kind::none);
        rig.check_undo("Delete Tracks", before);
    }
}

TEST_CASE("Tracks are dragged within a Group, into one and out of it", "[app][GRP-2][PRJ-30]")
{
    using evenflow::app::grid_layout::ColumnPart;
    using evenflow::app::grid_layout::ColumnPoint;
    Grouped rig;
    GridModel& grid = rig.grid();
    const std::string before = project_document(rig.app.project);
    // Drops the track there; the line was shown before the column `line`.
    const auto drop = [&](TrackId track, TrackId on, ColumnPart part, std::size_t line) {
        const ColumnPoint point{rig.at(on), part};
        const auto place = grid.track_drop(rig.at(track), point);
        REQUIRE(place.has_value());
        CHECK(place->position == line);
        grid.drop_track(rig.at(track), point);
    };

    SECTION("into a Group, at its end")
    {
        drop(rig.audio, rig.drums, ColumnPart::middle, 5);
        CHECK(rig.outline() == Outline{"Drums", ".Kick", ".Hats", "..Hat", ".Audio 1", "Bass"});
        rig.check_undo("Move Track", before);
    }
    SECTION("into a Group, at its start")
    {
        drop(rig.bass, rig.drums, ColumnPart::right_edge, 2);
        CHECK(rig.outline() == Outline{"Audio 1", "Drums", ".Bass", ".Kick", ".Hats", "..Hat"});
    }
    SECTION("in the place of one in a Group, from either side")
    {
        drop(rig.bass, rig.kick, ColumnPart::middle, 2);
        CHECK(rig.outline() == Outline{"Audio 1", "Drums", ".Bass", ".Kick", ".Hats", "..Hat"});
        drop(rig.audio, rig.kick, ColumnPart::middle, 4);
        CHECK(rig.outline() == Outline{"Drums", ".Bass", ".Kick", ".Audio 1", ".Hats", "..Hat"});
    }
    SECTION("after the last in a Group")
    {
        drop(rig.audio, rig.hat, ColumnPart::right_edge, 5);
        CHECK(rig.outline() == Outline{"Drums", ".Kick", ".Hats", "..Hat", "..Audio 1", "Bass"});
    }
    SECTION("out of a Group, before it and after it")
    {
        drop(rig.hat, rig.drums, ColumnPart::left_edge, 1);
        CHECK(rig.outline() == Outline{"Audio 1", "Hat", "Drums", ".Kick", ".Hats", "Bass"});
        drop(rig.kick, rig.bass, ColumnPart::left_edge, 5);
        CHECK(rig.outline() == Outline{"Audio 1", "Hat", "Drums", ".Hats", "Kick", "Bass"});
    }
    SECTION("past the last column")
    {
        CHECK(grid.track_drop(rig.at(rig.hats), std::nullopt)->position == 6);
        grid.drop_track(rig.at(rig.hats), std::nullopt);
        CHECK(rig.outline() == Outline{"Audio 1", "Drums", ".Kick", "Bass", "Hats", ".Hat"});
    }
    SECTION("with the others that are selected")
    {
        rig.select({rig.audio, rig.bass});
        drop(rig.bass, rig.hats, ColumnPart::middle, 5);
        CHECK(rig.outline() == Outline{"Drums", ".Kick", ".Hats", "..Hat", "..Audio 1", "..Bass"});
        rig.check_undo("Move Tracks", before);
    }
    SECTION("not where they are, nor into themselves")
    {
        for (const auto part :
             {ColumnPart::left_edge, ColumnPart::middle, ColumnPart::right_edge}) {
            grid.drop_track(rig.at(rig.kick), ColumnPoint{rig.at(rig.kick), part});
            grid.drop_track(rig.at(rig.drums), ColumnPoint{rig.at(rig.hats), part});
            CHECK_FALSE(grid.track_drop(rig.at(rig.drums), ColumnPoint{rig.at(rig.hats), part}));
        }
        CHECK_FALSE(grid.track_drop(rig.at(rig.bass), ColumnPoint{5, ColumnPart::middle}));
        CHECK(project_document(rig.app.project) == before);
        CHECK_FALSE(rig.editor->history().can_undo());
    }
}

TEST_CASE("A folded Group hides its tracks, which is no edit and changes nothing heard",
          "[app][GRP-5][UI-30]")
{
    using evenflow::app::grid_layout::ColumnPart;
    using evenflow::app::grid_layout::ColumnPoint;
    using Kind = GridModel::Selection::Kind;
    using Shown = std::vector<std::size_t>;
    Grouped rig;
    GridModel& grid = rig.grid();
    evenflow::app::MixerModel mixer(*rig.editor, rig.app.engine);
    CHECK(grid.shown_tracks() == Shown{0, 1, 2, 3, 4, 5});
    CHECK(grid.groups_over(rig.at(rig.hat)) == Shown{1, 3});
    CHECK(grid.groups_over(rig.at(rig.drums)) == Shown{1});
    CHECK(grid.groups_over(rig.at(rig.bass)).empty());

    grid.fold(rig.at(rig.drums), true);
    CHECK(grid.is_folded(rig.at(rig.drums)));
    CHECK_FALSE(grid.is_folded(rig.at(rig.hats)));
    CHECK(grid.shown_tracks() == Shown{0, 1, 5});
    CHECK(mixer.shown_track_ids() == std::vector{rig.audio, rig.drums, rig.bass});
    CHECK_FALSE(rig.editor->history().can_undo());

    SECTION("what was selected in it gives way to the Group")
    {
        grid.fold(rig.at(rig.drums), false);
        grid.select_slot(rig.at(rig.hat), 2);
        grid.fold(rig.at(rig.hats), true);
        CHECK(grid.selection() == GridModel::Selection{Kind::empty_slot, rig.at(rig.hats), 2});
        rig.select({rig.kick, rig.audio});
        grid.fold(rig.at(rig.drums), true);
        CHECK(grid.selected_tracks() == Shown{0, 1});
        rig.select({rig.bass});
        grid.fold(rig.at(rig.drums), true);
        CHECK(grid.selected_tracks() == Shown{5});
    }
    SECTION("from one track to another, what is hidden is not selected by itself")
    {
        grid.select_track(rig.at(rig.audio));
        grid.select_tracks_to(rig.at(rig.bass));
        CHECK(grid.selected_tracks() == Shown{0, 1, 5});
    }
    SECTION("a track dropped after it goes past what it holds, and one into it is hidden")
    {
        const ColumnPoint after{rig.at(rig.drums), ColumnPart::right_edge};
        CHECK(grid.track_drop(rig.at(rig.audio), after)->position == 5);
        grid.drop_track(rig.at(rig.audio), after);
        CHECK(rig.outline() == Outline{"Drums", ".Kick", ".Hats", "..Hat", "Audio 1", "Bass"});
        grid.select_track(rig.at(rig.audio));
        grid.drop_track(rig.at(rig.audio), ColumnPoint{rig.at(rig.drums), ColumnPart::middle});
        CHECK(rig.outline() == Outline{"Drums", ".Kick", ".Hats", "..Hat", ".Audio 1", "Bass"});
        CHECK(grid.selected_tracks() == Shown{rig.at(rig.drums)});
        (void)rig.editor->undo();
        CHECK(grid.is_folded(rig.at(rig.drums)));
    }
    SECTION("only a Group folds")
    {
        grid.fold(rig.at(rig.bass), true);
        CHECK_FALSE(grid.is_folded(rig.at(rig.bass)));
        CHECK(grid.shown_tracks() == Shown{0, 1, 5});
    }
}

TEST_CASE("Folding a Group changes nothing that is heard", "[app][GRP-5]")
{
    const auto render = [](bool fold) {
        Grouped rig;
        GridModel& grid = rig.grid();
        const auto file = rig.app.sources.write(
            "level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
        REQUIRE(grid.import_file(rig.at(rig.kick), 0, file).empty());
        OfflineRenderer renderer(rig.app.engine, stereo);
        grid.launch(rig.at(rig.drums), 0);
        auto samples = renderer.render(640)[0];
        if (fold) {
            grid.fold(rig.at(rig.drums), true);
        }
        const auto after = renderer.render(640)[0];
        samples.insert(samples.end(), after.begin(), after.end());
        return samples;
    };
    const auto samples = render(true);
    CHECK(samples.back() > 0.1f);
    CHECK(samples == render(false));
}

TEST_CASE("A Group's Slot stands for those of its tracks, and launches and stops them",
          "[app][GRP-6][UI-20][UI-73]")
{
    using Kind = GridModel::Selection::Kind;
    Grouped rig;
    GridModel& grid = rig.grid();
    const auto file = rig.app.sources.write(
        "level.wav", float_wav_file(48000, {std::vector<float>(480'000, 0.5f)}));
    const std::size_t kick = rig.at(rig.kick);
    const std::size_t hat = rig.at(rig.hat);
    const std::size_t drums = rig.at(rig.drums);
    const std::size_t hats = rig.at(rig.hats);
    REQUIRE(grid.import_file(kick, 0, file).empty());
    REQUIRE(grid.create_midi_clip(hat, 0).empty());
    REQUIRE(grid.import_file(kick, 1, file).empty());
    REQUIRE(grid.import_file(rig.at(rig.audio), 2, file).empty());
    grid.set_track_colour(drums, evenflow::engine::Colour{1, 2, 3});

    CHECK(grid.slot(drums, 0).filled);
    CHECK(grid.slot(drums, 0).name == "2 clips");
    CHECK(grid.slot(drums, 0).colour == evenflow::engine::Colour{1, 2, 3});
    CHECK(grid.slot(hats, 0).name == "1 clip");
    CHECK(grid.slot(drums, 1).filled);
    CHECK_FALSE(grid.slot(hats, 1).filled);
    CHECK_FALSE(grid.slot(drums, 2).filled);

    OfflineRenderer renderer(rig.app.engine, stereo);
    grid.launch(drums, 0);
    (void)renderer.render(640);
    CHECK(grid.slot(kick, 0).playing);
    CHECK(grid.slot(hat, 0).playing);
    CHECK(grid.slot(drums, 0).playing);
    CHECK(grid.slot(hats, 0).playing);
    CHECK(grid.slot(drums, 0).name == "2 of 2 on"); // UI-73
    CHECK(grid.slot(hats, 0).name == "1 of 1 on");
    CHECK_FALSE(grid.slot(drums, 1).playing);

    // An empty Slot among them stops its track, as a Scene does.
    grid.launch(drums, 1);
    (void)renderer.render(1000);
    CHECK_FALSE(grid.slot(drums, 0).playing);
    CHECK(grid.slot(drums, 1).playing);
    CHECK_FALSE(grid.slot(hat, 0).playing);

    // Where they wait for a boundary, so does the Group's.
    grid.set_launch_quantization({.grid = QuantizationGrid::eight_bars});
    grid.select_slot(drums, 0);
    CHECK(grid.selection().kind == Kind::empty_slot); // it holds no clip to edit
    CHECK(grid.launch_selection());
    (void)renderer.render(64);
    CHECK(grid.slot(drums, 0).pending);
    CHECK(grid.slot(drums, 1).playing);
    CHECK_FALSE(grid.delete_selection());
    CHECK_FALSE(grid.duplicate_selection());

    grid.set_launch_quantization(LaunchQuantization::none());
    grid.stop(drums);
    (void)renderer.render(1000);
    CHECK_FALSE(grid.slot(kick, 0).pending);
    CHECK_FALSE(grid.slot(kick, 1).playing);
}

TEST_CASE("Tracks and Scenes are found again by id after the Grid changes", "[app][GRID-6][GRID-12]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    (void)grid.add_midi_track();
    (void)grid.add_audio_track();
    const auto bass = grid.track_id(1);
    const auto second = grid.scene_id(1);

    grid.move_track(1, 0);
    grid.move_scene(1, 3);
    CHECK(grid.track_position(bass) == 0);
    CHECK(grid.scene_position(second) == 3);

    grid.remove_track(0);
    grid.remove_scene(3);
    CHECK_FALSE(grid.track_position(bass));
    CHECK_FALSE(grid.scene_position(second));
    CHECK(grid.track_ids().size() == grid.track_count());
    CHECK(grid.scene_ids().size() == grid.scene_count());
    CHECK_THROWS_AS((void)grid.track_id(9), std::out_of_range);
}

TEST_CASE("A Return is added right of the tracks, and takes no clips",
          "[app][SEND-1][UI-30][GRID-6]")
{
    App app; // one Audio Track
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const std::string before = project_document(app.project);
    REQUIRE(grid.add_return() == 1);
    CHECK(grid.track_name(1) == "Return 1");
    CHECK(grid.is_return(1));
    CHECK_FALSE(grid.is_group(1));
    CHECK_FALSE(grid.is_return(0));
    CHECK(editor.history().undo_name() == "Add Return");
    (void)editor.undo();
    CHECK(project_document(app.project) == before);

    // The Returns stay the last, and each track added gives its own position.
    REQUIRE(grid.add_return() == 1);
    REQUIRE(grid.add_return("Echo") == 2);
    CHECK(grid.add_audio_track() == 1);
    CHECK(grid.add_midi_track() == 2);
    CHECK(grid.add_group() == 3);
    CHECK(grid.track_name(3) == "Group 1");
    CHECK(grid.track_name(4) == "Return 1");
    CHECK(grid.track_name(5) == "Echo");

    const auto sound = app.sources.write(
        "sound.wav", float_wav_file(48000, {std::vector<float>(100, 0.5f)}));
    CHECK_THAT(grid.import_file(4, 0, sound), ContainsSubstring("Return"));
    CHECK_FALSE(grid.create_midi_clip(4, 0).empty());
    REQUIRE(grid.import_file(0, 0, sound).empty());
    CHECK_THAT(grid.move_clip(0, 0, 4, 0), ContainsSubstring("Return"));
    CHECK_THAT(grid.copy_clip(0, 0, 4, 0), ContainsSubstring("Return"));
    CHECK_FALSE(grid.slot(4, 0).filled);
}

TEST_CASE("Returns move among themselves, and into no Group", "[app][SEND-1][GRP-2]")
{
    using evenflow::app::grid_layout::ColumnPart;
    using evenflow::app::grid_layout::ColumnPoint;
    Grouped rig; // Audio 1, Drums with what it holds, Bass
    GridModel& grid = rig.grid();
    const TrackId room = rig.app.project.add_return("Room");
    const TrackId echo = rig.app.project.add_return("Echo");
    const Outline tracks{"Audio 1", "Drums", ".Kick", ".Hats", "..Hat", "Bass"};
    const auto with = [&tracks](const std::vector<std::string>& returns) {
        Outline all = tracks;
        all.insert(all.end(), returns.begin(), returns.end());
        return all;
    };
    REQUIRE(rig.outline() == with({"Room", "Echo"}));

    SECTION("by a step")
    {
        CHECK_FALSE(grid.can_move_left(rig.at(room)));
        CHECK_FALSE(grid.can_move_right(rig.at(rig.bass)));
        CHECK(grid.can_move_right(rig.at(room)));
        CHECK_FALSE(grid.can_move_right(rig.at(echo)));
        CHECK(grid.move_track_right(rig.at(room)) == 7);
        CHECK(rig.outline() == with({"Echo", "Room"}));
        CHECK(grid.move_track_left(rig.at(room)) == 6);
        CHECK(rig.outline() == with({"Room", "Echo"}));
    }
    SECTION("by a drag")
    {
        const ColumnPoint point{rig.at(room), ColumnPart::left_edge};
        REQUIRE(grid.track_drop(rig.at(echo), point).has_value());
        CHECK(grid.track_drop(rig.at(echo), point)->position == 6);
        grid.drop_track(rig.at(echo), point);
        CHECK(rig.outline() == with({"Echo", "Room"}));
        grid.drop_track(rig.at(echo), std::nullopt);
        CHECK(rig.outline() == with({"Room", "Echo"}));
    }
    SECTION("not to a place among the tracks")
    {
        for (const TrackId on : {rig.audio, rig.drums, rig.kick, rig.bass}) {
            for (const auto part :
                 {ColumnPart::left_edge, ColumnPart::middle, ColumnPart::right_edge}) {
                const ColumnPoint point{rig.at(on), part};
                CHECK_FALSE(grid.track_drop(rig.at(echo), point).has_value());
                grid.drop_track(rig.at(echo), point);
            }
        }
        // Nor with a track that could go there.
        rig.select({echo, rig.audio});
        grid.drop_track(rig.at(rig.audio), ColumnPoint{rig.at(rig.kick), ColumnPart::middle});
        CHECK(rig.outline() == with({"Room", "Echo"}));
        CHECK_FALSE(rig.editor->history().can_undo());
    }
    SECTION("and a track dropped among them goes after the last track")
    {
        for (const auto& point :
             {std::optional(ColumnPoint{rig.at(echo), ColumnPart::right_edge}),
              std::optional<ColumnPoint>{}}) {
            CHECK(grid.track_drop(rig.at(rig.audio), point)->position == 6);
        }
        grid.drop_track(rig.at(rig.audio), ColumnPoint{rig.at(echo), ColumnPart::middle});
        CHECK(rig.outline()
              == Outline{"Drums", ".Kick", ".Hats", "..Hat", "Bass", "Audio 1", "Room", "Echo"});
    }
    SECTION("and are not grouped")
    {
        rig.select({rig.audio});
        CHECK(grid.can_group());
        rig.select({rig.audio, room});
        CHECK_FALSE(grid.can_group());
        CHECK_FALSE(grid.group_selection());
        CHECK_FALSE(rig.editor->history().can_undo());
        grid.clear_selection();
        CHECK_FALSE(grid.can_group());
    }
}

TEST_CASE("A new track is named with the first number not in use, and returns its position",
          "[app][GRID-6]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    CHECK(grid.add_audio_track() == 1);
    CHECK(grid.track_name(1) == "Audio 2");
    CHECK(grid.add_midi_track() == 2);
    CHECK(grid.track_name(2) == "MIDI 1");
    grid.remove_track(1);
    CHECK(grid.add_audio_track() == 2);
    CHECK(grid.track_name(2) == "Audio 2");
    CHECK(grid.add_midi_track("Keys") == 3);
    CHECK(grid.track_name(3) == "Keys");
    CHECK(grid.add_scene("Verse") == 4);
    CHECK(grid.duplicate_scene(4) == 5);
    CHECK(grid.duplicate_track(0) == 1);
    CHECK(grid.track_name(1) == "Audio 1 copy");
}

TEST_CASE("A Slot shows its clip's colour, or its track's", "[app][GRID-6][UI-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file = app.sources.write("kick.wav", float_wav_file(48000, {std::vector<float>(10, 0.5f)}));
    REQUIRE(grid.import_file(0, 0, file).empty());
    CHECK_FALSE(grid.slot(0, 0).colour);

    const evenflow::engine::Colour red{220, 60, 60};
    const evenflow::engine::Colour blue{70, 110, 210};
    grid.set_track_colour(0, red);
    CHECK(grid.track_colour(0) == red);
    CHECK(grid.slot(0, 0).colour == red);
    grid.set_clip_colour(0, 0, blue);
    CHECK(grid.slot(0, 0).colour == blue);
    grid.set_clip_colour(0, 0, std::nullopt);
    grid.set_scene_colour(1, blue);
    CHECK(grid.scene_colour(1) == blue);
    CHECK(grid.slot(0, 0).colour == red);
    CHECK_FALSE(evenflow::app::colour_choices().empty());
}

TEST_CASE("Selecting what is selected already counts as a selection", "[app][UI-4]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    grid.select_track(0);
    const auto before = grid.selections();
    const auto selected = grid.selection();
    grid.select_track(0);
    CHECK(grid.selection() == selected);
    CHECK(grid.selections() > before);
}

TEST_CASE("The selection follows its track, Scene or clip through edits and goes when it is deleted",
          "[app][GRID-6][UI-20]")
{
    using Kind = GridModel::Selection::Kind;
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    (void)grid.add_midi_track();
    CHECK(grid.selection().kind == Kind::none);

    grid.select_track(1);
    CHECK(grid.selection() == GridModel::Selection{Kind::track, 1, 0});
    grid.move_track(1, 0);
    CHECK(grid.selection() == GridModel::Selection{Kind::track, 0, 0});
    grid.select_scene(2);
    grid.move_scene(2, 0);
    CHECK(grid.selection() == GridModel::Selection{Kind::scene, 0, 0});

    grid.select_slot(0, 1);
    CHECK(grid.selection().kind == Kind::empty_slot);
    CHECK_FALSE(grid.delete_selection());
    CHECK_FALSE(grid.launch_selection());
    CHECK_FALSE(grid.duplicate_selection());

    REQUIRE(grid.create_midi_clip(0, 1).empty());
    CHECK(grid.selection() == GridModel::Selection{Kind::clip, 0, 1});
    grid.remove_scene(0);
    CHECK(grid.selection() == GridModel::Selection{Kind::clip, 0, 0});
    grid.remove_track(0);
    CHECK(grid.selection().kind == Kind::none);
    grid.select_track(0);
    grid.clear_selection();
    CHECK(grid.selection().kind == Kind::none);
}

TEST_CASE("Delete, duplicate and launch act on the selection", "[app][GRID-6][UI-20]")
{
    using Kind = GridModel::Selection::Kind;
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(4800, 0.5f)}));
    REQUIRE(grid.import_file(0, 0, file).empty());
    OfflineRenderer renderer(app.engine, stereo);

    // A clip: launch it, copy it into the Slot below, delete the copy.
    grid.select_slot(0, 0);
    CHECK(grid.launch_selection());
    (void)renderer.render(480);
    CHECK(grid.slot(0, 0).playing);
    CHECK(grid.duplicate_selection());
    CHECK(grid.selection() == GridModel::Selection{Kind::clip, 0, 1});
    CHECK(grid.slot(0, 1).filled);
    CHECK(grid.delete_selection());
    CHECK_FALSE(grid.slot(0, 1).filled);
    CHECK(grid.selection().kind == Kind::empty_slot);
    // No empty Slot below the last one filled up.
    grid.select_slot(0, 0);
    for (std::size_t scene = 1; scene < grid.scene_count(); ++scene) {
        REQUIRE(grid.duplicate_clip(0, 0) == scene);
    }
    CHECK_FALSE(grid.duplicate_selection());
    CHECK_FALSE(grid.duplicate_clip(0, 0));

    // A Scene: launches its row, and duplicates with its clips.
    grid.select_scene(2);
    CHECK(grid.launch_selection());
    CHECK(grid.duplicate_selection());
    CHECK(grid.scene_count() == 5);
    CHECK(grid.selection() == GridModel::Selection{Kind::scene, 0, 3});
    CHECK(grid.delete_selection());
    CHECK(grid.scene_count() == 4);
    CHECK(grid.selection().kind == Kind::none);

    // A track.
    grid.select_track(0);
    CHECK(grid.duplicate_selection());
    CHECK(grid.track_count() == 2);
    CHECK(grid.selection() == GridModel::Selection{Kind::track, 1, 0});
    CHECK(grid.delete_selection());
    CHECK(grid.delete_selection() == false);
    CHECK(grid.track_count() == 1);
    CHECK_FALSE(grid.launch_selection());
}

namespace {
// Two MIDI Tracks beside the Audio Track, with clips "a" at the top of the first and "b" in its
// third Slot, and "c" in the second Slot of the other.
struct Several {
    App app;
    ProjectEditor editor{app.project, app.engine};
    GridModel grid{editor, app.engine};
    using Places = std::vector<GridModel::SlotPlace>;

    Several()
    {
        (void)grid.add_midi_track();
        (void)grid.add_midi_track();
        put(1, 0, "a");
        put(1, 2, "b");
        put(2, 1, "c");
    }
    void put(std::size_t track, std::size_t scene, const std::string& name)
    {
        REQUIRE(grid.create_midi_clip(track, scene).empty());
        grid.rename_clip(track, scene, name);
    }
    // The names in the Slots of a track, with - for an empty one.
    [[nodiscard]] std::string names(std::size_t track) const
    {
        std::string all;
        for (std::size_t scene = 0; scene < grid.scene_count(); ++scene) {
            const auto slot = grid.slot(track, scene);
            all += slot.filled ? slot.name : "-";
        }
        return all;
    }
    void undo() { REQUIRE(editor.undo()); }
};
} // namespace

TEST_CASE("Several clips of the Grid are selected one by one, or from one to another",
          "[app][UI-173]")
{
    using Kind = GridModel::Selection::Kind;
    using Places = Several::Places;
    Several rig;
    GridModel& grid = rig.grid;
    grid.select_slot(1, 0);
    CHECK(grid.selected_slots() == Places{{1, 0}});
    grid.toggle_slot(2, 1);
    CHECK(grid.selected_slots() == Places{{1, 0}, {2, 1}});
    CHECK(grid.selection() == GridModel::Selection{Kind::clip, 2, 1}); // the one that is shown
    CHECK(grid.selected_clip_ids().size() == 2);
    grid.toggle_slot(2, 1);
    CHECK(grid.selection() == GridModel::Selection{Kind::clip, 1, 0});
    grid.toggle_slot(1, 0);
    CHECK(grid.selection().kind == Kind::none);

    // The clips between, whichever corner it starts from, and not the empty Slots.
    grid.select_slot(1, 2);
    grid.select_slots_to(2, 0);
    CHECK(grid.selected_slots() == Places{{1, 0}, {1, 2}, {2, 1}});
    CHECK(grid.selection() == GridModel::Selection{Kind::clip, 1, 2});
    CHECK_FALSE(grid.is_slot_selected(2, 0));
    CHECK(grid.slots_end() == GridModel::SlotPlace{2, 0});
    grid.select_slots_to(1, 1);
    CHECK(grid.selected_slots() == Places{{1, 2}});

    // A press on one of them keeps the others, and on another does not.
    CHECK(grid.select_all_clips());
    CHECK(grid.selected_slots().size() == 3);
    grid.pick_slot(2, 1);
    CHECK(grid.selected_slots().size() == 3);
    CHECK(grid.selection() == GridModel::Selection{Kind::clip, 2, 1});
    grid.pick_slot(2, 3);
    CHECK(grid.selected_slots().empty());
    CHECK(grid.selection() == GridModel::Selection{Kind::empty_slot, 2, 3});

    // What goes from the Grid goes from those selected.
    (void)grid.select_all_clips();
    grid.remove_clip(1, 0);
    CHECK(grid.selected_slots() == Places{{1, 2}, {2, 1}});
}

TEST_CASE("Several selected clips are changed in one step", "[app][UI-173][PRJ-30]")
{
    using Places = Several::Places;
    Several rig;
    GridModel& grid = rig.grid;
    (void)grid.select_all_clips();
    const std::string before = project_document(rig.app.project);

    SECTION("deleted")
    {
        CHECK(grid.delete_selection());
        CHECK(rig.names(1) == "----");
        CHECK(rig.names(2) == "----");
    }
    SECTION("duplicated, each below itself")
    {
        CHECK(grid.duplicate_selection());
        CHECK(rig.names(1) == "aabb");
        CHECK(rig.names(2) == "-cc-");
        CHECK(grid.selected_slots() == Places{{1, 1}, {1, 3}, {2, 2}});
    }
    SECTION("coloured")
    {
        grid.set_selected_colour(evenflow::engine::Colour{1, 2, 3});
        CHECK(grid.slot(1, 2).colour == evenflow::engine::Colour{1, 2, 3});
        CHECK(grid.slot(2, 1).colour == evenflow::engine::Colour{1, 2, 3});
    }
    SECTION("launched otherwise")
    {
        grid.set_selected_launch_mode(evenflow::engine::LaunchMode::toggle);
        CHECK(grid.slot(1, 0).launch_mode == evenflow::engine::LaunchMode::toggle);
        CHECK(grid.slot(2, 1).launch_mode == evenflow::engine::LaunchMode::toggle);
    }
    SECTION("moved, also where one of them was")
    {
        rig.put(1, 1, "d");
        grid.select_slot(1, 0);
        grid.toggle_slot(1, 1);
        CHECK(grid.carry_slots({1, 1}, {1, 2}, false).empty());
        CHECK(rig.names(1) == "-ad-");
        CHECK(grid.selected_slots() == Places{{1, 1}, {1, 2}});
        CHECK(grid.carry_slots({1, 1}, {1, 0}, false).empty());
        CHECK(rig.names(1) == "ad--");
        rig.undo();
        rig.undo();
        rig.undo(); // the name of "d"
    }
    SECTION("copied beside themselves")
    {
        grid.select_slot(1, 0);
        grid.toggle_slot(1, 2);
        CHECK(grid.carry_slots({1, 2}, {2, 3}, true).empty());
        CHECK(rig.names(1) == "a-b-");
        CHECK(rig.names(2) == "-a-b");
    }
    rig.undo();
    CHECK(project_document(rig.app.project) == before);
}

TEST_CASE("Clips that do not all fit somewhere stay where they are", "[app][UI-173]")
{
    Several rig;
    GridModel& grid = rig.grid;
    (void)grid.select_all_clips();
    const std::string before = project_document(rig.app.project);
    CHECK_THAT(grid.carry_slots({1, 0}, {0, 0}, false), ContainsSubstring("Audio Track"));
    CHECK_THAT(grid.carry_slots({1, 0}, {2, 0}, false), ContainsSubstring("no Slot"));
    CHECK_THAT(grid.carry_slots({1, 0}, {1, 2}, false), ContainsSubstring("no Slot"));
    CHECK(project_document(rig.app.project) == before);
    // With one that has no empty Slot below it, none is duplicated.
    rig.put(1, 3, "e");
    (void)grid.select_all_clips();
    CHECK_FALSE(grid.duplicate_selection());
}

TEST_CASE("Several clips are copied as far apart as they are", "[app][UI-173][TED-19]")
{
    Several rig;
    GridModel& grid = rig.grid;
    (void)grid.select_all_clips();
    const auto copied = grid.copied_slots();
    REQUIRE(copied.rows.size() == 2);
    CHECK(copied.count() == 3);
    // On the Timeline the Scenes follow one another: a, then c, then b, each a bar long.
    const Tick bar = 4 * ticks_per_quarter_note;
    CHECK(copied.rows[0].clips[0].position == 0);
    CHECK(copied.rows[1].clips[0].position == bar);
    CHECK(copied.rows[0].clips[1].position == 2 * bar);

    grid.select_slot(1, 2);
    CHECK(grid.paste_clips(copied).empty());
    CHECK(rig.names(1) == "a-a-b"); // with a Scene more
    CHECK(rig.names(2) == "-c-c-");
    CHECK(grid.selected_slots().size() == 3);
}

TEST_CASE("Several selected tracks get a colour in one step", "[app][GRP-2][PRJ-30]")
{
    Several rig;
    rig.grid.select_track(1);
    rig.grid.toggle_track(2);
    rig.grid.set_selected_colour(evenflow::engine::Colour{1, 2, 3});
    CHECK(rig.grid.track_colour(1) == evenflow::engine::Colour{1, 2, 3});
    CHECK(rig.grid.track_colour(2) == evenflow::engine::Colour{1, 2, 3});
    rig.undo();
    CHECK_FALSE(rig.grid.track_colour(1));
}

TEST_CASE("The last track and the last Scene can be deleted and added again", "[app][GRID-6]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    OfflineRenderer renderer(app.engine, stereo);
    grid.remove_track(0);
    for (std::size_t scene = grid.scene_count(); scene > 0; --scene) {
        grid.remove_scene(scene - 1);
    }
    (void)renderer.render(64);
    CHECK(grid.track_count() == 0);
    CHECK(grid.scene_count() == 0);
    CHECK(grid.add_midi_track() == 0);
    CHECK(grid.add_scene() == 0);
    grid.launch_scene(0);
    (void)renderer.render(64);
    CHECK(grid.scene_label(0) == "1");
}

TEST_CASE("A clip imported into the Grid starts in the default Stretch mode",
          "[app][AUD-30][AUD-31]")
{
    using evenflow::engine::StretchMode;
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("loop.wav", float_wav_file(48000, {std::vector<float>(96000, 0.5f)}));

    // Smooth unless the setting says otherwise.
    CHECK(grid.default_stretch_mode() == StretchMode::high_quality);
    REQUIRE(grid.import_file(0, 0, file).empty());
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->stretch_mode == StretchMode::high_quality);

    grid.set_default_stretch_mode(StretchMode::repitch);
    REQUIRE(grid.import_file(0, 1, file).empty());
    CHECK(app.project.tracks()[0].slots[1].clip.audio()->stretch_mode == StretchMode::repitch);
    // Clips already there keep theirs.
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->stretch_mode == StretchMode::high_quality);

    grid.set_default_stretch_mode(StretchMode::high_quality);
    REQUIRE(grid.import_file(0, 2, file).empty());
    CHECK(app.project.tracks()[0].slots[2].clip.audio()->stretch_mode == StretchMode::high_quality);
}

TEST_CASE("Files are copied into the Project, or referenced in place when chosen",
          "[app][AUD-2][PRJ-4]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("loop.wav", float_wav_file(48000, {std::vector<float>(100, 0.5f)}));

    CHECK_FALSE(grid.reference_media_in_place());
    REQUIRE(grid.import_file(0, 0, file).empty());
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->file.is_relative());

    grid.set_reference_media_in_place(true);
    REQUIRE(grid.import_file(0, 1, file).empty());
    CHECK(app.project.tracks()[0].slots[1].clip.audio()->file.is_absolute());
}

TEST_CASE("Collect copies referenced files in as one undoable step, and says so when there is "
          "nothing to do",
          "[app][PRJ-12][PRJ-30]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    evenflow::app::UndoHistory& history = editor.history();
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("loop.wav", float_wav_file(48000, {std::vector<float>(100, 0.5f)}));
    grid.set_reference_media_in_place(true);
    REQUIRE(grid.import_file(0, 0, file).empty());

    std::size_t collected = 0;
    CHECK(grid.collect_media(&collected).empty());
    CHECK(collected == 1);
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->file.is_relative());
    CHECK(history.undo_name() == "Collect Media");

    REQUIRE(history.undo());
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->file.is_absolute());
    REQUIRE(history.redo());
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->file.is_relative());

    // Nothing left to collect: no step.
    CHECK(grid.collect_media(&collected).empty());
    CHECK(collected == 0);
    CHECK(history.undo_name() == "Collect Media");
    CHECK(history.undo());
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->file.is_absolute());
}

TEST_CASE("Collect that fails gives a message and changes nothing", "[app][PRJ-12]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto file =
        app.sources.write("loop.wav", float_wav_file(48000, {std::vector<float>(100, 0.5f)}));
    grid.set_reference_media_in_place(true);
    REQUIRE(grid.import_file(0, 0, file).empty());
    evenflow::test::finish_tasks(*app.worker);
    std::filesystem::remove(file);

    CHECK_FALSE(grid.collect_media().empty());
    CHECK(app.project.tracks()[0].slots[0].clip.audio()->file.is_absolute());
}

TEST_CASE("Launching the selected Scene selects the next, if the user wants that",
          "[app][GRID-43]")
{
    using Kind = GridModel::Selection::Kind;
    Grouped rig;
    GridModel& grid = rig.grid();
    REQUIRE(grid.scene_count() >= 3);
    grid.select_scene(0);
    grid.launch_scene(0);
    CHECK(grid.selection().scene == 0);
    grid.set_selects_next_scene(true);
    CHECK(grid.launch_selection());
    CHECK(grid.selection().kind == Kind::scene);
    CHECK(grid.selection().scene == 1);
    // Not for one that is not selected, nor after the last.
    grid.launch_scene(0);
    CHECK(grid.selection().scene == 1);
    grid.select_scene(grid.scene_count() - 1);
    CHECK(grid.launch_selection());
    CHECK(grid.selection().scene == grid.scene_count() - 1);
}

TEST_CASE("A Slot's stop mark is taken away and undone", "[app][GRID-40][PRJ-30]")
{
    Grouped rig;
    GridModel& grid = rig.grid();
    const std::size_t kick = rig.at(rig.kick);
    CHECK(grid.slot(kick, 0).stop_mark);
    CHECK_FALSE(grid.slot(rig.at(rig.drums), 0).stop_mark); // a Group has none of its own
    grid.set_stop_mark(kick, 0, false);
    CHECK_FALSE(grid.slot(kick, 0).stop_mark);
    CHECK(grid.slot(kick, 1).stop_mark);
    // An edit after it, whose undo leaves it as it is.
    grid.rename_scene(1, "Verse");
    REQUIRE(rig.editor->undo());
    CHECK_FALSE(grid.slot(kick, 0).stop_mark);
    CHECK(grid.slot(kick, 1).stop_mark);
    REQUIRE(rig.editor->undo());
    CHECK(grid.slot(kick, 0).stop_mark);
}

TEST_CASE("The clips playing are captured into a Scene that plays them again",
          "[app][GRID-44][PRJ-30][RT-2]")
{
    Grouped rig;
    GridModel& grid = rig.grid();
    // The same ramp twice; the second is what is heard once the first has stopped.
    std::vector<float> ramp(480'000);
    for (std::size_t n = 0; n < ramp.size(); ++n) {
        ramp[n] = static_cast<float>(n) / 1'000'000.0f;
    }
    const auto file = rig.app.sources.write("ramp.wav", float_wav_file(48000, {ramp}));
    const std::size_t kick = rig.at(rig.kick);
    const std::size_t hat = rig.at(rig.hat);
    const std::size_t bass = rig.at(rig.bass);
    REQUIRE(grid.import_file(kick, 2, file).empty());
    REQUIRE(grid.create_midi_clip(hat, 0).empty());
    REQUIRE(grid.create_midi_clip(bass, 1).empty());
    const std::size_t scenes = grid.scene_count();
    CHECK_FALSE(grid.any_clip_plays());
    CHECK_FALSE(grid.capture_playing_clips().has_value());

    OfflineRenderer renderer(rig.app.engine, stereo);
    grid.launch(kick, 2);
    grid.launch(hat, 0);
    (void)renderer.render(4'800);
    REQUIRE(grid.any_clip_plays());
    grid.select_scene(0);
    REQUIRE(grid.capture_playing_clips() == 1);
    CHECK(grid.scene_count() == scenes + 1);
    CHECK(grid.slot(kick, 1).filled);
    CHECK(grid.slot(kick, 1).name == grid.slot(kick, 3).name);
    CHECK(grid.slot(hat, 1).filled);
    CHECK_FALSE(grid.slot(bass, 1).filled); // it was not playing
    CHECK(grid.slot(bass, 1).stop_mark);
    // What plays plays on, without a step in the sound.
    const auto heard = renderer.render(4'800)[0];
    CHECK(grid.slot(kick, 3).playing);
    CHECK(grid.slot(hat, 0).playing);
    bool smooth = heard[0] > 0.0f;
    for (std::size_t n = 1; n < heard.size(); ++n) {
        const float step = heard[n] - heard[n - 1];
        smooth = smooth && step >= 0.0f && step < 2.0e-6f;
    }
    CHECK(smooth);

    grid.launch_scene(1);
    (void)renderer.render(4'800);
    CHECK(grid.slot(kick, 1).playing);
    CHECK(grid.slot(hat, 1).playing);

    (void)rig.editor->undo();
    CHECK(grid.scene_count() == scenes);
    CHECK_FALSE(grid.slot(kick, 1).filled);
    CHECK(grid.slot(kick, 2).filled);
}

TEST_CASE("Capture takes the clips of the Grid, and leaves tracks with the Timeline to it",
          "[app][GRID-70]")
{
    Grouped rig;
    GridModel& grid = rig.grid();
    const std::size_t kick = rig.at(rig.kick);
    const std::size_t hat = rig.at(rig.hat);
    const std::size_t bass = rig.at(rig.bass);
    REQUIRE(grid.create_midi_clip(hat, 0).empty());
    REQUIRE(grid.create_midi_clip(bass, 0).empty());
    evenflow::engine::Project& project = rig.app.project;
    (void)copy_to_timeline(project, project.tracks()[bass].slots[0].clip.midi()->id, rig.bass, 0);
    rig.app.engine.update(project);
    OfflineRenderer renderer(rig.app.engine, stereo);
    REQUIRE(rig.app.engine.transport().play());
    (void)renderer.render(4'800);
    // The Timeline's clip alone is nothing to capture.
    CHECK_FALSE(grid.any_clip_plays());
    CHECK_FALSE(grid.capture_playing_clips().has_value());
    grid.launch(hat, 0);
    (void)renderer.render(200'000);
    grid.select_scene(0);
    REQUIRE(grid.capture_playing_clips() == 1);
    CHECK(grid.slot(hat, 1).filled);
    CHECK_FALSE(grid.slot(bass, 1).filled);
    CHECK_FALSE(grid.slot(bass, 1).stop_mark);
    CHECK(grid.slot(kick, 1).stop_mark); // nothing on its Timeline
}

TEST_CASE("A Scene that starts gives the Project its tempo, without an undo step",
          "[app][GRID-45][GRID-46][PRJ-30]")
{
    Grouped rig;
    GridModel& grid = rig.grid();
    const std::size_t hat = rig.at(rig.hat);
    REQUIRE(grid.create_midi_clip(hat, 1).empty());
    CHECK(grid.scene_time_label(1).empty());
    grid.set_scene_tempo(1, evenflow::engine::Tempo::from_hundredths_of_bpm(9'050));
    grid.set_scene_time_signature(1, evenflow::engine::TimeSignature{3, 4});
    CHECK(grid.scene_time_label(1) == "90.5 BPM, 3/4");
    const std::size_t steps = rig.editor->history().size();

    OfflineRenderer renderer(rig.app.engine, stereo);
    grid.launch_scene(1);
    (void)renderer.render(4'800);
    rig.editor->poll();
    CHECK(grid.project_tempo().bpm() == 90.5);
    CHECK(grid.project_time_signature() == evenflow::engine::TimeSignature{3, 4});
    CHECK(rig.editor->history().size() == steps);

    // Undoing an edit from before leaves them, and what plays too.
    REQUIRE(rig.editor->undo());
    (void)renderer.render(4'800);
    CHECK(grid.scene_time_label(1) == "90.5 BPM");
    CHECK(grid.project_tempo().bpm() == 90.5);
    CHECK(rig.app.engine.transport().state().tempo.bpm() == 90.5);
    CHECK(rig.app.engine.transport().state().meter.signature.numerator == 3);
}

TEST_CASE("What happens next is told, with how long that is", "[app][UI-70][UI-74]")
{
    App app;
    const TrackId second = app.project.add_midi_track("Bass");
    const TrackId third = app.project.add_midi_track("Keys");
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const std::size_t bass = grid.track_position(second).value();
    const std::size_t keys = grid.track_position(third).value();
    for (const std::size_t track : {bass, keys}) {
        for (const std::size_t scene : {0U, 1U}) {
            REQUIRE(grid.create_midi_clip(track, scene).empty());
        }
    }
    grid.rename_clip(bass, 1, "Walk");
    grid.rename_clip(keys, 1, "Stabs");
    CHECK_FALSE(grid.next_change().has_value());

    OfflineRenderer renderer(app.engine, stereo);
    grid.launch_scene(0);
    (void)renderer.render(24'000); // a beat
    CHECK_FALSE(grid.next_change().has_value());
    CHECK(grid.slot(bass, 0).pending_left.empty());

    // The soonest counts, and how many come with it.
    grid.set_launch_quantization({.grid = QuantizationGrid::two_bars});
    grid.launch(keys, 1);
    (void)renderer.render(24'000);
    CHECK(grid.slot(keys, 1).pending_left == "1.2.0");
    auto next = grid.next_change();
    REQUIRE(next.has_value());
    CHECK(next->track == keys);
    CHECK(next->what == "Stabs");
    CHECK(next->left == "1.2.0");
    CHECK(next->others == 0);

    grid.set_launch_quantization({.grid = QuantizationGrid::one_bar});
    grid.launch(bass, 1);
    (void)renderer.render(6'000);
    next = grid.next_change();
    REQUIRE(next.has_value());
    CHECK(next->track == bass);
    CHECK(next->what == "Walk");
    CHECK(next->left == "0.1.3");
    grid.stop(keys);
    (void)renderer.render(6'000);
    next = grid.next_change();
    REQUIRE(next.has_value());
    CHECK(next->track == bass);
    CHECK(next->others == 1);
    CHECK(grid.slot(keys, 0).stop_left == "0.1.2");
    CHECK(grid.slot(keys, 1).pending_left.empty());

    grid.cancel_launches();
    (void)renderer.render(64);
    CHECK_FALSE(grid.next_change().has_value());

    // One that is switched off says so.
    CHECK(grid.slot(bass, 0).active);
    app.project.set_clip_active(app.project.clip_at(second, 0), false);
    CHECK_FALSE(grid.slot(bass, 0).active);
}

TEST_CASE("What plays and what comes is told for the next change and for each Next Action",
          "[app][UI-101][NEXT-7]")
{
    namespace engine = evenflow::engine;
    App app;
    const TrackId id = app.project.add_midi_track("Bass");
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const std::size_t bass = grid.track_position(id).value();
    for (const std::size_t scene : {0U, 1U}) {
        REQUIRE(grid.create_midi_clip(bass, scene).empty());
    }
    grid.rename_clip(bass, 0, "Root");
    grid.rename_clip(bass, 1, "Walk");
    const auto set = [&](engine::NextAction action) {
        app.project.set_clip_next_action(app.project.clip_at(id, 0), action);
        app.engine.update(app.project);
    };
    grid.set_launch_quantization(engine::LaunchQuantization::none());
    set({.on = true, .a = {.what = engine::NextChoice::next}, .fixed = true, .times = 1,
         .length = 8 * 4 * engine::ticks_per_quarter_note});
    CHECK_FALSE(grid.waiting_action(bass).has_value());
    CHECK_FALSE(grid.waiting_action(99).has_value());

    OfflineRenderer renderer(app.engine, stereo);
    grid.launch(bass, 0);
    (void)renderer.render(24'000); // a beat
    auto waiting = grid.waiting_action(bass);
    REQUIRE(waiting.has_value());
    CHECK(waiting->coming == "Walk");
    CHECK(waiting->left == "7.3.0");
    auto next = grid.next_change();
    REQUIRE(next.has_value());
    CHECK(next->playing == "Root");
    CHECK(next->coming == "Walk");

    // By chance until it is told, in the last bar.
    set({.on = true, .a = {.what = engine::NextChoice::any}, .fixed = true, .times = 1,
         .length = 8 * 4 * engine::ticks_per_quarter_note});
    (void)renderer.render(24'000);
    REQUIRE(grid.waiting_action(bass).has_value());
    CHECK(grid.waiting_action(bass)->coming == "By chance");
    (void)renderer.render(28 * 24'000 + 6'000); // into it
    waiting = grid.waiting_action(bass);
    REQUIRE(waiting.has_value());
    CHECK((waiting->coming == "Root" || waiting->coming == "Walk"));

    // With all of them off there is none.
    grid.set_next_actions(false);
    CHECK_FALSE(grid.waiting_action(bass).has_value());
}

TEST_CASE("A track says whether it is with the Grid, and goes back to the Timeline",
          "[app][UI-123][GRID-63]")
{
    App app;
    const TrackId bass_id = app.project.add_midi_track("Bass");
    const TrackId keys_id = app.project.add_midi_track("Keys");
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    constexpr Tick bar = 4 * ticks_per_quarter_note;
    CHECK_FALSE(grid.uses_timeline());
    const ClipId phrase = app.project.create_midi_clip(bass_id, 0).id;
    app.project.set_midi_clip_length(phrase, 8 * bar);
    app.project.set_clip_name(phrase, "Root");
    const ClipId placed = copy_to_timeline(app.project, phrase, bass_id, 0);
    app.project.set_clip_name(placed, "Song root");
    (void)app.project.create_midi_clip(keys_id, 0);
    (void)app.project.group_tracks({bass_id, keys_id}, "All");
    app.engine.update(app.project);
    grid.set_launch_quantization({.grid = QuantizationGrid::one_bar});
    const std::size_t group = grid.track_position(bass_id).value() - 1;
    const std::size_t bass = grid.track_position(bass_id).value();
    const std::size_t keys = grid.track_position(keys_id).value();
    OfflineRenderer renderer(app.engine, stereo);

    REQUIRE(app.engine.transport().play());
    (void)renderer.render(24'000); // a beat
    CHECK(grid.uses_timeline());
    CHECK(grid.side(bass) == GridModel::Side{.on_timeline = true, .plays = "Song root"});
    CHECK(grid.side(keys) == GridModel::Side{});
    CHECK_FALSE(grid.any_can_go_back());

    // A launch waits, and then takes the track along. One without a Timeline has nowhere to go.
    grid.launch(bass, 0);
    grid.launch(keys, 0);
    (void)renderer.render(24'000);
    CHECK_FALSE(grid.side(bass).with_grid);
    (void)renderer.render(72'000);
    CHECK(grid.side(bass).can_go_back());
    CHECK(grid.side(bass).plays == "Root");
    CHECK(grid.side(keys).with_grid);
    CHECK_FALSE(grid.side(keys).can_go_back());
    CHECK(grid.side(group).can_go_back());
    CHECK(grid.any_can_go_back());

    grid.back_to_timeline(bass);
    (void)renderer.render(24'000);
    REQUIRE(grid.side(bass).back_left.has_value());
    CHECK(*grid.side(bass).back_left == "0.2.0");
    CHECK(grid.side(group).back_left == grid.side(bass).back_left);
    CHECK(grid.track_waits(bass));
    CHECK(grid.side(bass).with_grid);
    (void)renderer.render(72'000);
    CHECK(grid.side(bass) == GridModel::Side{.on_timeline = true, .plays = "Song root"});
    CHECK_FALSE(grid.any_can_go_back());

    // Stopped, all go at once.
    grid.stop_all();
    (void)renderer.render(120'000);
    CHECK(grid.side(bass).can_go_back());
    REQUIRE(app.engine.transport().stop());
    (void)renderer.render(4'800);
    grid.all_back_to_timeline();
    (void)renderer.render(4'800);
    CHECK_FALSE(grid.side(bass).with_grid);
}

TEST_CASE("The next change counts clips that start on the Timeline, and tracks that go back",
          "[app][UI-128]")
{
    App app;
    const TrackId bass_id = app.project.add_midi_track("Bass");
    const TrackId keys_id = app.project.add_midi_track("Keys");
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    constexpr Tick bar = 4 * ticks_per_quarter_note;
    const ClipId phrase = app.project.create_midi_clip(bass_id, 0).id;
    app.project.set_midi_clip_length(phrase, bar);
    app.project.set_clip_name(phrase, "Root");
    (void)copy_to_timeline(app.project, phrase, bass_id, 0);
    const ClipId off = copy_to_timeline(app.project, phrase, bass_id, bar);
    app.project.set_clip_active(off, false);
    const ClipId later = copy_to_timeline(app.project, phrase, bass_id, 2 * bar);
    app.project.set_clip_name(later, "Walk");
    const ClipId stabs = app.project.create_midi_clip(keys_id, 0).id;
    app.project.set_clip_name(copy_to_timeline(app.project, stabs, keys_id, 2 * bar), "Stabs");
    app.engine.update(app.project);
    grid.set_launch_quantization({.grid = QuantizationGrid::one_bar});
    const std::size_t bass = grid.track_position(bass_id).value();
    OfflineRenderer renderer(app.engine, stereo);
    (void)renderer.render(4'800);
    CHECK_FALSE(grid.next_change().has_value()); // it does not play

    REQUIRE(app.engine.transport().play());
    (void)renderer.render(24'000);
    auto next = grid.next_change();
    REQUIRE(next.has_value());
    CHECK(next->track == bass);
    CHECK(next->what == "Walk");
    CHECK(next->left == "1.3.0");
    CHECK(next->others == 1);
    CHECK(next->playing == "Root");

    // A cut in what plays is no change.
    REQUIRE(app.project.split_clip(app.project.track(bass_id).timeline.front().id(), bar / 2));
    app.engine.update(app.project);
    (void)renderer.render(480);
    CHECK(grid.next_change()->what == "Walk");

    // Round the loop the first is next again.
    app.project.set_loop_range({0, bar});
    app.project.set_loops(true);
    app.engine.update(app.project);
    (void)renderer.render(24'000);
    next = grid.next_change();
    REQUIRE(next.has_value());
    CHECK(next->what == "Root");
    CHECK(next->left == "0.2.0");

    grid.stop(bass);
    (void)renderer.render(72'000);
    CHECK_FALSE(grid.next_change().has_value());
    grid.back_to_timeline(bass);
    (void)renderer.render(24'000);
    next = grid.next_change();
    REQUIRE(next.has_value());
    CHECK(next->what == "Back to Timeline");
}

TEST_CASE("A clip that leaves automation behind on its way to another track says so",
          "[app][CLA-6]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    grid.add_midi_track("Notes");
    grid.add_midi_track("Others");
    const TrackId notes = app.project.tracks()[1].id;
    const ClipId clip = app.project.create_midi_clip(notes, 0).id;
    app.project.set_clip_automation(clip, evenflow::engine::TrackPanDestination{notes},
                                    {{.tick = 0, .value = 0.5}});
    CHECK(grid.copy_clip(1, 0, 2, 0).empty());
    CHECK(grid.take_remark().empty());
    const auto level =
        app.project.add_device(notes, evenflow::engine::CvLevelDevice{.output = "Mod"});
    app.project.set_clip_automation(clip, evenflow::engine::CvLevelDestination{level},
                                    {{.tick = 0, .value = 1.0}});
    CHECK(grid.copy_clip(1, 0, 1, 1).empty());
    CHECK(grid.take_remark().empty());
    CHECK(grid.copy_clip(1, 0, 2, 0).empty());
    CHECK_THAT(grid.take_remark(), ContainsSubstring("stayed behind"));
    CHECK(grid.take_remark().empty());
    CHECK_THAT(grid.put_clips(grid.copied(1, 0), 2, 1), ContainsSubstring("stayed behind"));
    CHECK(grid.move_clip(1, 0, 2, 2).empty());
    CHECK_THAT(grid.take_remark(), ContainsSubstring("stayed behind"));
    CHECK(app.project.clip_automation(clip).size() == 1);
}

TEST_CASE("The next and the previous Scene are selected, up to the ends", "[app][MAP-9]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    using Kind = GridModel::Selection::Kind;
    grid.select_next_scene();
    CHECK(grid.selection() == GridModel::Selection{.kind = Kind::scene, .scene = 0});
    grid.select_next_scene();
    CHECK(grid.selection().scene == 1);
    grid.select_slot(0, 3);
    grid.select_next_scene(true);
    CHECK(grid.selection() == GridModel::Selection{.kind = Kind::scene, .scene = 2});
    grid.select_scene(grid.scene_count() - 1);
    grid.select_next_scene();
    CHECK(grid.selection().scene == grid.scene_count() - 1);
    grid.select_scene(0);
    grid.select_next_scene(true);
    CHECK(grid.selection().scene == 0);
}

TEST_CASE("What pads leave to the window is done as with the mouse", "[app][GRID-80][GRID-43]")
{
    namespace engine = evenflow::engine;
    App app;
    const engine::TrackId track = app.project.tracks()[0].id;
    app.project.add_pad_mapping({.port = "Pads",
                                 .control = {.kind = engine::ControlKind::note, .number = 48},
                                 .last = 51,
                                 .scene = app.project.scenes()[0].id,
                                 .down = 4});
    app.project.add_pad_mapping({.port = "Pads",
                                 .control = {.kind = engine::ControlKind::note, .number = 36},
                                 .last = 36,
                                 .track = track});
    engine::DeviceConnections connections = app.engine.connections();
    connections.midi_inputs = {{.name = "Pads", .remote = true}};
    app.engine.connect(std::move(connections));
    const auto file = app.sources.write("tone.wav", float_wav_file(48'000, {std::vector<float>(96'000, 0.5F)}));
    const engine::ClipId clip = app.project.import_audio_clip(track, 2, file).id;
    app.engine.update(app.project);
    engine::LoopbackDevice device(app.engine, {.sample_rate = 48'000.0,
                                               .max_block_frames = 256,
                                               .output_channels = 2,
                                               .midi_input_ports = 1});
    device.step(1'024);
    ProjectEditor editor(app.project, app.engine);
    GridModel grid(editor, app.engine);
    const auto press = [&](std::uint8_t pad) {
        device.send_midi(0, device.frames_run(), engine::MidiMessage::note_on(0, pad, 100));
        device.send_midi(0, device.frames_run() + 100, engine::MidiMessage::note_off(0, pad));
        device.step(1'024);
        grid.follow_pads();
        device.step(1'024);
    };
    // The block goes from the selected Scene.
    grid.select_scene(2);
    grid.follow_pads();
    press(36);
    CHECK(app.engine.playback(track).clip == clip);
    // An empty Slot stops the track, unless its stop mark is off.
    grid.select_scene(1);
    grid.follow_pads();
    app.project.set_stop_mark(track, 1, false);
    press(36);
    CHECK(app.engine.playback(track).clip == clip);
    app.project.set_stop_mark(track, 1, true);
    press(36);
    CHECK_FALSE(app.engine.playback(track).clip);
    // A Scene that is launched while it is selected hands on to the next, if it is to.
    grid.set_selects_next_scene(true);
    press(49);
    CHECK(grid.selection()
          == GridModel::Selection{.kind = GridModel::Selection::Kind::scene, .scene = 2});
    press(48);
    CHECK(grid.selection().scene == 2);
    device.stop();
}

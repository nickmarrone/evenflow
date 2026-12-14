// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/midi_bytes.hpp"
#include "../engine/unity_level.hpp"
#include "../engine/finish_tasks.hpp"
#include "../engine/wav_writer.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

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
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::QuantizationGrid;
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
    // Repitch: the first sample is the file's own (High quality, the default,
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
    app.project.set_clip_stretch(app.project.tracks()[0].id, 1, false);
    app.project.set_clip_region(app.project.tracks()[0].id, 1, 1200, 3600);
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
    app.project.set_clip_tick_region(track, 1, 161'280, std::nullopt);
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

    // The output is a device port name and a channel, or none.
    CHECK(grid.set_midi_output(1, evenflow::engine::MidiOutputTarget{.port = "MIDI Out", .channel = 2})
              .empty());
    REQUIRE(app.project.tracks()[1].midi_output);
    CHECK(app.project.tracks()[1].midi_output->channel == 2);
    CHECK_FALSE(grid.set_midi_output(
                        1, evenflow::engine::MidiOutputTarget{.port = "MIDI Out", .channel = 17})
                    .empty());
    CHECK_FALSE(grid.set_midi_output(
                        0, evenflow::engine::MidiOutputTarget{.port = "MIDI Out", .channel = 1})
                    .empty());
    CHECK(grid.set_midi_output(1, std::nullopt).empty());
    CHECK_FALSE(app.project.tracks()[1].midi_output);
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
    app.project.set_track_group(first, group);
    app.project.set_track_group(second, group);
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

    // High quality unless the setting says otherwise.
    CHECK(grid.default_stretch_mode() == StretchMode::high_quality);
    REQUIRE(grid.import_file(0, 0, file).empty());
    CHECK(app.project.tracks()[0].slots[0].clip->stretch_mode == StretchMode::high_quality);

    grid.set_default_stretch_mode(StretchMode::repitch);
    REQUIRE(grid.import_file(0, 1, file).empty());
    CHECK(app.project.tracks()[0].slots[1].clip->stretch_mode == StretchMode::repitch);
    // Clips already there keep theirs.
    CHECK(app.project.tracks()[0].slots[0].clip->stretch_mode == StretchMode::high_quality);

    grid.set_default_stretch_mode(StretchMode::high_quality);
    REQUIRE(grid.import_file(0, 2, file).empty());
    CHECK(app.project.tracks()[0].slots[2].clip->stretch_mode == StretchMode::high_quality);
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
    CHECK(app.project.tracks()[0].slots[0].clip->file.is_relative());

    grid.set_reference_media_in_place(true);
    REQUIRE(grid.import_file(0, 1, file).empty());
    CHECK(app.project.tracks()[0].slots[1].clip->file.is_absolute());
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
    CHECK(app.project.tracks()[0].slots[0].clip->file.is_relative());
    CHECK(history.undo_name() == "Collect Media");

    REQUIRE(history.undo());
    CHECK(app.project.tracks()[0].slots[0].clip->file.is_absolute());
    REQUIRE(history.redo());
    CHECK(app.project.tracks()[0].slots[0].clip->file.is_relative());

    // Nothing left to collect: no step.
    CHECK(grid.collect_media(&collected).empty());
    CHECK(collected == 0);
    CHECK(history.undo_name() == "Collect Media");
    CHECK(history.undo());
    CHECK(app.project.tracks()[0].slots[0].clip->file.is_absolute());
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
    CHECK(app.project.tracks()[0].slots[0].clip->file.is_absolute());
}

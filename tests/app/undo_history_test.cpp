// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

using evenflow::app::Gesture;
using evenflow::app::UndoHistory;
using evenflow::engine::Project;
using evenflow::engine::project_document;
using evenflow::engine::TrackId;

namespace {

struct Fixture {
    Project project{std::filesystem::temp_directory_path() / "evenflow-undo-history-test", 4};
    TrackId track = project.add_audio_track("Audio 1");
    UndoHistory history{project};
};

} // namespace

TEST_CASE("Each recorded edit is a step that undo takes back and redo does again",
          "[app][PRJ-30]")
{
    Fixture f;
    const std::string start = project_document(f.project);
    CHECK_FALSE(f.history.can_undo());
    CHECK_FALSE(f.history.can_redo());
    CHECK(f.history.undo_name().empty());
    CHECK_FALSE(f.history.undo());

    f.project.rename_track(f.track, "Drums");
    f.history.record("Rename Track");
    const std::string renamed = project_document(f.project);
    f.project.set_track_volume(f.track, -12.0);
    f.history.record("Change Volume");
    const std::string louder = project_document(f.project);

    CHECK(f.history.size() == 2);
    CHECK(f.history.position() == 2);
    CHECK(f.history.name(0) == "Rename Track");
    CHECK(f.history.undo_name() == "Change Volume");
    CHECK(f.history.redo_name().empty());

    REQUIRE(f.history.undo());
    CHECK(project_document(f.project) == renamed);
    CHECK(f.history.undo_name() == "Rename Track");
    CHECK(f.history.redo_name() == "Change Volume");
    REQUIRE(f.history.undo());
    CHECK(project_document(f.project) == start);
    CHECK_FALSE(f.history.can_undo());
    CHECK_FALSE(f.history.undo());

    REQUIRE(f.history.redo());
    REQUIRE(f.history.redo());
    CHECK(project_document(f.project) == louder);
    CHECK_FALSE(f.history.redo());
}

TEST_CASE("An edit that changes nothing is no step, and a new edit discards what was undone",
          "[app][PRJ-30]")
{
    Fixture f;
    f.project.rename_track(f.track, "Audio 1");
    f.history.record("Rename Track");
    CHECK(f.history.size() == 0);

    f.project.rename_track(f.track, "A");
    f.history.record("Rename Track");
    f.project.rename_track(f.track, "B");
    f.history.record("Rename Track");
    REQUIRE(f.history.undo());
    // Nothing changed since the undo: the step undone is still there to redo.
    f.history.record("Rename Track");
    CHECK(f.history.can_redo());

    f.project.set_track_mute(f.track, true);
    f.history.record("Mute Track");
    CHECK(f.history.size() == 2);
    CHECK(f.history.name(1) == "Mute Track");
    CHECK_FALSE(f.history.can_redo());
}

TEST_CASE("A gesture's edits are one step, and any other edit or an undo ends it",
          "[app][PRJ-30]")
{
    Fixture f;
    const Gesture drag = Gesture::start();
    CHECK(drag);
    CHECK_FALSE(Gesture{});
    CHECK_FALSE(drag == Gesture::start());

    for (int n = 1; n <= 20; ++n) {
        f.project.set_track_volume(f.track, -static_cast<double>(n));
        f.history.record("Change Volume", drag);
    }
    CHECK(f.history.size() == 1);
    REQUIRE(f.history.undo());
    CHECK(f.project.track(f.track).mixer.volume_db == 0.0);
    REQUIRE(f.history.redo());
    CHECK(f.project.track(f.track).mixer.volume_db == -20.0);

    // After a redo the gesture is over, even if its view never said so.
    f.project.set_track_volume(f.track, -30.0);
    f.history.record("Change Volume", drag);
    CHECK(f.history.size() == 2);

    // Another edit in between: the gesture's next edit is a step of its own.
    f.project.rename_track(f.track, "X");
    f.history.record("Rename Track");
    f.project.set_track_volume(f.track, -31.0);
    f.history.record("Change Volume", drag);
    CHECK(f.history.size() == 4);

    // Without a gesture, each edit is a step.
    f.project.set_track_pan(f.track, 0.5);
    f.history.record("Change Pan");
    f.project.set_track_pan(f.track, 0.6);
    f.history.record("Change Pan");
    CHECK(f.history.size() == 6);
}

TEST_CASE("An edit nobody recorded is what an undo takes back", "[app][PRJ-30]")
{
    Fixture f;
    f.project.rename_track(f.track, "Recorded");
    f.history.record("Rename Track");
    f.project.rename_track(f.track, "Not recorded");

    REQUIRE(f.history.undo());
    CHECK(f.project.track(f.track).name == "Recorded");
    CHECK(f.history.redo_name() == "Edit");
}

TEST_CASE("The history jumps to any step, and knows the one that was saved", "[app][PRJ-30][PRJ-32]")
{
    Fixture f;
    std::string documents[4];
    documents[0] = project_document(f.project);
    for (int n = 1; n <= 3; ++n) {
        f.project.rename_track(f.track, "Name " + std::to_string(n));
        f.history.record("Rename Track");
        documents[n] = project_document(f.project);
    }
    f.history.mark_saved();
    CHECK(f.history.saved_position() == 3u);

    REQUIRE(f.history.go_to(1));
    CHECK(project_document(f.project) == documents[1]);
    CHECK(f.history.position() == 1);
    CHECK_FALSE(f.history.go_to(1));
    CHECK_FALSE(f.history.go_to(4));
    REQUIRE(f.history.go_to(3));
    CHECK(project_document(f.project) == documents[3]);
    REQUIRE(f.history.go_to(0));
    CHECK(project_document(f.project) == documents[0]);

    // The saved step is discarded by a new edit: no step is the saved one.
    f.project.set_track_mute(f.track, true);
    f.history.record("Mute Track");
    CHECK_FALSE(f.history.saved_position().has_value());
}

TEST_CASE("The document can be put back as it was at the current step", "[app][PRJ-30]")
{
    Fixture f;
    CHECK_FALSE(f.history.revert());
    f.project.rename_track(f.track, "Drums");
    f.history.record("Rename Track");
    const std::string renamed = project_document(f.project);
    CHECK_FALSE(f.history.unrecorded());

    f.project.set_track_volume(f.track, -12.0);
    CHECK(f.history.unrecorded());
    REQUIRE(f.history.revert());
    CHECK(project_document(f.project) == renamed);
    CHECK(f.history.size() == 1);
    CHECK_FALSE(f.history.revert());
}

TEST_CASE("Changes of a plugin's settings are steps, and tell what to put back",
          "[app][PRJ-30][PRJ-20]")
{
    namespace engine = evenflow::engine;
    engine::Project project(std::filesystem::temp_directory_path(), 1);
    evenflow::app::UndoHistory history(project);
    using evenflow::app::Gesture;
    using evenflow::app::PluginChange;
    const engine::DeviceId device{7};
    const auto change = [&](std::uint32_t parameter, double before, double after,
                            bool in_b = false) {
        return PluginChange{.device = device, .in_b = in_b, .parameter = parameter,
                            .before = before, .after = after};
    };
    history.mark_saved();
    CHECK_FALSE(history.plugins_unsaved());

    // One gesture, one step; of several parameters too.
    const Gesture drag = Gesture::start();
    history.record_plugin("Change Gain", change(1, 0.0, 0.2), drag, "Several");
    history.record_plugin("Change Gain", change(1, 0.2, 0.5), drag, "Several");
    REQUIRE(history.size() == 1);
    CHECK(history.undo_name() == "Change Gain");
    history.record_plugin("Change Tone", change(2, 1.0, 0.0), drag, "Several");
    REQUIRE(history.size() == 1);
    CHECK(history.undo_name() == "Several");
    CHECK(history.plugins_unsaved());
    const auto revision = history.plugin_revision();

    REQUIRE(history.undo());
    REQUIRE(history.plugins_to_restore().size() == 2);
    for (const PluginChange& each : history.plugins_to_restore()) {
        CHECK(each.after == (each.parameter == 1U ? 0.0 : 1.0));
    }
    CHECK_FALSE(history.plugins_unsaved());
    CHECK(history.plugin_revision() != revision);

    // Over several steps the last value counts, for each state on its own.
    REQUIRE(history.redo());
    history.record_plugin("Change Gain", change(1, 0.5, 0.9));
    history.record_plugin("Change Gain", change(1, 0.5, 0.7, true));
    REQUIRE(history.size() == 3);
    REQUIRE(history.go_to(0));
    REQUIRE(history.plugins_to_restore().size() == 3);
    REQUIRE(history.go_to(3));
    for (const PluginChange& each : history.plugins_to_restore()) {
        if (each.parameter == 1U) {
            CHECK(each.after == (each.in_b ? 0.7 : 0.9));
        }
    }

    // Saved at a step that is then undone and discarded: unsaved, wherever it goes.
    history.mark_saved();
    REQUIRE(history.go_to(1));
    CHECK(history.plugins_unsaved());
    (void)project.add_audio_track("New");
    history.record("Add Track");
    CHECK(history.plugins_to_restore().size() == 2);
    CHECK(history.plugins_unsaved());
    REQUIRE(history.undo());
    CHECK(history.plugins_to_restore().empty());
    CHECK(history.plugins_unsaved());

    // Back where it started, a drag is no step; a saved one is not changed any more.
    history.mark_saved();
    const Gesture back = Gesture::start();
    history.record_plugin("Change Gain", change(1, 0.5, 0.6), back);
    CHECK(history.size() == 2);
    history.record_plugin("Change Gain", change(1, 0.6, 0.5), back);
    CHECK(history.size() == 1);
    CHECK_FALSE(history.plugins_unsaved());

    // A whole state takes the place of the parameters changed in it before.
    history.record_plugin("Change Gain", change(1, 0.5, 0.6, true));
    history.record_plugin("Copy", {.device = device, .in_b = true, .state_before = "old",
                                   .state_after = "new"});
    REQUIRE(history.go_to(1));
    REQUIRE(history.plugins_to_restore().size() == 2);
    CHECK(history.plugins_to_restore()[0].state_after == "old");
    CHECK(history.plugins_to_restore()[1].after == 0.5);
    REQUIRE(history.go_to(3));
    REQUIRE(history.plugins_to_restore().size() == 1);
    CHECK(history.plugins_to_restore()[0].state_after == "new");
}

TEST_CASE("A tempo a Scene sets is no step, and stays through the undo of other edits",
          "[app][GRID-46][PRJ-30]")
{
    Project project{std::filesystem::temp_directory_path() / "evenflow-undo-history-test", 4};
    const auto bpm = [&] { return project.tempo().bpm(); };
    evenflow::app::UndoHistory history(project);
    (void)project.add_audio_track("One");
    history.record("Add Track");
    project.set_tempo(evenflow::engine::Tempo::from_bpm(130.0));
    history.record("Change Tempo");
    (void)project.add_audio_track("Two");
    history.record("Add Track");
    (void)project.add_audio_track("Three");
    history.record("Add Track");
    REQUIRE(history.undo());
    history.mark_saved();

    history.set_unrecorded(evenflow::engine::Tempo::from_bpm(90.0),
                           evenflow::engine::TimeSignature{.numerator = 3, .denominator = 4});
    CHECK(bpm() == 90.0);
    CHECK(history.size() == 4);
    CHECK(history.position() == 3);
    CHECK_FALSE(history.unrecorded().has_value());
    CHECK_FALSE(history.saved_position().has_value());

    REQUIRE(history.redo());
    CHECK(bpm() == 90.0);
    CHECK(project.tracks().size() == 3);
    REQUIRE(history.go_to(2));
    CHECK(bpm() == 90.0);
    CHECK(project.tracks().size() == 1);
    // The step that changed the tempo is undone as ever.
    REQUIRE(history.undo());
    CHECK(bpm() == 120.0);
    CHECK(project.time_signature().numerator == 3);
    REQUIRE(history.redo());
    CHECK(bpm() == 90.0);
}

// SPDX-License-Identifier: AGPL-3.0-or-later

// What is recorded in a Project that was never saved, and after a crash (REC-28, REC-34,
// PRJ-50).

#include "recording_bench.hpp"

#include <evenflow/app/unsaved_changes_guard.hpp>
#include <evenflow/app/unsaved_projects.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/recording_list.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::test;
namespace fs = std::filesystem;

TEST_CASE("A recording in a Project never saved is kept, and moves with the first save",
          "[app][REC-28][REC-35]")
{
    Bench bench;
    ProjectSession& session = *bench.session;
    const fs::path before = session.project().folder();
    session.poll_autosave();
    session.finish_autosave();
    CHECK_FALSE(ProjectSession::has_recovery(before)); // nothing is recorded yet

    const TrackId track = bench.armed("Voice", "Mic");
    bench.start();
    bench.run(second);
    session.poll_autosave();
    session.finish_autosave();
    CHECK(ProjectSession::has_recovery(before));
    REQUIRE(read_recording_list(before).size() == 1);
    CHECK(read_recording_list(before).front().file == fs::path("media") / "Voice 1.wav");
    (void)bench.stop();
    REQUIRE(session.undo());
    CHECK(session.has_unsaved_changes()); // it would go

    SECTION("saved")
    {
        const fs::path folder = bench.folder.path() / "Saved";
        session.save_as(folder);
        session.finish_autosave();
        CHECK(fs::exists(folder / "media" / "Voice 1.wav")); // which is undone
        CHECK_FALSE(ProjectSession::has_recovery(before));
        CHECK(read_recording_list(before).empty());
        CHECK(read_recording_list(folder).empty());
        REQUIRE(session.redo());
        CHECK(bench.clips(track).size() == 1);
        session.save();
        CHECK(open_project(folder, {}).offline_media().empty());
    }
    SECTION("not saved")
    {
        std::vector<double> told;
        bool sure = false;
        int gone = 0;
        UnsavedChangesGuard guard(
            session,
            {.ask = [](const std::string&, auto reply) { reply(UnsavedChangesGuard::Answer::discard); },
             .choose_folder = {},
             .report_error = {},
             .confirm_overwrite = {},
             .confirm_loss =
                 [&](double seconds, std::function<void(bool)> reply) {
                     told.push_back(seconds);
                     reply(sure);
                 }});
        CHECK(guard.request([&] { ++gone; }));
        CHECK(gone == 0);
        REQUIRE(told.size() == 1);
        CHECK(told.front() == Catch::Approx(1.0).margin(0.2));
        CHECK(ProjectSession::has_recovery(before));
        sure = true;
        CHECK(guard.request([&] { ++gone; }));
        CHECK(gone == 1);
        CHECK_FALSE(ProjectSession::has_recovery(before)); // it is not offered again
        CHECK(fs::exists(before / "media" / "Voice 1.wav")); // the app removes the folder
    }
}

TEST_CASE("Recordings that the opened document does not name are found",
          "[app][REC-34][PRJ-50]")
{
    Bench bench;
    ProjectSession& session = *bench.session;
    const fs::path folder = bench.folder.path() / "Saved";
    session.save_as(folder);
    const TrackId track = bench.armed("Voice", "Mic");
    REQUIRE(bench.engine.transport().locate(4 * beat));
    bench.run(256);
    bench.start();
    bench.run(2 * second);
    (void)bench.stop();
    REQUIRE(bench.clips(track).size() == 1);
    const Tick at = bench.clips(track).front().position;
    const Tick until = bench.clips(track).front().end(session.project().tempo_map());
    session.poll_autosave();
    session.finish_autosave();
    // The app is killed here. What it left is opened in the state that was saved.
    const auto left = read_recording_list(folder);
    REQUIRE(left.size() == 1);
    CHECK(left.front().at == at);

    SECTION("restored, none is left out")
    {
        session.open_recovered(folder);
        CHECK(session.found_recordings().empty());
        session.save();
        session.finish_autosave();
        CHECK(read_recording_list(folder).empty());
    }
    SECTION("put on a new track")
    {
        session.open(folder);
        REQUIRE(session.found_recordings().size() == 1);
        CHECK(session.place_found_recordings().empty());
        CHECK(session.found_recordings().empty());
        const evenflow::engine::Track& made = session.project().tracks().back();
        CHECK(made.name == "Voice");
        REQUIRE(made.timeline.size() == 1);
        CHECK(made.timeline.front().position == at);
        CHECK(std::abs(made.timeline.front().end(session.project().tempo_map()) - until) < beat / 4);
        REQUIRE(session.undo());
        session.save();
        session.finish_autosave();
        CHECK(read_recording_list(folder).empty());
        CHECK(fs::exists(folder / "media" / "Voice 1.wav"));
    }
    SECTION("left")
    {
        session.open(folder);
        session.save(); // tells of them still
        session.finish_autosave();
        session.open(folder);
        REQUIRE(session.found_recordings().size() == 1);
        session.leave_found_recordings();
        session.finish_autosave();
        session.open(folder);
        CHECK(session.found_recordings().empty());
        CHECK(fs::exists(folder / "media" / "Voice 1.wav"));
    }
}

TEST_CASE("A recovery copy of what was undone goes when the Project closes", "[app][PRJ-21][REC-34]")
{
    Bench bench;
    ProjectSession& session = *bench.session;
    const fs::path folder = bench.folder.path() / "Saved";
    session.save_as(folder);
    (void)session.editor().edit("Tempo", [&] { session.project().set_tempo(Tempo::from_bpm(99.0)); });
    REQUIRE(session.undo());
    session.save();
    (void)bench.armed("Voice", "Mic");
    session.save();
    bench.start();
    bench.run(second / 2);
    session.poll_autosave();
    (void)bench.stop();
    REQUIRE(session.undo());
    session.finish_autosave();
    REQUIRE(ProjectSession::has_recovery(folder));
    UnsavedChangesGuard guard(session, {});
    bool gone = false;
    CHECK(guard.request([&] { gone = true; }));
    CHECK(gone);
    CHECK_FALSE(ProjectSession::has_recovery(folder));
}

TEST_CASE("The folders of Projects never saved are kept while they have something",
          "[app][REC-28]")
{
    TempFolder folder;
    const UnsavedProjects unsaved(folder.path() / "Unsaved");
    const auto any = [](const fs::path&) { return true; };
    CHECK(unsaved.left_over(any).empty());
    const fs::path empty = unsaved.make(any);
    const fs::path copied = unsaved.make(any);
    const fs::path later = unsaved.make(any);
    const fs::path begun = unsaved.make(any);
    CHECK(empty != copied);
    const auto copy = [](const fs::path& of) {
        fs::create_directories(of / "autosave");
        std::ofstream(autosave_document_path(of)) << "{}";
    };
    copy(copied);
    copy(later);
    fs::last_write_time(autosave_document_path(copied),
                        fs::file_time_type::clock::now() - std::chrono::hours(1));
    write_recording_list(begun, {{.file = fs::path("media") / "Voice 1.wav", .track = "Voice"}});

    // Another Evenflow has one of them.
    CHECK(unsaved.left_over([&](const fs::path& each) { return each != later && each != empty; })
          == std::vector{copied});
    CHECK(fs::exists(empty));
    CHECK(unsaved.left_over(any) == std::vector{later, copied});
    CHECK_FALSE(fs::exists(empty));
    CHECK(fs::exists(begun)); // a file may be there
    CHECK(unsaved.make([&](const fs::path& each) { return each != empty; }) != empty);
}

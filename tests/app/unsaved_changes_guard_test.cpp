// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/unsaved_changes_guard.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/media_copies.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using evenflow::app::ProjectSession;
using evenflow::app::UnsavedChangesGuard;
using Answer = UnsavedChangesGuard::Answer;
using evenflow::engine::Engine;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

namespace fs = std::filesystem;

namespace {

// The user, who answers each prompt as the test says, now or later.
struct User {
    std::optional<Answer> answer;                       // the next answer to the question
    std::optional<fs::path> folder;                     // the folder chosen, or none: cancelled
    std::vector<std::string> asked;                     // the project titles asked about
    int chosen = 0;                                     // how many folder choosers opened
    std::vector<std::string> errors;
    bool defer = false;                                 // hold the answer until release()
    std::function<void()> held;

    std::optional<bool> confirm;                        // the answer to "save over the older?"
    std::vector<int> confirmed_from;                    // the versions asked about

    UnsavedChangesGuard::Prompts prompts()
    {
        return {
            .ask =
                [this](const std::string& title, std::function<void(Answer)> reply) {
                    asked.push_back(title);
                    const Answer given = answer.value_or(Answer::cancel);
                    if (defer) {
                        held = [reply, given] { reply(given); };
                    } else {
                        reply(given);
                    }
                },
            .choose_folder =
                [this](std::function<void(std::optional<fs::path>)> reply) {
                    ++chosen;
                    reply(folder);
                },
            .report_error = [this](const std::string& message) { errors.push_back(message); },
            .confirm_overwrite =
                [this](const std::string&, int from, std::function<void(bool)> reply) {
                    confirmed_from.push_back(from);
                    reply(confirm.value_or(false));
                },
        };
    }
};

struct App {
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    User user;
    UnsavedChangesGuard guard{session, user.prompts()};
    int proceeded = 0;
    std::function<void()> proceed()
    {
        return [this] { ++proceeded; };
    }
};

} // namespace

TEST_CASE("A Project with nothing to lose goes on without asking", "[app][PRJ-20][UI-20]")
{
    App app;
    CHECK(app.guard.request(app.proceed()));
    CHECK(app.proceeded == 1);
    CHECK(app.user.asked.empty());
}

TEST_CASE("Discarding goes on and leaves the Project unsaved", "[app][PRJ-20][UI-20]")
{
    App app;
    (void)app.session.grid().add_scene("Verse");
    app.user.answer = Answer::discard;
    app.guard.request(app.proceed());
    CHECK(app.proceeded == 1);
    CHECK(app.user.asked == std::vector<std::string>{"Untitled"});
    CHECK(app.user.chosen == 0);
    CHECK(app.session.untitled());
}

TEST_CASE("Cancelling goes nowhere and changes nothing", "[app][PRJ-20][UI-20]")
{
    App app;
    (void)app.session.grid().add_scene("Verse");
    app.user.answer = Answer::cancel;
    app.guard.request(app.proceed());
    CHECK(app.proceeded == 0);
    CHECK(app.session.has_unsaved_changes());
    CHECK_FALSE(app.guard.waiting());
}

TEST_CASE("Saving a titled Project writes it, then goes on", "[app][PRJ-10][UI-20]")
{
    App app;
    const fs::path folder = app.elsewhere.path() / "Song";
    app.session.save_as(folder);
    (void)app.session.grid().add_scene("Verse");
    app.user.answer = Answer::save;
    app.guard.request(app.proceed());
    CHECK(app.proceeded == 1);
    CHECK(app.user.chosen == 0);
    CHECK_FALSE(app.session.has_unsaved_changes());
    CHECK(app.user.asked == std::vector<std::string>{"Song"});
    CHECK(evenflow::engine::open_project(folder, {}).scene_count() == app.session.project().scene_count());
}

TEST_CASE("Saving a never-saved Project asks for a folder, and goes on only once it is saved there",
          "[app][PRJ-11][UI-20]")
{
    App app;
    (void)app.session.grid().add_scene("Verse");
    app.user.answer = Answer::save;
    app.user.folder = app.elsewhere.path() / "Song";
    app.guard.request(app.proceed());
    CHECK(app.user.chosen == 1);
    CHECK(app.proceeded == 1);
    CHECK_FALSE(app.session.untitled());
    CHECK_FALSE(app.session.has_unsaved_changes());
    CHECK(fs::is_regular_file(app.elsewhere.path() / "Song" / "project.json"));
}

TEST_CASE("Cancelling the folder chooser after Save cancels the whole request", "[app][PRJ-11][UI-20]")
{
    App app;
    (void)app.session.grid().add_scene("Verse");
    app.user.answer = Answer::save;
    app.user.folder = std::nullopt;
    app.guard.request(app.proceed());
    CHECK(app.user.chosen == 1);
    CHECK(app.proceeded == 0);
    CHECK(app.session.untitled());
    CHECK(app.session.has_unsaved_changes());
    CHECK(app.user.errors.empty());
    CHECK_FALSE(app.guard.waiting());
}

TEST_CASE("A Save that fails says so and goes nowhere", "[app][PRJ-10][UI-22]")
{
    App app;
    (void)app.session.grid().add_scene("Verse");
    // A folder with something in it cannot become a new Project.
    const fs::path taken = app.elsewhere.path() / "Taken";
    fs::create_directories(taken);
    std::ofstream(taken / "other.txt") << "x";
    app.user.answer = Answer::save;
    app.user.folder = taken;
    app.guard.request(app.proceed());
    CHECK(app.proceeded == 0);
    REQUIRE(app.user.errors.size() == 1);
    CHECK_THAT(app.user.errors[0], ContainsSubstring("Could not save"));
    CHECK(app.session.untitled());
    CHECK(app.session.has_unsaved_changes());
}

TEST_CASE("Nothing goes on while the question is open, and a second request is refused",
          "[app][UI-20]")
{
    App app;
    (void)app.session.grid().add_scene("Verse");
    app.user.defer = true;
    app.user.answer = Answer::discard;
    CHECK(app.guard.request(app.proceed()));
    CHECK(app.guard.waiting());
    CHECK(app.proceeded == 0);
    // Quit again, or File > Open, with the question showing.
    CHECK_FALSE(app.guard.request(app.proceed()));
    CHECK(app.user.asked.size() == 1);

    app.user.held();
    CHECK(app.proceeded == 1);
    CHECK_FALSE(app.guard.waiting());
    // Free again.
    app.user.defer = false;
    app.user.answer = Answer::cancel;
    CHECK(app.guard.request(app.proceed()));
    CHECK(app.proceeded == 1);
}

// ---- Saving over a migrated document (PRJ-2) ---------------------------------

namespace {

// Version 1 is the only layout so far: while one of these lives, the reader
// takes version 2 as current, so the committed version 1 document opens as an
// older one.
void no_step(evenflow::engine::json::Value&) {}
struct OlderLayout : evenflow::engine::detail::SchemaForTests {
    OlderLayout() : SchemaForTests(2, {no_step}) {}
};

// A folder holding the committed version 1 document and its media.
fs::path older_project_in(const fs::path& parent)
{
    const fs::path fixtures{EVENFLOW_TEST_FIXTURES};
    const fs::path folder = parent / "Older";
    fs::create_directories(folder / "media");
    fs::copy_file(fixtures / "tone.flac", folder / "media" / "tone.flac");
    fs::copy_file(fixtures / "project_v1.json", folder / "project.json");
    return folder;
}

std::string text_of(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CASE("The first save over a migrated document asks, and declining writes nothing",
          "[app][PRJ-2]")
{
    const OlderLayout older_layout;
    App app;
    const fs::path folder = older_project_in(app.elsewhere.path());
    const std::string before = text_of(folder / "project.json");
    app.session.open(folder);
    REQUIRE(app.session.migrated_from() == 1);
    (void)app.session.grid().add_scene("Verse");

    app.user.confirm = false;
    bool saved = true;
    CHECK(app.guard.save([&](bool done) { saved = done; }));
    CHECK(app.user.confirmed_from == std::vector<int>{1});
    CHECK_FALSE(saved);
    CHECK(text_of(folder / "project.json") == before);
    CHECK(app.session.migrated_from() == 1);
    CHECK_FALSE(app.guard.waiting());

    SECTION("confirming saves the current version, and later saves do not ask again")
    {
        app.user.confirm = true;
        CHECK(app.guard.save([&](bool done) { saved = done; }));
        CHECK(saved);
        CHECK(text_of(folder / "project.json") != before);
        CHECK_FALSE(app.session.migrated_from().has_value());
        app.guard.save();
        CHECK(app.user.confirmed_from.size() == 2);
    }
}

TEST_CASE("Closing a migrated document with changes asks before it saves over the older one",
          "[app][PRJ-2][UI-20]")
{
    const OlderLayout older_layout;
    App app;
    const fs::path folder = older_project_in(app.elsewhere.path());
    const std::string before = text_of(folder / "project.json");
    app.session.open(folder);
    // Opening alone changed nothing the user did: no question.
    app.guard.request(app.proceed());
    CHECK(app.proceeded == 1);
    CHECK(app.user.asked.empty());

    (void)app.session.grid().add_scene("Verse");
    app.user.answer = Answer::save;
    app.user.confirm = false;
    app.guard.request(app.proceed());
    CHECK(app.proceeded == 1);
    CHECK(app.user.confirmed_from == std::vector<int>{1});
    CHECK(text_of(folder / "project.json") == before);

    app.user.confirm = true;
    app.guard.request(app.proceed());
    CHECK(app.proceeded == 2);
    CHECK(text_of(folder / "project.json") != before);
}

TEST_CASE("Save As from a migrated document does not ask and leaves the older one alone",
          "[app][PRJ-2][PRJ-11]")
{
    const OlderLayout older_layout;
    App app;
    const fs::path folder = older_project_in(app.elsewhere.path());
    const std::string before = text_of(folder / "project.json");
    app.session.open(folder);
    app.session.save_as(app.elsewhere.path() / "Copy");
    CHECK_FALSE(app.session.migrated_from().has_value());
    CHECK(text_of(folder / "project.json") == before);
    CHECK(app.user.confirmed_from.empty());
}

TEST_CASE("A document from a newer Evenflow is refused by Open, naming both versions",
          "[app][PRJ-2]")
{
    App app;
    const fs::path folder = app.elsewhere.path() / "Newer";
    fs::create_directories(folder);
    std::string document = text_of(fs::path{EVENFLOW_TEST_FIXTURES} / "project_v1.json");
    document.replace(document.find("\"schema_version\": 1"), 19, "\"schema_version\": 99");
    std::ofstream(folder / "project.json") << document;
    const std::string title = app.session.title();
    try {
        app.session.open(folder);
        FAIL("a newer document opened");
    } catch (const evenflow::engine::NewerProjectError& error) {
        CHECK_THAT(std::string(error.what()), ContainsSubstring("document version 99"));
        CHECK_THAT(std::string(error.what()),
                   ContainsSubstring("up to version " +
                                     std::to_string(evenflow::engine::project_schema_version)));
    }
    CHECK(app.session.untitled());
    CHECK_FALSE(app.session.migrated_from().has_value());
}

TEST_CASE("Restoring a recovery copy over an older document still asks before saving over it",
          "[app][PRJ-2][PRJ-21]")
{
    const OlderLayout older_layout;
    App app;
    const fs::path folder = older_project_in(app.elsewhere.path());
    const std::string before = text_of(folder / "project.json");
    // The older document was opened, changed and autosaved, then the app
    // stopped: the recovery copy is the current version, the saved document
    // is still the older one.
    app.session.open(folder);
    (void)app.session.grid().add_scene("Verse");
    const fs::path copy = evenflow::engine::autosave_document_path(folder);
    fs::create_directories(copy.parent_path());
    {
        std::ofstream out(copy, std::ios::binary);
        out << evenflow::engine::project_document(app.session.project());
    }

    App next;
    next.session.open_recovered(folder);
    CHECK(next.session.migrated_from() == 1);
    next.user.confirm = false;
    CHECK(next.guard.save());
    CHECK(next.user.confirmed_from == std::vector<int>{1});
    CHECK(text_of(folder / "project.json") == before);
}

TEST_CASE("Restoring a recovery copy over a current document does not ask, whatever was open",
          "[app][PRJ-2][PRJ-21]")
{
    const OlderLayout older_layout;
    // A current Project, saved, then changed and autosaved before the app stopped.
    App maker;
    const fs::path current = maker.elsewhere.path() / "Current";
    maker.session.save_as(current);
    (void)maker.session.grid().add_scene("Verse");
    const fs::path copy = evenflow::engine::autosave_document_path(current);
    fs::create_directories(copy.parent_path());
    {
        std::ofstream out(copy, std::ios::binary);
        out << evenflow::engine::project_document(maker.session.project());
    }

    App app;
    app.session.open(older_project_in(app.elsewhere.path()));
    REQUIRE(app.session.migrated_from() == 1);
    app.session.open_recovered(current);
    CHECK_FALSE(app.session.migrated_from().has_value());
    bool saved = false;
    CHECK(app.guard.save([&](bool done) { saved = done; }));
    CHECK(saved);
    CHECK(app.user.confirmed_from.empty());
}

namespace {

// A Project that was never saved, with a file of its own and one as a take, on a disk that
// cannot link them into the new folder.
struct Copying {
    App app;
    UnsavedChangesGuard guard{app.session, app.user.prompts(), 1, false};
    fs::path folder = app.elsewhere.path() / "Song";
    std::vector<fs::path> files;

    Copying()
    {
        using namespace evenflow::engine;
        Project& project = app.session.editor().project();
        const TrackId track = project.tracks()[0].id;
        for (const float level : {0.1F, 0.2F}) {
            const auto file = app.elsewhere.write(
                level < 0.15F ? "a.wav" : "b.wav",
                evenflow::test::float_wav_file(48'000, {std::vector<float>(400'000, level)}));
            (void)app.session.editor().edit("Import", [&] {
                TimelineClip clip = project.read_audio_clip(file, false, MediaStorage::copy);
                files.push_back(clip.clip.audio()->file);
                if (level < 0.15F) {
                    project.place_clip(track, std::move(clip), 0);
                } else {
                    (void)project.add_takes(track, {std::move(clip)});
                }
            });
        }
        app.user.folder = folder;
    }
    // Until it is over.
    void wait()
    {
        for (int n = 0; n < 5'000 && guard.saving(); ++n) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            guard.poll();
        }
        REQUIRE_FALSE(guard.saving());
    }
};

} // namespace

TEST_CASE("The first save copies long files in the background, and goes on once they are there",
          "[app][PRJ-52][PRJ-11]")
{
    Copying rig;
    rig.app.user.answer = Answer::save;
    CHECK(rig.guard.request(rig.app.proceed()));
    // Nothing is a Project there yet, and everything goes on meanwhile.
    REQUIRE(rig.guard.saving());
    CHECK(rig.guard.waiting());
    CHECK(rig.app.proceeded == 0);
    CHECK(rig.app.session.untitled());
    CHECK_FALSE(fs::exists(rig.folder / "project.json"));
    CHECK_FALSE(rig.guard.save_as());
    CHECK_FALSE(rig.guard.request(rig.app.proceed()));
    (void)rig.app.session.grid().add_scene("Added meanwhile");
    rig.wait();
    CHECK(rig.app.user.errors.empty());
    CHECK(rig.app.proceeded == 1);
    CHECK_FALSE(rig.app.session.untitled());
    CHECK_FALSE(rig.app.session.has_unsaved_changes());
    const evenflow::engine::Project saved = evenflow::engine::open_project(rig.folder);
    CHECK(saved.offline_media().empty());
    CHECK(saved.tracks()[0].takes.size() == 1);
    CHECK(saved.scenes().back().name == "Added meanwhile");
    REQUIRE(rig.files.size() == 2);
    for (const fs::path& file : rig.files) {
        CHECK(fs::hard_link_count(rig.folder / file) == 1); // of its own
    }
}

TEST_CASE("A copy that fails or is given up leaves nothing behind", "[app][PRJ-52][PRJ-10]")
{
    Copying rig;
    SECTION("Given up")
    {
        const evenflow::engine::MediaCopies copies(rig.app.session.files_to_save_as(rig.folder),
                                                   rig.folder);
    }
    SECTION("It fails")
    {
        // A file is where a folder has to be.
        std::vector<evenflow::engine::MediaCopies::File> files =
            rig.app.session.files_to_save_as(rig.folder);
        files.push_back({.from = files[0].from, .to = files[0].to / "in" / "it"});
        const evenflow::engine::MediaCopies copies(files, rig.folder);
        while (copies.state() == evenflow::engine::MediaCopies::State::running) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(copies.state() == evenflow::engine::MediaCopies::State::failed);
        CHECK_FALSE(copies.failure().empty());
    }
    CHECK_FALSE(fs::exists(rig.folder));
    // It can be saved there after all.
    CHECK(rig.guard.save_as());
    rig.wait();
    CHECK(fs::exists(rig.folder / "project.json"));
}

TEST_CASE("Save As does not copy over what is in a folder", "[app][PRJ-52][PRJ-11]")
{
    Copying rig;
    fs::create_directories(rig.folder);
    std::ofstream(rig.folder / "letter.txt") << "Dear";
    std::optional<bool> saved;
    CHECK(rig.guard.save_as([&](bool was) { saved = was; }));
    CHECK(saved == false);
    CHECK(rig.app.user.errors.size() == 1);
    CHECK_FALSE(rig.guard.waiting());
    CHECK(fs::exists(rig.folder / "letter.txt"));
    CHECK(std::distance(fs::directory_iterator(rig.folder), fs::directory_iterator{}) == 1);
}

TEST_CASE("Files on the same disk are linked, whatever their size", "[app][PRJ-52]")
{
    Copying rig;
    const fs::path file = rig.app.session.project().folder() / rig.files[0];
    if (!evenflow::engine::can_link(file, rig.folder)) {
        SKIP("this file system has no hard links");
    }
    UnsavedChangesGuard links{rig.app.session, rig.app.user.prompts(), 1};
    CHECK(links.save_as());
    CHECK_FALSE(links.saving());
    CHECK(fs::hard_link_count(rig.folder / rig.files[0]) == 2);
}

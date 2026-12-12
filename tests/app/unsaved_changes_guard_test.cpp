// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/unsaved_changes_guard.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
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

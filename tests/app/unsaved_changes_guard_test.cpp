// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/unsaved_changes_guard.hpp>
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

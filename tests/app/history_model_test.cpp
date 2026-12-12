// SPDX-License-Identifier: AGPL-3.0-or-later

// The history list (PRJ-32): the rows of the undo history, and a jump to any
// of them through the session.

#include <evenflow/app/history_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include "../engine/wav_writer.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

using evenflow::app::HistoryModel;
using evenflow::app::ProjectSession;
using evenflow::engine::DecodeCache;
using evenflow::engine::Engine;
using evenflow::engine::MediaServices;
using evenflow::engine::project_document;
using evenflow::test::TempFolder;

namespace {

struct App {
    TempFolder scratch;
    TempFolder cache;
    TempFolder elsewhere;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .worker = nullptr}};
    HistoryModel list{session};

    std::string document() { return project_document(session.project()); }

    // Makes `count` edits, each a step of its own, and returns the document
    // after each: [0] is the document before the first.
    std::vector<std::string> edit(std::size_t count)
    {
        std::vector<std::string> documents{document()};
        for (std::size_t i = 0; i < count; ++i) {
            switch (i % 3) {
            case 0:
                (void)session.grid().add_audio_track();
                break;
            case 1:
                session.grid().rename_track(0, "Drums " + std::to_string(i));
                break;
            default:
                session.mixer().set_volume_db(0, -1.0 - static_cast<double>(i));
                break;
            }
            documents.push_back(document());
        }
        return documents;
    }
};

} // namespace

TEST_CASE("Jumping back five steps and forward three equals five undos and three redos",
          "[app][PRJ-32]")
{
    App app;
    const auto documents = app.edit(8);
    REQUIRE(app.session.history().size() == 8);
    REQUIRE(app.list.refresh());
    REQUIRE(app.list.rows().size() == 9);

    // By jumps.
    REQUIRE(app.list.jump_to(3).empty());
    const std::string jumped_back = app.document();
    REQUIRE(app.list.jump_to(6).empty());
    const std::string jumped_forward = app.document();
    CHECK(app.session.history().position() == 6);

    // By undo and redo, from the same place.
    REQUIRE(app.list.jump_to(8).empty());
    CHECK(app.document() == documents[8]);
    for (int i = 0; i < 5; ++i) {
        REQUIRE(app.session.undo());
    }
    CHECK(app.document() == jumped_back);
    for (int i = 0; i < 3; ++i) {
        REQUIRE(app.session.redo());
    }
    CHECK(app.document() == jumped_forward);

    // And each is the document as it was after that many steps.
    CHECK(jumped_back == documents[3]);
    CHECK(jumped_forward == documents[6]);
}

TEST_CASE("A jump to any row puts back that step's document, from any other", "[app][PRJ-32]")
{
    App app;
    const auto documents = app.edit(6);
    for (std::size_t from = 0; from <= 6; ++from) {
        for (std::size_t to = 0; to <= 6; ++to) {
            REQUIRE(app.list.jump_to(from).empty());
            REQUIRE(app.list.jump_to(to).empty());
            CHECK(app.document() == documents[to]);
            CHECK(app.session.history().position() == to);
        }
    }
}

TEST_CASE("The rows are the start and each step, with the current and the saved one marked",
          "[app][PRJ-32]")
{
    App app;
    CHECK(app.list.rows().empty()); // until the first refresh
    REQUIRE(app.list.refresh());
    REQUIRE(app.list.rows().size() == 1);
    CHECK(app.list.rows()[0].name == "Start");
    CHECK(app.list.rows()[0].current);
    CHECK(app.list.rows()[0].done);
    CHECK_FALSE(app.list.rows()[0].saved); // never saved

    (void)app.session.grid().add_audio_track();
    app.session.grid().rename_track(0, "Drums");
    app.session.save_as(app.elsewhere.path() / "Song");
    (void)app.session.grid().add_audio_track();
    REQUIRE(app.list.jump_to(1).empty());

    const auto& rows = app.list.rows();
    REQUIRE(rows.size() == 4);
    CHECK(rows[1].name == app.session.history().name(0));
    CHECK(rows[2].name == app.session.history().name(1));
    CHECK(rows[3].name == app.session.history().name(2));
    for (std::size_t i = 0; i < rows.size(); ++i) {
        INFO("row " << i);
        CHECK(rows[i].position == i);
        CHECK(rows[i].current == (i == 1));
        CHECK(rows[i].done == (i <= 1));
        CHECK(rows[i].saved == (i == 2));
    }
}

TEST_CASE("Refresh says whether the rows changed", "[app][PRJ-32]")
{
    App app;
    REQUIRE(app.list.refresh());
    CHECK_FALSE(app.list.refresh());

    (void)app.session.grid().add_audio_track();
    CHECK(app.list.refresh());
    CHECK_FALSE(app.list.refresh());

    // Undone by the Edit menu, not through the list.
    REQUIRE(app.session.undo());
    CHECK(app.list.refresh());
    REQUIRE(app.list.rows().size() == 2);
    CHECK_FALSE(app.list.rows()[1].done);
    CHECK_FALSE(app.list.refresh());
}

TEST_CASE("An edit after a jump back drops the steps jumped over", "[app][PRJ-32]")
{
    App app;
    const auto documents = app.edit(4);
    REQUIRE(app.list.jump_to(2).empty());
    app.session.grid().rename_track(0, "Bass");
    REQUIRE(app.list.refresh());
    CHECK(app.list.rows().size() == 4);
    CHECK(app.list.rows()[3].current);
    CHECK(app.list.jump_to(4).find("no such step") != std::string::npos);
    REQUIRE(app.list.jump_to(2).empty());
    CHECK(app.document() == documents[2]);
}

TEST_CASE("A jump to the current row or to no row changes nothing", "[app][PRJ-32]")
{
    App app;
    const auto documents = app.edit(3);
    CHECK(app.list.jump_to(3).empty());
    CHECK(app.document() == documents[3]);
    CHECK_FALSE(app.list.jump_to(4).empty());
    CHECK_FALSE(app.list.jump_to(1000).empty());
    CHECK(app.document() == documents[3]);
    CHECK(app.session.history().position() == 3);
}

TEST_CASE("Opening a Project empties the list", "[app][PRJ-32][PRJ-31]")
{
    App app;
    (void)app.edit(3);
    app.session.save_as(app.elsewhere.path() / "Song");
    REQUIRE(app.list.refresh());
    REQUIRE(app.list.rows().size() == 4);
    app.session.open(app.elsewhere.path() / "Song");
    REQUIRE(app.list.refresh());
    CHECK(app.list.rows().size() == 1);
    CHECK(app.list.jump_to(2).find("no such step") != std::string::npos);
}

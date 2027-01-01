// SPDX-License-Identifier: AGPL-3.0-or-later

// What the window says of Tempo sync, and that it and a clock exclude each other (SYNC-23). It
// is never switched on here, which would join the network of the computer: what has to be on is
// in tests/ui/tempo_sync_test.cpp.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/tempo_sync_model.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <optional>

using namespace evenflow::app;
namespace engine = evenflow::engine;

TEST_CASE("Tempo sync says that it is off, and the bar it would start on", "[app][SYNC-23]")
{
    evenflow::test::TempFolder files;
    engine::Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    TempoSyncModel sync(session, engine);

    CHECK(sync.state() == "Off");
    CHECK_FALSE(sync.on());
    CHECK(sync.follow(0).empty());
    CHECK(sync.tempo_from_others().empty());
    CHECK_FALSE(sync.held());
    REQUIRE_FALSE(sync.quanta().empty());
    CHECK(sync.quanta().front().name == "Bar, 4 beats");
    CHECK_FALSE(sync.quanta().front().beats);
    session.set_time_signature({.numerator = 7, .denominator = 8});
    CHECK(sync.quanta().front().name == "Bar, 3.5 beats");
    CHECK_FALSE(sync.quantum());
    sync.set_quantum(16);
    CHECK(sync.quantum() == 16);
    sync.set_together(true);
    CHECK(sync.together());
}
